/* Command-line interface for `langc frost <subcmd> [ARGS...]` (S5 U2,
   Q-S1-5 (a), Q-S5-4 (a)). Exit 0 ok, 1 crypto/verification refusal, 2 usage/IO. */
#include "front/frost.h"

#include <string.h>

enum {
  CLI_MAX_MSG = 4096,
  CLI_MAX_SEED = 128,
  CLI_MAX_LINE = 512,
  CLI_MAX_PARAMS = 64
};

typedef enum {
  FROST_CMD_KEYGEN,
  FROST_CMD_COMMIT,
  FROST_CMD_SIGN,
  FROST_CMD_AGGREGATE,
  FROST_CMD_VERIFY,
  FROST_CMD_AMEND_MSG
} FrostSubcmd;

typedef struct {
  int seeded;
  unsigned char seed[CLI_MAX_SEED];
  size_t seed_len;
  uint32_t counter;
} FrostRng;

static const struct {
  const char *word;
  FrostSubcmd cmd;
} SUBCMDS[] = {
  {"keygen", FROST_CMD_KEYGEN},
  {"commit", FROST_CMD_COMMIT},
  {"sign", FROST_CMD_SIGN},
  {"aggregate", FROST_CMD_AGGREGATE},
  {"verify", FROST_CMD_VERIFY},
  {"amend-msg", FROST_CMD_AMEND_MSG},
};

static const unsigned char DRBG_TAG[] = "bylaw-frost-drbg-v1";

static int frost_usage(FILE *err) {
  fputs("usage: langc frost keygen --t T --n N [--seed HEX]\n"
        "       langc frost commit --id ID --share SK_HEX [--seed HEX]\n"
        "       langc frost sign --id ID --share SK_HEX --group-pk PK_HEX\n"
        "                        --hiding-nonce HEX --binding-nonce HEX\n"
        "                        --msg HEX --commits FILE\n"
        "       langc frost aggregate --group-pk PK_HEX --msg HEX\n"
        "                             --commits FILE --shares FILE [--members FILE]\n"
        "       langc frost verify --group-pk PK_HEX --msg HEX --sig SIG_HEX\n"
        "       langc frost amend-msg --prev HASH --epoch E --next HASH\n"
        "       langc frost amend-msg --epoch E --t T --n N --group-pk PK_HEX\n"
        "                             (--members FILE | --members-hash HASH)\n"
        "                             [--ruleset R] [--param U256_HEX]... [--prev HASH]\n",
        err);
  return 2;
}

static int lookup_subcmd(const char *word, FrostSubcmd *out) {
  for (size_t i = 0; i < sizeof SUBCMDS / sizeof SUBCMDS[0]; i++) {
    if (strcmp(SUBCMDS[i].word, word) == 0) {
      *out = SUBCMDS[i].cmd;
      return 1;
    }
  }
  return 0;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static int parse_hex_fixed(unsigned char *out, size_t n, const char *hex) {
  if (hex == NULL || strlen(hex) != 2u * n)
    return 0;
  for (size_t i = 0; i < n; i++) {
    int hi = hex_val(hex[2u * i]);
    int lo = hex_val(hex[2u * i + 1u]);
    if (hi < 0 || lo < 0)
      return 0;
    out[i] = (unsigned char)(hi * 16 + lo);
  }
  return 1;
}

static int parse_hex_var(unsigned char *out, size_t max_n, size_t *out_len, const char *hex) {
  size_t slen;
  if (hex == NULL)
    return 0;
  slen = strlen(hex);
  if ((slen & 1u) != 0 || slen / 2u > max_n)
    return 0;
  *out_len = slen / 2u;
  return parse_hex_fixed(out, *out_len, hex);
}

static void print_hex(FILE *out, const unsigned char *buf, size_t len) {
  static const char DIGITS[] = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) {
    fputc(DIGITS[buf[i] >> 4], out);
    fputc(DIGITS[buf[i] & 0x0fu], out);
  }
}

static int parse_u64(const char *s, uint64_t *out) {
  uint64_t v = 0;
  if (s == NULL || s[0] == '\0')
    return 0;
  for (size_t i = 0; s[i] != '\0'; i++) {
    if (s[i] < '0' || s[i] > '9')
      return 0;
    uint64_t d = (uint64_t)(s[i] - '0');
    if (v > (UINT64_MAX - d) / 10u)
      return 0;
    v = v * 10u + d;
  }
  *out = v;
  return 1;
}

static int parse_u32(const char *s, uint32_t *out) {
  uint64_t v = 0;
  if (!parse_u64(s, &v) || v > UINT32_MAX)
    return 0;
  *out = (uint32_t)v;
  return 1;
}

static int parse_id(const char *s, uint64_t *id_u64, Fe *id_fe) {
  if (!parse_u64(s, id_u64) || *id_u64 == 0)
    return 0;
  fe_from_u64(id_fe, *id_u64);
  return 1;
}

static int parse_scalar_hex(Fe *out, const char *hex) {
  unsigned char buf[FROST_SCALAR_BYTES];
  return parse_hex_fixed(buf, sizeof buf, hex) && secp_scalar_from_bytes(out, buf);
}

static int parse_point_hex(G1 *out, const char *hex) {
  unsigned char buf[FROST_POINT_BYTES];
  return parse_hex_fixed(buf, sizeof buf, hex) && secp_decompress(out, buf);
}

static int rng_init(FrostRng *r, const char *seed_hex) {
  memset(r, 0, sizeof *r);
  if (seed_hex == NULL)
    return 1;
  if (!parse_hex_var(r->seed, sizeof r->seed, &r->seed_len, seed_hex) || r->seed_len == 0)
    return 0;
  r->seeded = 1;
  return 1;
}

static int rng_bytes(FrostRng *r, unsigned char *out, size_t len) {
  if (r->seeded) {
    size_t done = 0;
    while (done < len) {
      unsigned char ctr[4];
      unsigned char block[SHA256_DIGEST];
      Sha256 c;
      ctr[0] = (unsigned char)(r->counter >> 24);
      ctr[1] = (unsigned char)(r->counter >> 16);
      ctr[2] = (unsigned char)(r->counter >> 8);
      ctr[3] = (unsigned char)r->counter;
      r->counter++;
      sha256_init(&c);
      sha256_update(&c, DRBG_TAG, sizeof DRBG_TAG - 1u);
      sha256_update(&c, r->seed, r->seed_len);
      sha256_update(&c, ctr, sizeof ctr);
      sha256_final(&c, block);
      for (size_t i = 0; i < sizeof block && done < len; i++, done++)
        out[done] = block[i];
    }
    return 1;
  }
  FILE *f = fopen("/dev/urandom", "rb");
  if (f == NULL)
    return 0;
  size_t got = fread(out, 1, len, f);
  int closed = fclose(f) == 0;
  return got == len && closed;
}

static int rng_nonzero_scalar(FrostRng *r, Fe *out) {
  unsigned char wide[SECP_WIDE_BYTES];
  Fe zero;
  fe_from_u64(&zero, 0);
  for (unsigned tries = 0; tries < 16u; tries++) {
    if (!rng_bytes(r, wide, sizeof wide))
      return 0;
    secp_scalar_from_wide(out, wide);
    if (!fe_eq(out, &zero))
      return 1;
  }
  return 0;
}

static FILE *open_input(const char *path, int *close_it) {
  if (strcmp(path, "-") == 0) {
    *close_it = 0;
    return stdin;
  }
  *close_it = 1;
  return fopen(path, "rb");
}

static int split_tokens(char *line, char **toks, int max_toks) {
  int n = 0;
  char *p = line;
  while (*p != '\0') {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
      p++;
    if (*p == '\0' || (n == 0 && *p == '#'))
      break;
    if (n >= max_toks)
      return -1;
    toks[n++] = p;
    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
      p++;
    if (*p != '\0')
      *p++ = '\0';
  }
  return n;
}

static int read_commits(const char *path, FrostCommit *comms, uint64_t *id_nums, size_t *out_count,
                        FILE *err) {
  int close_it = 0;
  FILE *f = open_input(path, &close_it);
  char line[CLI_MAX_LINE];
  size_t count = 0;
  if (f == NULL) {
    fprintf(err, "langc: IO: cannot open %s\n", path);
    return 2;
  }
  while (fgets(line, sizeof line, f) != NULL) {
    char *toks[6];
    int nt = split_tokens(line, toks, 6);
    if (nt == 0)
      continue;
    if (nt != 4 || strcmp(toks[0], "commit") != 0) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: malformed commit line in %s\n", path);
      return 2;
    }
    if (count >= FROST_MAX_SIGNERS) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: too many commitments in %s\n", path);
      return 2;
    }
    uint64_t id_u = 0;
    FrostCommit c;
    if (!parse_id(toks[1], &id_u, &c.id)) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: invalid participant id in %s\n", path);
      return 2;
    }
    if (!parse_point_hex(&c.hiding, toks[2]) || !parse_point_hex(&c.binding, toks[3])) {
      if (close_it) fclose(f);
      fprintf(err, "langc: FROST_COMMIT: invalid commitment point in %s\n", path);
      return 1;
    }
    for (size_t i = 0; i < count; i++) {
      if (fe_eq(&comms[i].id, &c.id)) {
        if (close_it) fclose(f);
        fprintf(err, "langc: FROST_COMMIT: duplicate participant %llu\n",
                (unsigned long long)id_u);
        return 1;
      }
    }
    comms[count] = c;
    id_nums[count] = id_u;
    count++;
  }
  if (close_it)
    fclose(f);
  if (count < FROST_MIN_SIGNERS) {
    fprintf(err, "langc: FROST_COMMIT: need at least 2 commitments\n");
    return 1;
  }
  /* Insertion sort ascending by identifier (RFC 9591 section 4.3). */
  for (size_t i = 1; i < count; i++) {
    FrostCommit kc = comms[i];
    uint64_t ki = id_nums[i];
    size_t j = i;
    while (j > 0 && fe_lt(&kc.id, &comms[j - 1u].id)) {
      comms[j] = comms[j - 1u];
      id_nums[j] = id_nums[j - 1u];
      j--;
    }
    comms[j] = kc;
    id_nums[j] = ki;
  }
  *out_count = count;
  return 0;
}

static int read_shares(const char *path, FrostSigShare *shares, size_t *out_count, FILE *err) {
  int close_it = 0;
  FILE *f = open_input(path, &close_it);
  char line[CLI_MAX_LINE];
  size_t count = 0;
  if (f == NULL) {
    fprintf(err, "langc: IO: cannot open %s\n", path);
    return 2;
  }
  while (fgets(line, sizeof line, f) != NULL) {
    char *toks[5];
    int nt = split_tokens(line, toks, 5);
    if (nt == 0)
      continue;
    if (nt != 3 || strcmp(toks[0], "sig_share") != 0) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: malformed sig_share line in %s\n", path);
      return 2;
    }
    if (count >= FROST_MAX_SIGNERS) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: too many signature shares in %s\n", path);
      return 2;
    }
    uint64_t id_u = 0;
    FrostSigShare s;
    if (!parse_id(toks[1], &id_u, &s.id)) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: invalid participant id in %s\n", path);
      return 2;
    }
    if (!parse_scalar_hex(&s.z, toks[2])) {
      if (close_it) fclose(f);
      fprintf(err, "langc: FROST_BAD_SHARE: invalid signature share scalar for participant %llu\n",
              (unsigned long long)id_u);
      return 1;
    }
    shares[count++] = s;
  }
  if (close_it)
    fclose(f);
  *out_count = count;
  return 0;
}

typedef struct {
  uint64_t id_u;
  Fe id;
  G1 pk;
  unsigned char pk_bytes[FROST_POINT_BYTES];
} MemberEntry;

static int read_members(const char *path, MemberEntry *entries, size_t *out_count, FILE *err) {
  int close_it = 0;
  FILE *f = open_input(path, &close_it);
  char line[CLI_MAX_LINE];
  size_t count = 0;
  if (f == NULL) {
    fprintf(err, "langc: IO: cannot open %s\n", path);
    return 2;
  }
  while (fgets(line, sizeof line, f) != NULL) {
    char *toks[5];
    int nt = split_tokens(line, toks, 5);
    if (nt == 0)
      continue;
    if (strcmp(toks[0], "member") != 0)
      continue;
    if (nt != 3 || count >= FROST_MAX_SIGNERS) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: malformed member line in %s\n", path);
      return 2;
    }
    MemberEntry m;
    if (!parse_id(toks[1], &m.id_u, &m.id) || !parse_hex_fixed(m.pk_bytes, FROST_POINT_BYTES, toks[2])) {
      if (close_it) fclose(f);
      fprintf(err, "langc: USAGE: invalid member entry in %s\n", path);
      return 2;
    }
    if (!secp_decompress(&m.pk, m.pk_bytes)) {
      if (close_it) fclose(f);
      fprintf(err, "langc: FROST_MEMBER: invalid member point for participant %llu\n",
              (unsigned long long)m.id_u);
      return 1;
    }
    for (size_t i = 0; i < count; i++) {
      if (entries[i].id_u == m.id_u) {
        if (close_it) fclose(f);
        fprintf(err, "langc: FROST_MEMBER: duplicate member %llu\n", (unsigned long long)m.id_u);
        return 1;
      }
    }
    entries[count++] = m;
  }
  if (close_it)
    fclose(f);
  *out_count = count;
  return 0;
}

static int cmd_keygen(int argc, char **argv, FILE *out, FILE *err) {
  uint32_t t = 0;
  uint32_t n = 0;
  int has_t = 0;
  int has_n = 0;
  const char *seed_hex = NULL;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--t") == 0 && i + 1 < argc) {
      if (!parse_u32(argv[++i], &t))
        return frost_usage(err);
      has_t = 1;
      continue;
    }
    if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
      if (!parse_u32(argv[++i], &n))
        return frost_usage(err);
      has_n = 1;
      continue;
    }
    if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
      seed_hex = argv[++i];
      continue;
    }
    fprintf(err, "langc: USAGE: unknown keygen option '%s'\n", argv[i]);
    return 2;
  }
  if (!has_t || !has_n)
    return frost_usage(err);
  if (t < FROST_MIN_SIGNERS || t > n || n > FROST_MAX_SIGNERS) {
    fprintf(err, "langc: FROST_KEYGEN: require 2 <= t <= n <= %d\n", (int)FROST_MAX_SIGNERS);
    return 1;
  }
  FrostRng rng;
  if (!rng_init(&rng, seed_hex)) {
    fprintf(err, "langc: USAGE: invalid --seed hex\n");
    return 2;
  }
  Fe secret;
  Fe extra[FROST_MAX_SIGNERS];
  if (!rng_nonzero_scalar(&rng, &secret)) {
    fprintf(err, "langc: IO: cannot read entropy\n");
    return 2;
  }
  for (uint32_t j = 0; j + 1u < t; j++) {
    if (!rng_nonzero_scalar(&rng, &extra[j])) {
      fprintf(err, "langc: IO: cannot read entropy\n");
      return 2;
    }
  }
  FrostShare shares[FROST_MAX_SIGNERS];
  G1 vss[FROST_MAX_SIGNERS];
  G1 gpk;
  G1 mpks[FROST_MAX_SIGNERS];
  if (!frost_keygen_with_coeffs(&secret, extra, t, n, shares, vss, &gpk, mpks)) {
    fprintf(err, "langc: FROST_KEYGEN: key generation failed\n");
    return 1;
  }
  for (uint32_t i = 0; i < n; i++) {
    if (!frost_vss_verify(&shares[i], vss, t)) {
      fprintf(err, "langc: FROST_KEYGEN: internal VSS check failed\n");
      return 1;
    }
  }
  unsigned char pt[FROST_POINT_BYTES];
  unsigned char sc[FROST_SCALAR_BYTES];
  if (!secp_compress(pt, &gpk))
    return 1;
  fprintf(out, "threshold %u\nparticipants %u\ngroup_pk ", t, n);
  print_hex(out, pt, sizeof pt);
  fputc('\n', out);
  for (uint32_t j = 0; j < t; j++) {
    if (!secp_compress(pt, &vss[j]))
      return 1;
    fprintf(out, "vss %u ", j);
    print_hex(out, pt, sizeof pt);
    fputc('\n', out);
  }
  for (uint32_t i = 0; i < n; i++) {
    if (!secp_compress(pt, &mpks[i]))
      return 1;
    fprintf(out, "member %u ", i + 1u);
    print_hex(out, pt, sizeof pt);
    fputc('\n', out);
  }
  for (uint32_t i = 0; i < n; i++) {
    secp_scalar_to_bytes(sc, &shares[i].sk);
    fprintf(out, "share %u ", i + 1u);
    print_hex(out, sc, sizeof sc);
    fputc('\n', out);
  }
  return 0;
}

static int cmd_commit(int argc, char **argv, FILE *out, FILE *err) {
  const char *id_s = NULL;
  const char *share_hex = NULL;
  const char *seed_hex = NULL;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--id") == 0 && i + 1 < argc) {
      id_s = argv[++i];
      continue;
    }
    if (strcmp(argv[i], "--share") == 0 && i + 1 < argc) {
      share_hex = argv[++i];
      continue;
    }
    if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
      seed_hex = argv[++i];
      continue;
    }
    fprintf(err, "langc: USAGE: unknown commit option '%s'\n", argv[i]);
    return 2;
  }
  if (id_s == NULL || share_hex == NULL)
    return frost_usage(err);
  uint64_t id_u = 0;
  FrostShare share;
  if (!parse_id(id_s, &id_u, &share.id)) {
    fprintf(err, "langc: USAGE: invalid --id\n");
    return 2;
  }
  if (!parse_scalar_hex(&share.sk, share_hex)) {
    fprintf(err, "langc: USAGE: invalid --share hex scalar\n");
    return 2;
  }
  FrostRng rng;
  if (!rng_init(&rng, seed_hex)) {
    fprintf(err, "langc: USAGE: invalid --seed hex\n");
    return 2;
  }
  unsigned char hrand[32];
  unsigned char brand[32];
  if (!rng_bytes(&rng, hrand, sizeof hrand) || !rng_bytes(&rng, brand, sizeof brand)) {
    fprintf(err, "langc: IO: cannot read entropy\n");
    return 2;
  }
  FrostNonces nonces;
  FrostCommit comm;
  if (!frost_commit(&nonces, &comm, &share, hrand, brand)) {
    fprintf(err, "langc: FROST_COMMIT: commitment generation failed\n");
    return 1;
  }
  unsigned char sc[FROST_SCALAR_BYTES];
  unsigned char hpt[FROST_POINT_BYTES];
  unsigned char bpt[FROST_POINT_BYTES];
  if (!secp_compress(hpt, &comm.hiding) || !secp_compress(bpt, &comm.binding))
    return 1;
  fprintf(out, "id %llu\nhiding_nonce ", (unsigned long long)id_u);
  secp_scalar_to_bytes(sc, &nonces.hiding);
  print_hex(out, sc, sizeof sc);
  fputs("\nbinding_nonce ", out);
  secp_scalar_to_bytes(sc, &nonces.binding);
  print_hex(out, sc, sizeof sc);
  fprintf(out, "\ncommit %llu ", (unsigned long long)id_u);
  print_hex(out, hpt, sizeof hpt);
  fputc(' ', out);
  print_hex(out, bpt, sizeof bpt);
  fputc('\n', out);
  return 0;
}

static int cmd_sign(int argc, char **argv, FILE *out, FILE *err) {
  const char *id_s = NULL;
  const char *share_hex = NULL;
  const char *gpk_hex = NULL;
  const char *hn_hex = NULL;
  const char *bn_hex = NULL;
  const char *msg_hex = NULL;
  const char *commits_path = NULL;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--id") == 0 && i + 1 < argc) { id_s = argv[++i]; continue; }
    if (strcmp(argv[i], "--share") == 0 && i + 1 < argc) { share_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--group-pk") == 0 && i + 1 < argc) { gpk_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--hiding-nonce") == 0 && i + 1 < argc) { hn_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--binding-nonce") == 0 && i + 1 < argc) { bn_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--msg") == 0 && i + 1 < argc) { msg_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--commits") == 0 && i + 1 < argc) { commits_path = argv[++i]; continue; }
    fprintf(err, "langc: USAGE: unknown sign option '%s'\n", argv[i]);
    return 2;
  }
  if (id_s == NULL || share_hex == NULL || gpk_hex == NULL || hn_hex == NULL ||
      bn_hex == NULL || msg_hex == NULL || commits_path == NULL)
    return frost_usage(err);
  uint64_t id_u = 0;
  FrostShare share;
  FrostNonces nonces;
  G1 gpk;
  unsigned char msg[CLI_MAX_MSG];
  size_t msg_len = 0;
  if (!parse_id(id_s, &id_u, &share.id) || !parse_scalar_hex(&share.sk, share_hex) ||
      !parse_scalar_hex(&nonces.hiding, hn_hex) || !parse_scalar_hex(&nonces.binding, bn_hex) ||
      !parse_hex_var(msg, sizeof msg, &msg_len, msg_hex)) {
    fprintf(err, "langc: USAGE: invalid hex argument to sign\n");
    return 2;
  }
  if (!parse_point_hex(&gpk, gpk_hex)) {
    fprintf(err, "langc: FROST_SIGN: invalid group public key\n");
    return 1;
  }
  FrostCommit comms[FROST_MAX_SIGNERS];
  uint64_t id_nums[FROST_MAX_SIGNERS];
  size_t count = 0;
  int rc = read_commits(commits_path, comms, id_nums, &count, err);
  if (rc != 0)
    return rc;
  FrostSigShare sig_share;
  if (!frost_sign(&sig_share, &share, &gpk, &nonces, msg, msg_len, comms, count)) {
    fprintf(err, "langc: FROST_SIGN: signature share generation failed\n");
    return 1;
  }
  unsigned char sc[FROST_SCALAR_BYTES];
  secp_scalar_to_bytes(sc, &sig_share.z);
  fprintf(out, "sig_share %llu ", (unsigned long long)id_u);
  print_hex(out, sc, sizeof sc);
  fputc('\n', out);
  return 0;
}

static int cmd_aggregate(int argc, char **argv, FILE *out, FILE *err) {
  const char *gpk_hex = NULL;
  const char *msg_hex = NULL;
  const char *commits_path = NULL;
  const char *shares_path = NULL;
  const char *members_path = NULL;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--group-pk") == 0 && i + 1 < argc) { gpk_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--msg") == 0 && i + 1 < argc) { msg_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--commits") == 0 && i + 1 < argc) { commits_path = argv[++i]; continue; }
    if (strcmp(argv[i], "--shares") == 0 && i + 1 < argc) { shares_path = argv[++i]; continue; }
    if (strcmp(argv[i], "--members") == 0 && i + 1 < argc) { members_path = argv[++i]; continue; }
    fprintf(err, "langc: USAGE: unknown aggregate option '%s'\n", argv[i]);
    return 2;
  }
  if (gpk_hex == NULL || msg_hex == NULL || commits_path == NULL || shares_path == NULL)
    return frost_usage(err);
  unsigned char msg[CLI_MAX_MSG];
  size_t msg_len = 0;
  G1 gpk;
  if (!parse_hex_var(msg, sizeof msg, &msg_len, msg_hex)) {
    fprintf(err, "langc: USAGE: invalid --msg hex\n");
    return 2;
  }
  if (!parse_point_hex(&gpk, gpk_hex)) {
    fprintf(err, "langc: FROST_AGGREGATE: invalid group public key\n");
    return 1;
  }
  FrostCommit comms[FROST_MAX_SIGNERS];
  uint64_t id_nums[FROST_MAX_SIGNERS];
  size_t comm_count = 0;
  int rc = read_commits(commits_path, comms, id_nums, &comm_count, err);
  if (rc != 0)
    return rc;
  FrostSigShare shares[FROST_MAX_SIGNERS];
  size_t share_count = 0;
  rc = read_shares(shares_path, shares, &share_count, err);
  if (rc != 0)
    return rc;
  if (share_count != comm_count) {
    fprintf(err, "langc: FROST_AGGREGATE: commitment count (%zu) != share count (%zu)\n",
            comm_count, share_count);
    return 1;
  }
  G1 aligned_pks[FROST_MAX_SIGNERS];
  const G1 *member_pks_arg = NULL;
  if (members_path != NULL) {
    MemberEntry entries[FROST_MAX_SIGNERS];
    size_t mcount = 0;
    rc = read_members(members_path, entries, &mcount, err);
    if (rc != 0)
      return rc;
    for (size_t i = 0; i < comm_count; i++) {
      int got = 0;
      for (size_t j = 0; j < mcount; j++) {
        if (entries[j].id_u == id_nums[i]) {
          aligned_pks[i] = entries[j].pk;
          got = 1;
          break;
        }
      }
      if (!got) {
        fprintf(err, "langc: FROST_MEMBER: missing public key for participant %llu\n",
                (unsigned long long)id_nums[i]);
        return 1;
      }
    }
    member_pks_arg = aligned_pks;
  }
  FrostSig sig;
  size_t bad_idx = comm_count;
  if (!frost_aggregate(&sig, comms, shares, comm_count, &gpk, member_pks_arg, msg, msg_len,
                       &bad_idx)) {
    if (bad_idx < comm_count) {
      fprintf(err, "langc: FROST_BAD_SHARE: invalid signature share for participant %llu\n",
              (unsigned long long)id_nums[bad_idx]);
      return 1;
    }
    fprintf(err, "langc: FROST_AGGREGATE: signature aggregation or verification failed\n");
    return 1;
  }
  unsigned char sig_bytes[FROST_SIG_BYTES];
  if (!frost_sig_encode(sig_bytes, &sig))
    return 1;
  fputs("sig ", out);
  print_hex(out, sig_bytes, sizeof sig_bytes);
  fputc('\n', out);
  return 0;
}

static int cmd_verify(int argc, char **argv, FILE *out, FILE *err) {
  const char *gpk_hex = NULL;
  const char *msg_hex = NULL;
  const char *sig_hex = NULL;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--group-pk") == 0 && i + 1 < argc) { gpk_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--msg") == 0 && i + 1 < argc) { msg_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--sig") == 0 && i + 1 < argc) { sig_hex = argv[++i]; continue; }
    fprintf(err, "langc: USAGE: unknown verify option '%s'\n", argv[i]);
    return 2;
  }
  if (gpk_hex == NULL || msg_hex == NULL || sig_hex == NULL)
    return frost_usage(err);
  unsigned char pk[FROST_POINT_BYTES];
  unsigned char sig[FROST_SIG_BYTES];
  unsigned char msg[CLI_MAX_MSG];
  size_t msg_len = 0;
  if (!parse_hex_fixed(pk, sizeof pk, gpk_hex) || !parse_hex_fixed(sig, sizeof sig, sig_hex) ||
      !parse_hex_var(msg, sizeof msg, &msg_len, msg_hex)) {
    fprintf(err, "langc: USAGE: invalid hex length or digit in verify\n");
    return 2;
  }
  if (!frost_verify(pk, msg, msg_len, sig)) {
    fputs("langc: FROST_VERIFY: invalid signature\n", err);
    return 1;
  }
  fputs("ok\n", out);
  return 0;
}

static int cmd_amend_msg(int argc, char **argv, FILE *out, FILE *err) {
  const char *prev_hex = NULL;
  const char *next_hex = NULL;
  const char *gpk_hex = NULL;
  const char *members_path = NULL;
  const char *mhash_hex = NULL;
  uint64_t epoch = 0;
  uint64_t ruleset = 0;
  uint32_t t = 0;
  uint32_t n = 0;
  int has_epoch = 0;
  int has_t = 0;
  int has_n = 0;
  int has_ruleset = 0;
  unsigned char params[CLI_MAX_PARAMS][FROST_SCALAR_BYTES];
  uint32_t param_count = 0;
  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "--prev") == 0 && i + 1 < argc) { prev_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--next") == 0 && i + 1 < argc) { next_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--epoch") == 0 && i + 1 < argc) {
      if (!parse_u64(argv[++i], &epoch)) return frost_usage(err);
      has_epoch = 1;
      continue;
    }
    if (strcmp(argv[i], "--t") == 0 && i + 1 < argc) {
      if (!parse_u32(argv[++i], &t)) return frost_usage(err);
      has_t = 1;
      continue;
    }
    if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
      if (!parse_u32(argv[++i], &n)) return frost_usage(err);
      has_n = 1;
      continue;
    }
    if (strcmp(argv[i], "--group-pk") == 0 && i + 1 < argc) { gpk_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--members") == 0 && i + 1 < argc) { members_path = argv[++i]; continue; }
    if (strcmp(argv[i], "--members-hash") == 0 && i + 1 < argc) { mhash_hex = argv[++i]; continue; }
    if (strcmp(argv[i], "--ruleset") == 0 && i + 1 < argc) {
      if (!parse_u64(argv[++i], &ruleset)) return frost_usage(err);
      has_ruleset = 1;
      continue;
    }
    if (strcmp(argv[i], "--param") == 0 && i + 1 < argc) {
      if (param_count >= CLI_MAX_PARAMS ||
          !parse_hex_fixed(params[param_count], FROST_SCALAR_BYTES, argv[++i])) {
        fprintf(err, "langc: USAGE: invalid --param U256 hex\n");
        return 2;
      }
      param_count++;
      continue;
    }
    fprintf(err, "langc: USAGE: unknown amend-msg option '%s'\n", argv[i]);
    return 2;
  }
  if (!has_epoch)
    return frost_usage(err);
  if (next_hex != NULL) {
    if (prev_hex == NULL || has_t || has_n || gpk_hex != NULL || members_path != NULL ||
        mhash_hex != NULL || has_ruleset || param_count > 0)
      return frost_usage(err);
    unsigned char prev_h[FROST_HASH_BYTES];
    unsigned char next_h[FROST_HASH_BYTES];
    unsigned char am[FROST_HASH_BYTES];
    if (!parse_hex_fixed(prev_h, sizeof prev_h, prev_hex) ||
        !parse_hex_fixed(next_h, sizeof next_h, next_hex)) {
      fprintf(err, "langc: USAGE: invalid 32-byte hash hex in amend-msg\n");
      return 2;
    }
    frost_amend_msg(am, prev_h, epoch, next_h);
    fputs("amend_msg ", out);
    print_hex(out, am, sizeof am);
    fputc('\n', out);
    return 0;
  }
  if (!has_t || !has_n || gpk_hex == NULL || (members_path == NULL) == (mhash_hex == NULL))
    return frost_usage(err);
  if (n == 0 || n > FROST_MAX_SIGNERS) {
    fprintf(err, "langc: USAGE: require 1 <= n <= %d\n", (int)FROST_MAX_SIGNERS);
    return 2;
  }
  if (t < 2u || t > n || t <= n / 2u) {
    fprintf(err, "langc: USAGE: require 2 <= t <= n and t > n / 2 (the checker refuses other thresholds)\n");
    return 2;
  }
  unsigned char gpk[FROST_POINT_BYTES];
  G1 gpk_pt;
  if (!parse_hex_fixed(gpk, sizeof gpk, gpk_hex) || !secp_decompress(&gpk_pt, gpk)) {
    fprintf(err, "langc: USAGE: invalid --group-pk; use a SEC1 compressed secp256k1 point\n");
    return 2;
  }
  unsigned char mhash[FROST_HASH_BYTES];
  if (members_path != NULL) {
    MemberEntry entries[FROST_MAX_SIGNERS];
    unsigned char ordered_pks[FROST_MAX_SIGNERS][FROST_POINT_BYTES];
    size_t mcount = 0;
    int rc = read_members(members_path, entries, &mcount, err);
    if (rc != 0)
      return rc;
    if (mcount != n) {
      fprintf(err, "langc: FROST_MEMBER: expected %u members, got %zu\n", n, mcount);
      return 1;
    }
    for (uint32_t i = 0; i < n; i++) {
      int got = 0;
      for (size_t j = 0; j < mcount; j++) {
        if (entries[j].id_u == (uint64_t)(i + 1u)) {
          memcpy(ordered_pks[i], entries[j].pk_bytes, FROST_POINT_BYTES);
          got = 1;
          break;
        }
      }
      if (!got) {
        fprintf(err, "langc: FROST_MEMBER: missing member %u\n", i + 1u);
        return 1;
      }
    }
    if (!frost_members_hash(mhash, &ordered_pks[0][0], n))
      return 1;
    fputs("members_hash ", out);
    print_hex(out, mhash, sizeof mhash);
    fputc('\n', out);
  } else {
    if (!parse_hex_fixed(mhash, sizeof mhash, mhash_hex)) {
      fprintf(err, "langc: USAGE: invalid --members-hash hex\n");
      return 2;
    }
  }
  unsigned char chash[FROST_HASH_BYTES];
  if (!frost_constitution_hash(chash, epoch, t, n, gpk, mhash, ruleset,
                               param_count > 0 ? &params[0][0] : NULL, param_count))
    return 1;
  fputs("constitution_hash ", out);
  print_hex(out, chash, sizeof chash);
  fputc('\n', out);
  if (prev_hex != NULL) {
    unsigned char prev_h[FROST_HASH_BYTES];
    unsigned char am[FROST_HASH_BYTES];
    if (!parse_hex_fixed(prev_h, sizeof prev_h, prev_hex)) {
      fprintf(err, "langc: USAGE: invalid --prev hash hex\n");
      return 2;
    }
    frost_amend_msg(am, prev_h, epoch, chash);
    fputs("amend_msg ", out);
    print_hex(out, am, sizeof am);
    fputc('\n', out);
  }
  return 0;
}

int frost_cli(int argc, char **argv, FILE *out, FILE *err) {
  FrostSubcmd subcmd;
  if (argc < 1 || !lookup_subcmd(argv[0], &subcmd)) {
    fprintf(err, "langc: USAGE: unknown frost subcommand '%s'\n", argc < 1 ? "" : argv[0]);
    return frost_usage(err);
  }
  switch (subcmd) {
    case FROST_CMD_KEYGEN:
      return cmd_keygen(argc - 1, argv + 1, out, err);
    case FROST_CMD_COMMIT:
      return cmd_commit(argc - 1, argv + 1, out, err);
    case FROST_CMD_SIGN:
      return cmd_sign(argc - 1, argv + 1, out, err);
    case FROST_CMD_AGGREGATE:
      return cmd_aggregate(argc - 1, argv + 1, out, err);
    case FROST_CMD_VERIFY:
      return cmd_verify(argc - 1, argv + 1, out, err);
    case FROST_CMD_AMEND_MSG:
      return cmd_amend_msg(argc - 1, argv + 1, out, err);
  }
  return 2;
}
