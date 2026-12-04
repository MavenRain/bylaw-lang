/* Domain declaration regressions use the same parser and checker as langc. */
#include <stdio.h>
#include <string.h>

#include "front/blsag.h"
#include "front/bn254.h"
#include "front/check.h"
#include "front/frost.h"
#include "front/gov.h"
#include "front/keccak.h"
#include "front/lexer.h"
#include "front/parser.h"
#include "front/secp256k1.h"
#include "front/sha256.h"
#include "wasm_bn254.h"
#include "wasm_frost.h"

static int domain(const char *text, const char *want) {
  Arena arena;
  Diag diag;
  TokenList tokens = {0};
  DeclList decls = {0};
  Machine machine;
  arena_init(&arena, (size_t)1 << 24);
  diag_init(&diag);
  int ok = lex_source(&arena, "test-domain", text, strlen(text), &tokens, &diag)
    && parse_source(&arena, "test-domain", ORIGIN_DOMAIN, &tokens, &decls, &diag)
    && check_program(&arena, &decls, &machine, &diag);
  int passed = want == NULL ? ok : !ok && diag.code != NULL && strcmp(diag.code, want) == 0;
  if (!passed) {
    fprintf(stderr, "FAIL domain: wanted %s, got %s: %s\n", want == NULL ? "ok" : want,
            ok ? "ok" : diag.code == NULL ? "no diagnostic" : diag.code, text);
  }
  arena_release(&arena);
  return passed;
}

/* S5 U1: SHA-256 (FIPS 180-4), expand_message_xmd (RFC 9380 K.1) and
   secp256k1 (SEC 2) regressions. */
static int expect(int cond, const char *what, int *count) {
  (*count)++;
  if (!cond) fprintf(stderr, "FAIL %s\n", what);
  return cond;
}

static int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

/* The N bytes of the lowercase hex text HEX at OUT; 0 on a bad text. */
static int hex_bytes(unsigned char *out, size_t n, const char *hex) {
  if (strlen(hex) != 2 * n) return 0;
  for (size_t i = 0; i < n; i++) {
    int hi = hex_digit(hex[2 * i]);
    int lo = hex_digit(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return 0;
    out[i] = (unsigned char)(hi * 16 + lo);
  }
  return 1;
}

static int bytes_are(const unsigned char *got, size_t n, const char *hex) {
  unsigned char want[256];
  return n <= sizeof want && hex_bytes(want, n, hex) && memcmp(got, want, n) == 0;
}

static int digest_is(const char *msg, const char *hex) {
  unsigned char d[SHA256_DIGEST];
  sha256((const unsigned char *)msg, strlen(msg), d);
  return bytes_are(d, sizeof d, hex);
}

static const char XMD_DST[] = "QUUX-V01-CS02-with-expander-SHA256-128";

static int xmd_is(const unsigned char *msg, size_t msg_len, size_t len, const char *hex) {
  unsigned char out[128];
  return len <= sizeof out &&
         expand_message_xmd(out, len, msg, msg_len, (const unsigned char *)XMD_DST, strlen(XMD_DST)) &&
         bytes_are(out, len, hex);
}

static int sha256_tests(void) {
  static unsigned char big[8161];
  static unsigned char chunk[1000];
  static unsigned char q128[133];
  static unsigned char a512[517];
  unsigned char d1[SHA256_DIGEST];
  unsigned char d2[SHA256_DIGEST];
  unsigned char data[200];
  Sha256 c;
  int n = 0;
  int ok = 1;
  ok &= expect(digest_is("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), "sha256 empty", &n);
  ok &= expect(digest_is("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256 abc", &n);
  ok &= expect(digest_is("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), "sha256 448 bits", &n);
  memset(chunk, 'a', sizeof chunk);
  sha256_init(&c);
  for (unsigned i = 0; i < 1000u; i++)
    sha256_update(&c, chunk, sizeof chunk);
  sha256_final(&c, d1);
  ok &= expect(bytes_are(d1, sizeof d1, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"),
               "sha256 one million a", &n);
  /* The stream gives the one-shot digest for each split, across the 55, 56
     and 64 byte pad edges. */
  for (unsigned i = 0; i < sizeof data; i++)
    data[i] = (unsigned char)(7u * i + 3u);
  for (size_t size = 54; size <= 66; size += 4) {
    for (size_t cut = 0; cut <= size; cut += 11) {
      sha256(data, size, d1);
      sha256_init(&c);
      sha256_update(&c, data, cut);
      sha256_update(&c, data + cut, size - cut);
      sha256_final(&c, d2);
      ok &= expect(memcmp(d1, d2, sizeof d1) == 0, "sha256 stream split", &n);
    }
  }
  memcpy(q128, "q128_", 5);
  memset(q128 + 5, 'q', 128);
  memcpy(a512, "a512_", 5);
  memset(a512 + 5, 'a', 512);
  ok &= expect(xmd_is(NULL, 0, 32, "68a985b87eb6b46952128911f2a4412bbc302a9d759667f87f7a21d803f07235"), "xmd empty 32", &n);
  ok &= expect(xmd_is((const unsigned char *)"abc", 3, 32,
                      "d8ccab23b5985ccea865c6c97b6e5b8350e794e603b4b97902f53a8a0d605615"), "xmd abc 32", &n);
  ok &= expect(xmd_is((const unsigned char *)"abcdef0123456789", 16, 32,
                      "eff31487c770a893cfb36f912fbfcbff40d5661771ca4b2cb4eafe524333f5c1"), "xmd abcdef 32", &n);
  ok &= expect(xmd_is(q128, sizeof q128, 32, "b23a1d2b4d97b2ef7785562a7e8bac7eed54ed6e97e29aa51bfe3f12ddad1ff9"),
               "xmd q128 32", &n);
  ok &= expect(xmd_is(a512, sizeof a512, 32, "4623227bcc01293b8c130bf771da8c298dede7383243dc0993d2d94823958c4c"),
               "xmd a512 32", &n);
  ok &= expect(xmd_is(NULL, 0, 128,
                      "af84c27ccfd45d41914fdff5df25293e221afc53d8ad2ac06d5e3e29485dadbee0d121587713a3e0dd4d5e69e93eb7cd"
                      "4f5df4cd103e188cf60cb02edc3edf18eda8576c412b18ffb658e3dd6ec849469b979d444cf7b26911a08e63cf31f9dc"
                      "c541708d3491184472c2c29bb749d4286b004ceb5ee6b9a7fa5b646c993f0ced"), "xmd empty 128", &n);
  ok &= expect(xmd_is((const unsigned char *)"abc", 3, 128,
                      "abba86a6129e366fc877aab32fc4ffc70120d8996c88aee2fe4b32d6c7b6437a647e6c3163d40b76a73cf6a5674ef1d8"
                      "90f95b664ee0afa5359a5c4e07985635bbecbac65d747d3d2da7ec2b8221b17b0ca9dc8a1ac1c07ea6a1e60583e2cb00"
                      "058e77b7b72a298425cd1b941ad4ec65e8afc50303a22c0f99b0509b4c895f40"), "xmd abc 128", &n);
  ok &= expect(expand_message_xmd(big, 8160, NULL, 0, (const unsigned char *)XMD_DST, strlen(XMD_DST)) == 1,
               "xmd ell 255 accepted", &n);
  ok &= expect(expand_message_xmd(big, 8161, NULL, 0, (const unsigned char *)XMD_DST, strlen(XMD_DST)) == 0,
               "xmd ell 256 refused", &n);
  ok &= expect(expand_message_xmd(big, 32, NULL, 0, big, 256) == 0, "xmd dst 256 refused", &n);
  if (ok) printf("sha256: %d vectors checked\n", n);
  return ok;
}

static int point_is(const G1 *p, const char *hex) {
  unsigned char got[SECP_POINT_BYTES];
  return secp_compress(got, p) && bytes_are(got, sizeof got, hex);
}

static int same_point(const G1 *a, const G1 *b) {
  return fe_eq(&a->x, &b->x) && fe_eq(&a->y, &b->y);
}

/* 1 when decompress refuses the hex text HEX and leaves the identity. */
static int refused(const char *hex) {
  unsigned char in[SECP_POINT_BYTES];
  G1 p;
  return hex_bytes(in, sizeof in, hex) && !secp_decompress(&p, in) && secp_is_identity(&p);
}

static const char *const MULTIPLES[8] = {
  "0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798",
  "02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5",
  "02f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9",
  "02e493dbf1c10d80f3581e4904930b1404cc6c13900ee0758474fa94abe8c4cd13",
  "022f8bde4d1a07209355b4a7250a5c5128e88b84bddc619ab7cba8d569b240efe4",
  "03fff97bd5755eeea420453a14355235d382f6472f8568a18b2f057a1460297556",
  "025cbdf0646e5db4eaa398f365f2ea7a0e3d419b7e0330e39ce92bddedcac4f9bc",
  "022f01e5e15cca351daff3843fb70f3c2f0a1bdd05e5af888a67784ef3e10a2a01"
};

static const char Q_HEX[] = "fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141";
static const char Q1_HEX[] = "fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364140";

static int secp_tests(void) {
  static const U256 order = {{0xbfd25e8cd0364141ull, 0xbaaedce6af48a03bull, 0xfffffffffffffffeull, 0xffffffffffffffffull}};
  unsigned char buf[SECP_POINT_BYTES];
  unsigned char s32[SECP_SCALAR_BYTES];
  unsigned char wide[SECP_WIDE_BYTES];
  G1 g = SECP256K1_G;
  G1 p;
  G1 r;
  G1 id;
  Fe k;
  Fe one;
  int n = 0;
  int ok = 1;
  memset(&id, 0, sizeof id);
  fe_from_u64(&one, 1);
  ok &= expect(secp_on_curve(&g), "G on curve", &n);
  ok &= expect(!secp_on_curve(&id) && secp_is_identity(&id), "identity not on curve", &n);
  p = g;
  fe_add(&p.y, &p.y, &one, &SECP256K1_FP);
  ok &= expect(!secp_on_curve(&p), "G with y + 1 off curve", &n);
  memcpy(p.x.w, SECP256K1_FP.w, sizeof p.x.w);
  p.y = g.y;
  ok &= expect(!secp_on_curve(&p) && !secp_compress(buf, &p), "x = p refused", &n);
  ok &= expect(!secp_compress(buf, &id) && bytes_are(buf, sizeof buf, "000000000000000000000000000000000000000000000000000000000000000000"),
               "identity has no compressed form", &n);
  for (unsigned i = 0; i < 8u; i++) {
    fe_from_u64(&k, (uint64_t)(i + 1u));
    secp_mul(&p, &g, &k);
    ok &= expect(point_is(&p, MULTIPLES[i]), "k G compressed", &n);
    ok &= expect(secp_compress(buf, &p) && secp_decompress(&r, buf) && same_point(&p, &r), "k G round trip", &n);
    secp_neg(&r, &p);
    ok &= expect(secp_compress(buf, &r) && buf[0] == (unsigned char)(MULTIPLES[i][1] == '2' ? 0x03u : 0x02u),
                 "negation flips the parity", &n);
    ok &= expect(secp_decompress(&r, buf) && !same_point(&p, &r) && fe_eq(&p.x, &r.x), "odd parity decompress", &n);
  }
  secp_add(&p, &g, &g);
  ok &= expect(point_is(&p, MULTIPLES[1]), "G + G = 2G", &n);
  secp_mul(&r, &g, &one);
  secp_add(&p, &p, &r);
  ok &= expect(point_is(&p, MULTIPLES[2]), "2G + G = 3G", &n);
  secp_neg(&r, &g);
  secp_add(&p, &g, &r);
  ok &= expect(secp_is_identity(&p), "G - G = identity", &n);
  secp_add(&p, &id, &g);
  ok &= expect(same_point(&p, &g), "identity + G = G", &n);
  fe_from_u64(&k, 0);
  secp_mul(&p, &g, &k);
  ok &= expect(secp_is_identity(&p), "0 G = identity", &n);
  ec0_mul(&p, &g, &order, &SECP256K1_FP);
  ok &= expect(secp_is_identity(&p), "q G = identity", &n);
  ok &= expect(hex_bytes(s32, sizeof s32, Q1_HEX) && secp_scalar_from_bytes(&k, s32), "q - 1 scalar accepted", &n);
  secp_mul(&p, &g, &k);
  secp_neg(&r, &g);
  ok &= expect(same_point(&p, &r) && point_is(&p, "0379be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"),
               "(q - 1) G = -G", &n);
  secp_scalar_to_bytes(s32, &k);
  ok &= expect(bytes_are(s32, sizeof s32, Q1_HEX), "scalar round trip", &n);
  ok &= expect(hex_bytes(s32, sizeof s32, Q_HEX) && !secp_scalar_from_bytes(&k, s32), "q scalar refused", &n);
  memset(s32, 0xff, sizeof s32);
  ok &= expect(!secp_scalar_from_bytes(&k, s32), "2^256 - 1 scalar refused", &n);
  memset(s32, 0, sizeof s32);
  ok &= expect(secp_scalar_from_bytes(&k, s32), "zero scalar accepted", &n);
  memset(wide, 0xff, sizeof wide);
  secp_scalar_from_wide(&k, wide);
  secp_scalar_to_bytes(s32, &k);
  ok &= expect(bytes_are(s32, sizeof s32, "4551231950b75fc4402da1732fc9bec04551231950b75fc4402da1732fc9bebe"),
               "wide 2^384 - 1 mod q", &n);
  memset(wide, 0, sizeof wide);
  ok &= expect(hex_bytes(wide + 16, 32, Q_HEX), "wide q text", &n);
  secp_scalar_from_wide(&k, wide);
  secp_scalar_to_bytes(s32, &k);
  ok &= expect(bytes_are(s32, sizeof s32, "0000000000000000000000000000000000000000000000000000000000000000"),
               "wide q mod q = 0", &n);
  ok &= expect(refused("0079be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"), "prefix 00 refused", &n);
  ok &= expect(refused("0179be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"), "prefix 01 refused", &n);
  ok &= expect(refused("0479be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"), "prefix 04 refused", &n);
  ok &= expect(refused("ff79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"), "prefix ff refused", &n);
  ok &= expect(refused("02fffffffffffffffffffffffffffffffffffffffffffffffffffffffefffffc2f"), "x = p refused", &n);
  ok &= expect(refused("03ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"), "x = 2^256 - 1 refused", &n);
  ok &= expect(refused("020000000000000000000000000000000000000000000000000000000000000000"), "x = 0 refused", &n);
  ok &= expect(refused("030000000000000000000000000000000000000000000000000000000000000005"), "x = 5 no square", &n);
  if (ok) printf("secp256k1: %d checks passed\n", n);
  return ok;
}

/* S5 U2: RFC 9591 Appendix E.5 FROST(secp256k1, SHA-256) byte-for-byte
   vectors, 3-of-5 round-trip, tamper/encoding refusals and canonical hashes. */
static int scalar_is(const Fe *s, const char *hex) {
  unsigned char got[FROST_SCALAR_BYTES];
  secp_scalar_to_bytes(got, s);
  return bytes_are(got, sizeof got, hex);
}

static int frost_tests(void) {
  /* Official RFC 9591 Appendix E.5 FROST(secp256k1, SHA-256) constants. */
  static const char E5_GSK[] = "0d004150d27c3bf2a42f312683d35fac7394b1e9e318249c1bfe7f0795a83114";
  static const char E5_GPK[] = "02f37c34b66ced1fb51c34a90bdae006901f10625cc06c4f64663b0eae87d87b4f";
  static const char E5_C1[]  = "fbf85eadae3058ea14f19148bb72b45e4399c0b16028acaf0395c9b03c823579";
  static const char E5_VSS1[] = "033edecb0840954631b668f2ccd1250832007486de1dbe3d08b84466b26e215eec";
  static const char E5_SK1[] = "08f89ffe80ac94dcb920c26f3f46140bfc7f95b493f8310f5fc1ea2b01f4254c";
  static const char E5_SK2[] = "04f0feac2edcedc6ce1253b7fab8c86b856a797f44d83d82a385554e6e401984";
  static const char E5_SK3[] = "00e95d59dd0d46b0e303e500b62b7ccb0e555d49f5b849f5e748c071da8c0dbc";
  static const char E5_PK1[] = "026baee4bf7d4b9c4567dfff6f3c2c76df5c082e9320cd8187d6ab5965bc5a119a";
  static const char E5_PK2[] = "03dacc9463e5186f3c81ae1b314f7b09001a22b28bb56ad0abd3f376818f9604ab";
  static const char E5_PK3[] = "031404710e938032db0d4f6a4cd20ae37384be98ba9fe05b42d139361202b391e6";
  static const char E5_P1_HR[] = "7ea5ed09af19f6ff21040c07ec2d2adbd35b759da5a401d4c99dd26b82391cb2";
  static const char E5_P1_BR[] = "47acab018f116020c10cb9b9abdc7ac10aae1b48ca6e36dc15acb6ec9be5cdc5";
  static const char E5_P1_HN[] = "841d3a6450d7580b4da83c8e618414d0f024391f2aeb511d7579224420aa81f0";
  static const char E5_P1_BN[] = "8d2624f532af631377f33cf44b5ac5f849067cae2eacb88680a31e77c79b5a80";
  static const char E5_P1_HC[] = "03c699af97d26bb4d3f05232ec5e1938c12f1e6ae97643c8f8f11c9820303f1904";
  static const char E5_P1_BC[] = "02fa2aaccd51b948c9dc1a325d77226e98a5a3fe65fe9ba213761a60123040a45e";
  static const char E5_P1_RHO[] = "3e08fe561e075c653cbfd46908a10e7637c70c74f0a77d5fd45d1a750c739ec6";
  static const char E5_P1_BFI[] =
      "02f37c34b66ced1fb51c34a90bdae006901f10625cc06c4f64663b0eae87d87b4f"
      "ff9b5210ffbb3c07a73a7c8935be4a8c62cf015f6cf7ade6efac09a6513540fc"
      "3f5a816aaebc2114a811a415d7a55db7c5cbc1cf27183e79dd9def941b5d4801"
      "0000000000000000000000000000000000000000000000000000000000000001";
  static const char E5_P3_HR[] = "e6cc56ccbd0502b3f6f831d91e2ebd01c4de0479e0191b66895a4ffd9b68d544";
  static const char E5_P3_BR[] = "7203d55eb82a5ca0d7d83674541ab55f6e76f1b85391d2c13706a89a064fd5b9";
  static const char E5_P3_HN[] = "2b19b13f193f4ce83a399362a90cdc1e0ddcd83e57089a7af0bdca71d47869b2";
  static const char E5_P3_BN[] = "7a443bde83dc63ef52dda354005225ba0e553243402a4705ce28ffaafe0f5b98";
  static const char E5_P3_HC[] = "03077507ba327fc074d2793955ef3410ee3f03b82b4cdc2370f71d865beb926ef6";
  static const char E5_P3_BC[] = "02ad53031ddfbbacfc5fbda3d3b0c2445c8e3e99cbc4ca2db2aa283fa68525b135";
  static const char E5_P3_RHO[] = "93f79041bb3fd266105be251adaeb5fd7f8b104fb554a4ba9a0becea48ddbfd7";
  static const char E5_P3_BFI[] =
      "02f37c34b66ced1fb51c34a90bdae006901f10625cc06c4f64663b0eae87d87b4f"
      "ff9b5210ffbb3c07a73a7c8935be4a8c62cf015f6cf7ade6efac09a6513540fc"
      "3f5a816aaebc2114a811a415d7a55db7c5cbc1cf27183e79dd9def941b5d4801"
      "0000000000000000000000000000000000000000000000000000000000000003";
  static const char E5_H4[] = "ff9b5210ffbb3c07a73a7c8935be4a8c62cf015f6cf7ade6efac09a6513540fc";
  static const char E5_H5[] = "3f5a816aaebc2114a811a415d7a55db7c5cbc1cf27183e79dd9def941b5d4801";
  static const char E5_R[] = "0205b6d04d3774c8929413e3c76024d54149c372d57aae62574ed74319b5ea14d0";
  static const char E5_CHAL[] = "7af30c3d74ab6346121058e2ad02da1803829fb1d0b9a95d12cfea8031ebb26d";
  static const char E5_SIG1[] = "c4fce1775a1e141fb579944166eab0d65eefe7b98d480a569bbbfcb14f91c197";
  static const char E5_SIG3[] = "0160fd0d388932f4826d2ebcd6b9eaba734f7c71cf25b4279a4ca2581e47b18d";
  static const char E5_SIG[] =
      "0205b6d04d3774c8929413e3c76024d54149c372d57aae62574ed74319b5ea14d0"
      "c65dde8492a7471437e6c2fe3da49b90d23f642b5c6dbe7e36089f096dd97324";
  static const unsigned char E5_MSG[4] = {'t', 'e', 's', 't'};

  unsigned char tmp[256];
  unsigned char gpk_b[FROST_POINT_BYTES];
  unsigned char sig_b[FROST_SIG_BYTES];
  unsigned char bad_sig[FROST_SIG_BYTES];
  unsigned char bad_pk[FROST_POINT_BYTES];
  unsigned char h1_b[32];
  unsigned char h2_b[32];
  unsigned char h3_b[32];
  unsigned char h4_b[32];
  Fe gsk;
  Fe c1;
  Fe one;
  Fe zero;
  Fe rec;
  Fe rhos[2];
  Fe chal;
  Fe h_out;
  G1 gpk;
  G1 vss[2];
  G1 mpks[3];
  G1 r_pt;
  G1 sign_pks[2];
  FrostShare shares[3];
  FrostShare sub[2];
  FrostShare bad_sh;
  FrostNonces n1;
  FrostNonces n3;
  FrostCommit comms[2];
  FrostCommit bad_comms[2];
  FrostSigShare s1;
  FrostSigShare s3;
  FrostSigShare sig_shares[2];
  FrostSig sig;
  FrostSig dec_sig;
  size_t bad_idx = 0;
  int n = 0;
  int ok = 1;

  fe_from_u64(&one, 1);
  fe_from_u64(&zero, 0);
  ok &= expect(hex_bytes(tmp, 32, E5_GSK) && secp_scalar_from_bytes(&gsk, tmp) &&
               hex_bytes(tmp, 32, E5_C1) && secp_scalar_from_bytes(&c1, tmp) &&
               frost_keygen_with_coeffs(&gsk, &c1, 2, 3, shares, vss, &gpk, mpks),
               "E5 keygen", &n);
  ok &= expect(point_is(&gpk, E5_GPK), "E5 group_public_key", &n);
  ok &= expect(point_is(&vss[0], E5_GPK) && point_is(&vss[1], E5_VSS1), "E5 vss commitments", &n);
  ok &= expect(scalar_is(&shares[0].sk, E5_SK1), "E5 P1 share", &n);
  ok &= expect(scalar_is(&shares[1].sk, E5_SK2), "E5 P2 share", &n);
  ok &= expect(scalar_is(&shares[2].sk, E5_SK3), "E5 P3 share", &n);
  ok &= expect(point_is(&mpks[0], E5_PK1), "E5 P1 pk", &n);
  ok &= expect(point_is(&mpks[1], E5_PK2), "E5 P2 pk", &n);
  ok &= expect(point_is(&mpks[2], E5_PK3), "E5 P3 pk", &n);
  ok &= expect(frost_vss_verify(&shares[0], vss, 2), "E5 P1 vss verify", &n);
  ok &= expect(frost_vss_verify(&shares[1], vss, 2), "E5 P2 vss verify", &n);
  ok &= expect(frost_vss_verify(&shares[2], vss, 2), "E5 P3 vss verify", &n);
  bad_sh = shares[1];
  fe_add(&bad_sh.sk, &bad_sh.sk, &one, &SECP256K1_FR);
  ok &= expect(!frost_vss_verify(&bad_sh, vss, 2), "E5 vss refuses tampered share", &n);
  bad_sh = shares[1];
  fe_from_u64(&bad_sh.id, 1);
  ok &= expect(!frost_vss_verify(&bad_sh, vss, 2), "E5 vss refuses wrong id", &n);
  sub[0] = shares[0];
  sub[1] = shares[2];
  ok &= expect(frost_combine_shares(&rec, sub, 2) && fe_eq(&rec, &gsk), "E5 combine P1+P3", &n);
  sub[0] = shares[1];
  sub[1] = shares[2];
  ok &= expect(frost_combine_shares(&rec, sub, 2) && fe_eq(&rec, &gsk), "E5 combine P2+P3", &n);

  frost_h4(h1_b, E5_MSG, sizeof E5_MSG);
  ok &= expect(bytes_are(h1_b, 32, E5_H4), "E5 H4(test)", &n);

  ok &= expect(hex_bytes(h1_b, 32, E5_P1_HR) && hex_bytes(h2_b, 32, E5_P1_BR) &&
               frost_commit(&n1, &comms[0], &shares[0], h1_b, h2_b), "E5 P1 commit", &n);
  ok &= expect(scalar_is(&n1.hiding, E5_P1_HN), "E5 P1 hiding_nonce", &n);
  ok &= expect(scalar_is(&n1.binding, E5_P1_BN), "E5 P1 binding_nonce", &n);
  ok &= expect(point_is(&comms[0].hiding, E5_P1_HC), "E5 P1 hiding_commitment", &n);
  ok &= expect(point_is(&comms[0].binding, E5_P1_BC), "E5 P1 binding_commitment", &n);

  ok &= expect(hex_bytes(h3_b, 32, E5_P3_HR) && hex_bytes(h4_b, 32, E5_P3_BR) &&
               frost_commit(&n3, &comms[1], &shares[2], h3_b, h4_b), "E5 P3 commit", &n);
  ok &= expect(scalar_is(&n3.hiding, E5_P3_HN), "E5 P3 hiding_nonce", &n);
  ok &= expect(scalar_is(&n3.binding, E5_P3_BN), "E5 P3 binding_nonce", &n);
  ok &= expect(point_is(&comms[1].hiding, E5_P3_HC), "E5 P3 hiding_commitment", &n);
  ok &= expect(point_is(&comms[1].binding, E5_P3_BC), "E5 P3 binding_commitment", &n);

  /* Encode commitment list directly and check H5 + H1 on official binding_factor_input. */
  secp_scalar_to_bytes(tmp, &comms[0].id);
  secp_compress(tmp + 32, &comms[0].hiding);
  secp_compress(tmp + 65, &comms[0].binding);
  secp_scalar_to_bytes(tmp + 98, &comms[1].id);
  secp_compress(tmp + 130, &comms[1].hiding);
  secp_compress(tmp + 163, &comms[1].binding);
  frost_h5(h1_b, tmp, 196);
  ok &= expect(bytes_are(h1_b, 32, E5_H5), "E5 H5(enc_comm)", &n);
  ok &= expect(hex_bytes(tmp, 129, E5_P1_BFI) && frost_h1(&h_out, tmp, 129) &&
               scalar_is(&h_out, E5_P1_RHO), "E5 H1(P1 bfi)", &n);
  ok &= expect(hex_bytes(tmp, 129, E5_P3_BFI) && frost_h1(&h_out, tmp, 129) &&
               scalar_is(&h_out, E5_P3_RHO), "E5 H1(P3 bfi)", &n);

  ok &= expect(frost_binding_factors(rhos, &gpk, comms, 2, E5_MSG, sizeof E5_MSG) &&
               scalar_is(&rhos[0], E5_P1_RHO), "E5 P1 binding_factor", &n);
  ok &= expect(scalar_is(&rhos[1], E5_P3_RHO), "E5 P3 binding_factor", &n);
  ok &= expect(frost_group_commitment(&r_pt, comms, rhos, 2) && point_is(&r_pt, E5_R),
               "E5 group_commitment R", &n);
  ok &= expect(frost_challenge(&chal, &r_pt, &gpk, E5_MSG, sizeof E5_MSG) &&
               scalar_is(&chal, E5_CHAL), "E5 challenge", &n);
  secp_compress(tmp, &r_pt);
  secp_compress(tmp + 33, &gpk);
  memcpy(tmp + 66, E5_MSG, sizeof E5_MSG);
  ok &= expect(frost_h2(&h_out, tmp, 70) && fe_eq(&h_out, &chal), "E5 H2 matches challenge", &n);

  ok &= expect(frost_sign(&s1, &shares[0], &gpk, &n1, E5_MSG, sizeof E5_MSG, comms, 2) &&
               scalar_is(&s1.z, E5_SIG1), "E5 P1 sig_share", &n);
  ok &= expect(frost_sign(&s3, &shares[2], &gpk, &n3, E5_MSG, sizeof E5_MSG, comms, 2) &&
               scalar_is(&s3.z, E5_SIG3), "E5 P3 sig_share", &n);
  ok &= expect(frost_verify_share(&shares[0].id, &mpks[0], &comms[0], &s1.z, comms, 2, &gpk,
                                  E5_MSG, sizeof E5_MSG), "E5 verify P1 share", &n);
  ok &= expect(frost_verify_share(&shares[2].id, &mpks[2], &comms[1], &s3.z, comms, 2, &gpk,
                                  E5_MSG, sizeof E5_MSG), "E5 verify P3 share", &n);
  fe_add(&h_out, &s3.z, &one, &SECP256K1_FR);
  ok &= expect(!frost_verify_share(&shares[2].id, &mpks[2], &comms[1], &h_out, comms, 2, &gpk,
                                   E5_MSG, sizeof E5_MSG), "E5 reject tampered share", &n);

  sig_shares[0] = s1;
  sig_shares[1] = s3;
  sign_pks[0] = mpks[0];
  sign_pks[1] = mpks[2];
  ok &= expect(frost_aggregate(&sig, comms, sig_shares, 2, &gpk, sign_pks, E5_MSG, sizeof E5_MSG,
                               &bad_idx) &&
               frost_sig_encode(sig_b, &sig) && bytes_are(sig_b, sizeof sig_b, E5_SIG),
               "E5 aggregate final sig", &n);
  ok &= expect(secp_compress(gpk_b, &gpk) && frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, sig_b),
               "E5 frost_verify accepts", &n);

  /* Tamper and bad-encoding refusals. */
  ok &= expect(!frost_verify(gpk_b, (const unsigned char *)"tesu", 4, sig_b),
               "verify refuses wrong msg", &n);
  ok &= expect(!frost_verify(gpk_b, NULL, 0, sig_b), "verify refuses empty msg", &n);
  secp_compress(bad_pk, &mpks[0]);
  ok &= expect(!frost_verify(bad_pk, E5_MSG, sizeof E5_MSG, sig_b),
               "verify refuses wrong pk", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  bad_sig[0] = (unsigned char)(bad_sig[0] == 0x02u ? 0x03u : 0x02u);
  ok &= expect(!frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, bad_sig),
               "verify refuses flipped R parity", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  bad_sig[64] ^= 1u;
  ok &= expect(!frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, bad_sig),
               "verify refuses flipped z bit", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  hex_bytes(bad_sig + 33, 32, Q_HEX);
  ok &= expect(!frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, bad_sig),
               "verify refuses z = q", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  bad_sig[0] = 0x04u;
  ok &= expect(!frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, bad_sig),
               "verify refuses R prefix 04", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  bad_sig[0] = 0x00u;
  ok &= expect(!frost_verify(gpk_b, E5_MSG, sizeof E5_MSG, bad_sig),
               "verify refuses R prefix 00", &n);
  memcpy(bad_pk, gpk_b, sizeof bad_pk);
  bad_pk[0] = 0x04u;
  ok &= expect(!frost_verify(bad_pk, E5_MSG, sizeof E5_MSG, sig_b),
               "verify refuses PK prefix 04", &n);
  hex_bytes(bad_pk, 33, "030000000000000000000000000000000000000000000000000000000000000005");
  ok &= expect(!frost_verify(bad_pk, E5_MSG, sizeof E5_MSG, sig_b),
               "verify refuses off-curve PK", &n);
  memset(bad_sig, 0, sizeof bad_sig);
  ok &= expect(!frost_sig_decode(&dec_sig, bad_sig), "sig_decode refuses zero R", &n);
  memcpy(bad_sig, sig_b, sizeof bad_sig);
  hex_bytes(bad_sig + 33, 32, Q_HEX);
  ok &= expect(!frost_sig_decode(&dec_sig, bad_sig), "sig_decode refuses z = q", &n);

  /* Identifiable abort and protocol error refusals. */
  sig_shares[1].z = h_out;
  bad_idx = 99;
  ok &= expect(!frost_aggregate(&sig, comms, sig_shares, 2, &gpk, sign_pks, E5_MSG, sizeof E5_MSG,
                                &bad_idx) && bad_idx == 1u,
               "aggregate identifies bad share", &n);
  bad_comms[0] = comms[1];
  bad_comms[1] = comms[0];
  ok &= expect(!frost_binding_factors(rhos, &gpk, bad_comms, 2, E5_MSG, sizeof E5_MSG),
               "binding_factors refuses unsorted commits", &n);
  bad_comms[0] = comms[0];
  bad_comms[1] = comms[0];
  ok &= expect(!frost_binding_factors(rhos, &gpk, bad_comms, 2, E5_MSG, sizeof E5_MSG),
               "binding_factors refuses duplicate commits", &n);
  ok &= expect(!frost_binding_factors(rhos, &gpk, comms, 1, E5_MSG, sizeof E5_MSG),
               "binding_factors refuses single commit", &n);
  ok &= expect(!frost_sign(&s1, &shares[0], &gpk, &n3, E5_MSG, sizeof E5_MSG, comms, 2),
               "sign refuses mismatched nonces", &n);
  {
    Fe bad_ids[2];
    bad_ids[0] = zero;
    bad_ids[1] = one;
    ok &= expect(!frost_lagrange(&h_out, bad_ids, 2, &one), "lagrange refuses zero id", &n);
    bad_ids[0] = one;
    bad_ids[1] = one;
    ok &= expect(!frost_lagrange(&h_out, bad_ids, 2, &one), "lagrange refuses dup id", &n);
    fe_from_u64(&bad_ids[1], 2);
    fe_from_u64(&rec, 3);
    ok &= expect(!frost_lagrange(&h_out, bad_ids, 2, &rec), "lagrange refuses missing target", &n);
  }
  ok &= expect(!frost_keygen_with_coeffs(&gsk, &c1, 1, 3, shares, vss, &gpk, mpks),
               "keygen refuses t < 2", &n);
  ok &= expect(!frost_keygen_with_coeffs(&gsk, &c1, 4, 3, shares, vss, &gpk, mpks),
               "keygen refuses t > n", &n);
  ok &= expect(!frost_keygen_with_coeffs(&zero, &c1, 2, 3, shares, vss, &gpk, mpks),
               "keygen refuses zero secret", &n);

  /* 3-of-5 threshold round-trip with non-contiguous signers {2, 4, 5}. */
  {
    Fe sk5;
    Fe coeffs5[2];
    FrostShare sh5[5];
    FrostShare sub3[3];
    G1 vss5[3];
    G1 gpk5;
    G1 mpk5[5];
    G1 spk3[3];
    FrostNonces non3[3];
    FrostCommit com3[3];
    FrostSigShare ss3[3];
    unsigned char rand_a[32];
    unsigned char rand_b[32];
    unsigned char big_msg[100];
    unsigned char pk5_b[FROST_POINT_BYTES];
    int vss_ok = 1;
    size_t pick[3] = {1u, 3u, 4u}; /* P2, P4, P5 */
    fe_from_u64(&sk5, 0x123456789abcdef0ull);
    fe_from_u64(&coeffs5[0], 0xfedcba9876543211ull);
    fe_from_u64(&coeffs5[1], 0x0badf00ddeadbeefull);
    ok &= expect(frost_keygen_with_coeffs(&sk5, coeffs5, 3, 5, sh5, vss5, &gpk5, mpk5),
                 "3-of-5 keygen", &n);
    for (size_t i = 0; i < 5u; i++)
      vss_ok &= frost_vss_verify(&sh5[i], vss5, 3);
    for (size_t k = 0; k < 3u; k++)
      sub3[k] = sh5[pick[k]];
    ok &= expect(vss_ok && frost_combine_shares(&rec, sub3, 3) && fe_eq(&rec, &sk5),
                 "3-of-5 vss and combine", &n);
    for (size_t k = 0; k < 3u; k++) {
      memset(rand_a, (int)(0x10u + k), sizeof rand_a);
      memset(rand_b, (int)(0x20u + k), sizeof rand_b);
      frost_commit(&non3[k], &com3[k], &sh5[pick[k]], rand_a, rand_b);
      spk3[k] = mpk5[pick[k]];
    }
    secp_compress(pk5_b, &gpk5);
    for (size_t k = 0; k < 3u; k++)
      frost_sign(&ss3[k], &sh5[pick[k]], &gpk5, &non3[k], NULL, 0, com3, 3);
    ok &= expect(frost_aggregate(&sig, com3, ss3, 3, &gpk5, spk3, NULL, 0, NULL) &&
                 frost_sig_encode(sig_b, &sig) && frost_verify(pk5_b, NULL, 0, sig_b),
                 "3-of-5 empty msg sign and verify", &n);
    for (size_t i = 0; i < sizeof big_msg; i++)
      big_msg[i] = (unsigned char)(i * 13u + 5u);
    for (size_t k = 0; k < 3u; k++) {
      memset(rand_a, (int)(0x30u + k), sizeof rand_a);
      memset(rand_b, (int)(0x40u + k), sizeof rand_b);
      frost_commit(&non3[k], &com3[k], &sh5[pick[k]], rand_a, rand_b);
    }
    for (size_t k = 0; k < 3u; k++)
      frost_sign(&ss3[k], &sh5[pick[k]], &gpk5, &non3[k], big_msg, sizeof big_msg, com3, 3);
    ok &= expect(frost_aggregate(&sig, com3, ss3, 3, &gpk5, spk3, big_msg, sizeof big_msg, NULL) &&
                 frost_sig_encode(sig_b, &sig) &&
                 frost_verify(pk5_b, big_msg, sizeof big_msg, sig_b),
                 "3-of-5 100-byte msg sign and verify", &n);
  }

  /* Canonical governance hash vectors (shared by CLI, U3 and U4c). */
  {
    unsigned char mpk_b[3][FROST_POINT_BYTES];
    unsigned char param0[1][FROST_SCALAR_BYTES];
    unsigned char mh[FROST_HASH_BYTES];
    unsigned char ch0[FROST_HASH_BYTES];
    unsigned char ch1[FROST_HASH_BYTES];
    unsigned char am1[FROST_HASH_BYTES];
    secp_compress(mpk_b[0], &mpks[0]);
    secp_compress(mpk_b[1], &mpks[1]);
    secp_compress(mpk_b[2], &mpks[2]);
    memset(param0, 0, sizeof param0);
    param0[0][31] = 42u;
    ok &= expect(frost_members_hash(mh, &mpk_b[0][0], 3) &&
                 bytes_are(mh, 32, "0d854cf180153318a10bf1e3be012fef79f34fe7ecd42df9a673b4cb79f77769"),
                 "gov members_hash", &n);
    ok &= expect(frost_constitution_hash(ch0, 0, 2, 3, gpk_b, mh, 0, NULL, 0) &&
                 bytes_are(ch0, 32, "7e41d5416e65aab0aefd38b2bbb8aaca6665dbb54a9dd24bb24477e8137e4e05"),
                 "gov constitution_hash epoch 0", &n);
    ok &= expect(frost_constitution_hash(ch1, 1, 2, 3, gpk_b, mh, 1, &param0[0][0], 1) &&
                 bytes_are(ch1, 32, "1512b7241e59172eadecd49e71632afe1e6fe6c95ea5b0ae6e3d1c6bc2ab62fa"),
                 "gov constitution_hash epoch 1", &n);
    frost_amend_msg(am1, ch0, 1, ch1);
    ok &= expect(bytes_are(am1, 32, "4df3d2a828290930f3a405cd3c4017dd2afc79c4a7dbddd37710dc6ca1d9fa40"),
                 "gov amend_msg epoch 1", &n);
  }

  if (ok) printf("frost: %d vectors checked\n", n);
  return ok;
}

/* S5 U4b (D7): emit standalone Wasm FROST verifier module and vector file. */
static void fprint_hex(FILE *f, const unsigned char *buf, size_t n) {
  static const char HEX[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    fputc(HEX[(buf[i] >> 4) & 0xFu], f);
    fputc(HEX[buf[i] & 0xFu], f);
  }
}

static int check_wf_layout(void) {
  static const struct {
    unsigned off;
    unsigned len;
    const char *name;
  } RANGES[] = {
    {WF_OFF_MOD_FP, WF_MOD_BYTES, "MOD_FP"},
    {WF_OFF_MOD_FR, WF_MOD_BYTES, "MOD_FR"},
    {WF_OFF_SHA_K, 256u, "SHA_K"},
    {WF_OFF_SHA_H0, 32u, "SHA_H0"},
    {WF_OFF_G, 96u, "G"},
    {WF_OFF_CURVE_B, 32u, "CURVE_B"},
    {WF_OFF_EXP_SQRT, 32u, "EXP_SQRT"},
    {WF_OFF_EXP_INV, 32u, "EXP_INV"},
    {WF_OFF_DST_CHAL, 48u, "DST_CHAL"},
    {WF_OFF_PLAIN_ONE, 32u, "PLAIN_ONE"},
    {WF_OFF_ZERO, 32u, "ZERO"},
    {WF_OFF_SHA_W, 256u, "SHA_W"},
    {WF_OFF_SHA_ST, 32u, "SHA_ST"},
    {WF_OFF_SHA_PAD, 128u, "SHA_PAD"},
    {WF_OFF_FE_CIOS_T, 48u, "FE_CIOS_T"},
    {WF_OFF_FE_AS_TMP, 32u, "FE_AS_TMP"},
    {WF_OFF_FE_FB_TMP, 32u, "FE_FB_TMP"},
    {WF_OFF_FE_POW, 64u, "FE_POW"},
    {WF_OFF_SC_WIDE, 128u, "SC_WIDE"},
    {WF_OFF_SECP_DBL, 192u, "SECP_DBL"},
    {WF_OFF_SECP_ADD, 256u, "SECP_ADD"},
    {WF_OFF_SECP_MUL, 192u, "SECP_MUL"},
    {WF_OFF_SECP_DEC, 128u, "SECP_DEC"},
    {WF_OFF_SECP_EQ, 128u, "SECP_EQ"},
    {WF_OFF_XMD_SCR, 96u, "XMD_SCR"},
    {WF_OFF_XMD_PRE, 1280u, "XMD_PRE"},
    {WF_OFF_FV_PTS, 480u, "FV_PTS"},
    {WF_OFF_FV_SCAL, 144u, "FV_SCAL"},
    {WF_OFF_FV_XMD_IN, 1120u, "FV_XMD_IN"},
    {WF_OFF_IO_PK, 40u, "IO_PK"},
    {WF_OFF_IO_SIG, 72u, "IO_SIG"},
    {WF_OFF_IO_OUT, 48u, "IO_OUT"},
    {WF_OFF_IO_MSG, 1280u, "IO_MSG"},
  };
  unsigned prev_end = 0;
  for (size_t i = 0; i < sizeof RANGES / sizeof RANGES[0]; i++) {
    if ((RANGES[i].off & 7u) != 0 || RANGES[i].off < prev_end ||
        RANGES[i].off + RANGES[i].len > WF_MEM_BYTES) {
      fprintf(stderr, "FAIL wf layout %s\n", RANGES[i].name);
      return 0;
    }
    prev_end = RANGES[i].off + RANGES[i].len;
  }
  if (WF_DATA_BYTES > WF_MEM_BYTES || prev_end != WF_MEM_BYTES) {
    fprintf(stderr, "FAIL wf layout end %u != %u\n", prev_end, (unsigned)WF_MEM_BYTES);
    return 0;
  }
  return 1;
}

/* S5 U4c (D2, D6, D8, D9): assert governed amend memory map, packet ABI, and cost constants. */
static int check_amend_layout(void) {
  static const struct {
    unsigned off;
    unsigned len;
    const char *name;
  } MAP[] = {
    {0u, GOV_SLOT_BYTES, "SLOT"},
    {WF_AM_MEM_BASE, WF_DATA_BYTES, "WF_DATA"},
    {WF_AM_MEM_BASE + WF_DATA_BYTES, WF_MEM_BYTES - WF_DATA_BYTES, "WF_SCRATCH"},
    {WF_AM_BUF, WF_AM_PKT_BYTES, "AM_BUF"},
    {WF_AM_PRE, 2176u, "AM_PRE"},
    {WF_AM_MPRE, 128u, "AM_MPRE"},
    {WF_AM_ST, 32u, "AM_ST"},
    {WF_AM_CHASH, 32u, "AM_CHASH"},
    {WF_AM_MSG, 32u, "AM_MSG"},
    {WF_AM_PT, 96u, "AM_PT"},
  };
  unsigned prev_end = 0;
  unsigned dec_steps = 1u + 3u + 256u * 2u + 1u;
  unsigned verify_steps = 2u * dec_steps + (4u + 2u + 2u) + 2u + 1u + 2u * 256u * (7u + 16u) + 16u + 8u;
  unsigned amend_cost = 1u + 6u + dec_steps + 34u + 2u + verify_steps + 1u;
  if (WF_AM_MEM_BASE != GOV_SLOT_BYTES || WF_AM_BUF != 9272u || WF_AM_PRE != 11496u ||
      WF_AM_MPRE != 13672u || WF_AM_ST != 13800u || WF_AM_CHASH != 13832u ||
      WF_AM_MSG != 13864u || WF_AM_PT != 13896u || WF_AM_HEAP != 13992u) {
    fprintf(stderr, "FAIL amend layout constants\n");
    return 0;
  }
  for (size_t i = 0; i < sizeof MAP / sizeof MAP[0]; i++) {
    if ((MAP[i].off & 7u) != 0 || MAP[i].off != prev_end ||
        MAP[i].off + MAP[i].len > WF_AM_HEAP) {
      fprintf(stderr, "FAIL amend map %s\n", MAP[i].name);
      return 0;
    }
    prev_end = MAP[i].off + MAP[i].len;
  }
  if (prev_end != WF_AM_HEAP) {
    fprintf(stderr, "FAIL amend map end %u != %u\n", prev_end, (unsigned)WF_AM_HEAP);
    return 0;
  }
  if (WF_AM_OFF_EPOCH != 0u || WF_AM_OFF_RULESET != 8u || WF_AM_OFF_T != 16u ||
      WF_AM_OFF_N != 20u || WF_AM_OFF_PC != 24u || WF_AM_OFF_GROUP != 32u ||
      WF_AM_OFF_MHASH != 72u || WF_AM_OFF_SIG != 104u || WF_AM_OFF_PARAMS != 176u ||
      WF_AM_OFF_PARAMS + GOV_MAX_PARAMS * 32u != WF_AM_PKT_BYTES || WF_AM_PKT_BYTES != 2224u) {
    fprintf(stderr, "FAIL amend packet ABI\n");
    return 0;
  }
  if (WF_DEC_STEPS != dec_steps || WF_VERIFY_STEPS != verify_steps ||
      WF_AMEND_COST != amend_cost || WF_AMEND_COST != 13406u || WF_AMEND_DEPTH != 6u) {
    fprintf(stderr, "FAIL amend cost/depth constants\n");
    return 0;
  }
  return 1;
}

static int emit_sha_vec(FILE *vf, const unsigned char *msg, size_t len, const char *want_hex) {
  unsigned char digest[SHA256_DIGEST];
  sha256(msg, len, digest);
  if (want_hex != NULL && !bytes_are(digest, sizeof digest, want_hex)) {
    fprintf(stderr, "FAIL C positive control sha256 len=%lu\n", (unsigned long)len);
    return 0;
  }
  fputs("sha ", vf);
  fprint_hex(vf, digest, sizeof digest);
  fputc(' ', vf);
  fprint_hex(vf, msg, len);
  fputc('\n', vf);
  return 1;
}

static int emit_verify_vec(FILE *vf, int expect, const unsigned char pk[FROST_POINT_BYTES],
                           const unsigned char sig[FROST_SIG_BYTES], const unsigned char *msg,
                           size_t len, const char *label) {
  int got = frost_verify(pk, msg, len, sig);
  if (got != expect) {
    fprintf(stderr, "FAIL C positive control frost_verify %s: want %d got %d\n", label, expect, got);
    return 0;
  }
  fprintf(vf, "verify %d ", expect);
  fprint_hex(vf, pk, FROST_POINT_BYTES);
  fputc(' ', vf);
  fprint_hex(vf, sig, FROST_SIG_BYTES);
  fputc(' ', vf);
  fprint_hex(vf, msg, len);
  fputc('\n', vf);
  return 1;
}

static int frost_wasm_emit(const char *dir) {
  static const char E5_GPK[] = "02f37c34b66ced1fb51c34a90bdae006901f10625cc06c4f64663b0eae87d87b4f";
  static const char E5_SIG[] =
      "0205b6d04d3774c8929413e3c76024d54149c372d57aae62574ed74319b5ea14d0"
      "c65dde8492a7471437e6c2fe3da49b90d23f642b5c6dbe7e36089f096dd97324";
  static const unsigned char E5_MSG[4] = {'t', 'e', 's', 't'};
  static const char P_BE[] = "fffffffffffffffffffffffffffffffffffffffffffffffffffffffefffffc2f";
  static const char N_BE[] = "fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141";
  static const char NIST_448[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  static const char NIST_896[] =
      "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
      "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
  static const size_t EDGE_LENS[7] = {55, 56, 63, 64, 119, 120, WF_MSG_MAX};
  static const size_t EXTRA_LENS[3] = {0, 1, WF_MSG_MAX};
  char path[1024];
  unsigned char buf[WF_MSG_MAX];
  unsigned char e5_pk[FROST_POINT_BYTES];
  unsigned char e5_sig[FROST_SIG_BYTES];
  unsigned char bad_pk[FROST_POINT_BYTES];
  unsigned char bad_sig[FROST_SIG_BYTES];
  unsigned char bad_msg[4];
  FILE *wf = NULL;
  FILE *vf = NULL;
  int ok = 1;

  if (!check_wf_layout()) return 0;

  if ((size_t)snprintf(path, sizeof path, "%s/frost.wasm", dir) >= sizeof path) {
    fprintf(stderr, "FAIL path too long\n");
    return 0;
  }
  wf = fopen(path, "wb");
  if (wf == NULL) {
    fprintf(stderr, "FAIL open %s\n", path);
    return 0;
  }
  ok = wf_test_module(wf, stderr);
  if (fclose(wf) != 0) ok = 0;
  if (!ok) return 0;

  if ((size_t)snprintf(path, sizeof path, "%s/frost-vectors.txt", dir) >= sizeof path) {
    fprintf(stderr, "FAIL path too long\n");
    return 0;
  }
  vf = fopen(path, "w");
  if (vf == NULL) {
    fprintf(stderr, "FAIL open %s\n", path);
    return 0;
  }
  fprintf(vf, "# io %u %u %u %u\n", (unsigned)WF_OFF_IO_PK, (unsigned)WF_OFF_IO_SIG,
          (unsigned)WF_OFF_IO_OUT, (unsigned)WF_OFF_IO_MSG);

  /* NIST SHA-256 vectors and pad-edge lengths. */
  ok &= emit_sha_vec(vf, (const unsigned char *)"", 0,
                     "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  ok &= emit_sha_vec(vf, (const unsigned char *)"abc", 3,
                     "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  ok &= emit_sha_vec(vf, (const unsigned char *)NIST_448, strlen(NIST_448),
                     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  ok &= emit_sha_vec(vf, (const unsigned char *)NIST_896, strlen(NIST_896),
                     "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
  for (size_t i = 0; i < sizeof buf; i++) buf[i] = (unsigned char)(7u * i + 3u);
  for (size_t k = 0; k < sizeof EDGE_LENS / sizeof EDGE_LENS[0]; k++) {
    ok &= emit_sha_vec(vf, buf, EDGE_LENS[k], NULL);
  }

  /* Valid RFC 9591 Appendix E.5 vector. */
  ok &= hex_bytes(e5_pk, sizeof e5_pk, E5_GPK);
  ok &= hex_bytes(e5_sig, sizeof e5_sig, E5_SIG);
  ok &= emit_verify_vec(vf, 1, e5_pk, e5_sig, E5_MSG, sizeof E5_MSG, "E5");

  /* 3 deterministic 2-of-3 signatures over message lengths 0, 1 and WF_MSG_MAX. */
  {
    Fe sk;
    Fe c1;
    FrostShare shares[3];
    G1 vss[2];
    G1 gpk;
    G1 mpks[3];
    unsigned char gpk_b[FROST_POINT_BYTES];
    fe_from_u64(&sk, 0x0123456789abcdefull);
    fe_from_u64(&c1, 0xfedcba9876543210ull);
    ok &= frost_keygen_with_coeffs(&sk, &c1, 2, 3, shares, vss, &gpk, mpks);
    ok &= secp_compress(gpk_b, &gpk);
    for (size_t m = 0; m < 3; m++) {
      FrostNonces non[2];
      FrostCommit com[2];
      FrostSigShare ss[2];
      G1 spk[2];
      FrostSig sig;
      unsigned char sig_b[FROST_SIG_BYTES];
      unsigned char r_h[32];
      unsigned char r_b[32];
      size_t mlen = EXTRA_LENS[m];
      for (size_t i = 0; i < mlen; i++) buf[i] = (unsigned char)(11u * i + 5u + m);
      for (size_t k = 0; k < 2; k++) {
        size_t idx = k == 0 ? 0u : 2u;
        memset(r_h, (int)(0x31u + 4u * m + 2u * k), sizeof r_h);
        memset(r_b, (int)(0x51u + 4u * m + 2u * k), sizeof r_b);
        ok &= frost_commit(&non[k], &com[k], &shares[idx], r_h, r_b);
        spk[k] = mpks[idx];
      }
      for (size_t k = 0; k < 2; k++) {
        size_t idx = k == 0 ? 0u : 2u;
        ok &= frost_sign(&ss[k], &shares[idx], &gpk, &non[k], mlen > 0 ? buf : NULL, mlen, com, 2);
      }
      ok &= frost_aggregate(&sig, com, ss, 2, &gpk, spk, mlen > 0 ? buf : NULL, mlen, NULL);
      ok &= frost_sig_encode(sig_b, &sig);
      ok &= emit_verify_vec(vf, 1, gpk_b, sig_b, buf, mlen, "extra");
    }
  }

  /* 11 tamper refusals (D7). */
  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  bad_sig[64] ^= 1u;
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "flip z");

  memcpy(bad_msg, E5_MSG, sizeof bad_msg);
  bad_msg[0] ^= 1u;
  ok &= emit_verify_vec(vf, 0, e5_pk, e5_sig, bad_msg, sizeof bad_msg, "flip msg");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  bad_sig[32] ^= 1u;
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "flip R.x");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  bad_sig[0] = (unsigned char)(bad_sig[0] == 0x02u ? 0x03u : 0x02u);
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "swap R prefix");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  bad_sig[0] = 0x04u;
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "R prefix 4");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  ok &= hex_bytes(bad_sig + 33, 32, N_BE);
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "z = n");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  memset(bad_sig + 33, 0xFF, 32);
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "z = 2^256 - 1");

  ok &= hex_bytes(bad_pk, 33, "030000000000000000000000000000000000000000000000000000000000000005");
  ok &= emit_verify_vec(vf, 0, bad_pk, e5_sig, E5_MSG, sizeof E5_MSG, "PK off curve");

  bad_pk[0] = 0x02u;
  ok &= hex_bytes(bad_pk + 1, 32, P_BE);
  ok &= emit_verify_vec(vf, 0, bad_pk, e5_sig, E5_MSG, sizeof E5_MSG, "PK x >= p");

  ok &= emit_verify_vec(vf, 0, e5_pk, e5_sig, E5_MSG, sizeof E5_MSG - 1u, "short msg");

  memcpy(bad_sig, e5_sig, sizeof bad_sig);
  memcpy(bad_sig, e5_pk, FROST_POINT_BYTES);
  ok &= emit_verify_vec(vf, 0, e5_pk, bad_sig, E5_MSG, sizeof E5_MSG, "R = PK");

  if (fclose(vf) != 0) ok = 0;
  return ok;
}


/* S6 U1/U2 (D2, D3, D5, D6): assert BN254/bLSAG memory layout and emit bn254.wasm + vectors. */
static int check_wb_layout(void) {
  static const struct {
    unsigned off;
    unsigned len;
    const char *name;
  } RANGES[] = {
    {WB_OFF_MOD_FP, WF_MOD_BYTES, "MOD_FP"},
    {WB_OFF_MOD_FR, WF_MOD_BYTES, "MOD_FR"},
    {WB_OFF_CURVE_B, 32u, "CURVE_B"},
    {WB_OFF_G, 96u, "G"},
    {WB_OFF_EXP_SQRT, 32u, "EXP_SQRT"},
    {WB_OFF_EXP_INV, 32u, "EXP_INV"},
    {WB_OFF_KEC_RC, 192u, "KEC_RC"},
    {WB_OFF_BLSAG_TAG, 32u, "BLSAG_TAG"},
    {WB_OFF_KEC_ST, 200u, "KEC_ST"},
    {WB_OFF_KEC_IN, 64u, "KEC_IN"},
    {WB_OFF_RED, 32u, "RED"},
    {WB_OFF_OC, 128u, "OC"},
    {WB_OFF_AFF, 96u, "AFF"},
    {WB_OFF_ADD, 288u, "ADD"},
    {WB_OFF_MUL, 192u, "MUL"},
    {WB_OFF_HP, 256u, "HP"},
    {WB_OFF_BK, 32u, "BK"},
    {WB_OFF_CH, 32u, "CH"},
    {WB_OFF_NC, 64u, "NC"},
    {WB_OFF_LK, 288u, "LK"},
    {WB_OFF_SG, 512u, "SG"},
    {WB_OFF_HB, 1792u, "HB"},
    {WB_OFF_CB, 896u, "CB"},
    {WB_OFF_IO_A, 64u, "IO_A"},
    {WB_OFF_IO_B, 64u, "IO_B"},
    {WB_OFF_IO_K, 32u, "IO_K"},
    {WB_OFF_IO_OUT, 64u, "IO_OUT"},
    {WB_OFF_IO_W, 32u, "IO_W"},
    {WB_OFF_IO_M, 32u, "IO_M"},
    {WB_OFF_IO_RING, 1792u, "IO_RING"},
    {WB_OFF_IO_SIG, 992u, "IO_SIG"},
  };
  unsigned prev_end = 0;
  for (size_t i = 0; i < sizeof RANGES / sizeof RANGES[0]; i++) {
    if ((RANGES[i].off & 7u) != 0 || RANGES[i].off != prev_end ||
        RANGES[i].off + RANGES[i].len > WB_MEM_BYTES) {
      fprintf(stderr, "FAIL wb layout %s\n", RANGES[i].name);
      return 0;
    }
    prev_end = RANGES[i].off + RANGES[i].len;
  }
  if (WB_DATA_BYTES != 0x2B0u || WB_MEM_BYTES != 0x21B8u || WB_FUNC_COUNT != 17u ||
      prev_end != WB_MEM_BYTES || WB_TEST_BASE != WF_MEM_BYTES ||
      WB_TEST_BASE + WB_MEM_BYTES > 65536u) {
    fprintf(stderr, "FAIL wb layout sizes\n");
    return 0;
  }
  if (WB_FN_EC0_DOUBLE != 16u || WB_FN_EC0_ADD != 17u ||
      WB_FN_EC0_MUL != 18u || WB_FN_EC0_EQ != 19u) {
    fprintf(stderr, "FAIL wb ec0 aliases\n");
    return 0;
  }
  if (WB_TEST_BASE + WB_OFF_IO_A != 0x3138u || WB_TEST_BASE + WB_OFF_IO_B != 0x3178u ||
      WB_TEST_BASE + WB_OFF_IO_K != 0x31B8u || WB_TEST_BASE + WB_OFF_IO_OUT != 0x31D8u ||
      WB_TEST_BASE + WB_OFF_IO_W != 0x3218u || WB_TEST_BASE + WB_OFF_IO_M != 0x3238u ||
      WB_TEST_BASE + WB_OFF_IO_RING != 0x3258u || WB_TEST_BASE + WB_OFF_IO_SIG != 0x3958u) {
    fprintf(stderr, "FAIL wb IO offsets\n");
    return 0;
  }
  return 1;
}

static void u256_from_mod(U256 *out, const Modulus *m) {
  for (unsigned i = 0; i < 4u; i++)
    out->limb[i] = (uint64_t)m->w[2u * i] | ((uint64_t)m->w[2u * i + 1u] << 32);
}

static void word_be_bytes(unsigned char out[32], const U256 *x) {
  for (unsigned i = 0; i < 32u; i++)
    out[i] = (unsigned char)(x->limb[3u - i / 8u] >> (56u - 8u * (i % 8u)));
}

static void fprint_word_be(FILE *f, const U256 *x) {
  unsigned char buf[32];
  word_be_bytes(buf, x);
  fprint_hex(f, buf, 32u);
}

static void bn254_hash2_c(U256 *out, const U256 *a, const U256 *b) {
  unsigned char data[64];
  unsigned char digest[32];
  word_be_bytes(data, a);
  word_be_bytes(data + 32u, b);
  keccak256(data, sizeof data, digest);
  for (unsigned k = 0; k < 4u; k++) {
    out->limb[3u - k] = 0;
    for (unsigned j = 0; j < 8u; j++)
      out->limb[3u - k] = (out->limb[3u - k] << 8) | digest[8u * k + j];
  }
}

static int emit_keccak_vec(FILE *vf, const U256 *a, const U256 *b) {
  U256 d;
  bn254_hash2_c(&d, a, b);
  fputs("keccak ", vf);
  fprint_word_be(vf, a);
  fputc(' ', vf);
  fprint_word_be(vf, b);
  fputc(' ', vf);
  fprint_word_be(vf, &d);
  fputc('\n', vf);
  return 1;
}

static int emit_reduce_vec(FILE *vf, const U256 *x) {
  U256 o;
  blsag_reduce(&o, x);
  fputs("reduce ", vf);
  fprint_word_be(vf, x);
  fputc(' ', vf);
  fprint_word_be(vf, &o);
  fputc('\n', vf);
  return 1;
}

static int emit_oncurve_vec(FILE *vf, const U256 *x, const U256 *y, int expect, const char *label) {
  G1 pt;
  int got = g1_from_words(&pt, x, y);
  if (got != expect) {
    fprintf(stderr, "FAIL C positive control oncurve %s: want %d got %d\n", label, expect, got);
    return 0;
  }
  fputs("oncurve ", vf);
  fprint_word_be(vf, x);
  fputc(' ', vf);
  fprint_word_be(vf, y);
  fprintf(vf, " %d\n", expect);
  return 1;
}

static int emit_add_vec(FILE *vf, const G1 *a, const G1 *b) {
  G1 r;
  U256 ax, ay, bx, by, rx, ry;
  g1_add(&r, a, b);
  g1_to_words(&ax, &ay, a);
  g1_to_words(&bx, &by, b);
  g1_to_words(&rx, &ry, &r);
  fputs("add ", vf);
  fprint_word_be(vf, &ax); fputc(' ', vf);
  fprint_word_be(vf, &ay); fputc(' ', vf);
  fprint_word_be(vf, &bx); fputc(' ', vf);
  fprint_word_be(vf, &by); fputc(' ', vf);
  fprint_word_be(vf, &rx); fputc(' ', vf);
  fprint_word_be(vf, &ry); fputc('\n', vf);
  return 1;
}

static int emit_mul_vec(FILE *vf, const G1 *p, const U256 *k) {
  G1 r;
  U256 px, py, rx, ry;
  g1_mul(&r, p, k);
  g1_to_words(&px, &py, p);
  g1_to_words(&rx, &ry, &r);
  fputs("mul ", vf);
  fprint_word_be(vf, &px); fputc(' ', vf);
  fprint_word_be(vf, &py); fputc(' ', vf);
  fprint_word_be(vf, k);   fputc(' ', vf);
  fprint_word_be(vf, &rx); fputc(' ', vf);
  fprint_word_be(vf, &ry); fputc('\n', vf);
  return 1;
}

static int emit_hp_vec(FILE *vf, const G1 *p, const U256 *w) {
  G1 r;
  uint32_t ctr = 0;
  U256 px, py, rx, ry;
  int found = blsag_hash_point_at(&r, &ctr, p, w);
  g1_to_words(&px, &py, p);
  if (found) {
    g1_to_words(&rx, &ry, &r);
  } else {
    u256_from_u64(&rx, 0u);
    u256_from_u64(&ry, 0u);
  }
  fputs("hp ", vf);
  fprint_word_be(vf, &px); fputc(' ', vf);
  fprint_word_be(vf, &py); fputc(' ', vf);
  fprint_word_be(vf, w);   fputc(' ', vf);
  fprint_word_be(vf, &rx); fputc(' ', vf);
  fprint_word_be(vf, &ry);
  fprintf(vf, " %d\n", found ? 1 : 0);
  return 1;
}

static int word_eq_dec(const U256 *w, const char *want, const char *label) {
  char buf[96];
  word_text(WORD_U256, w, buf, sizeof buf);
  if (strcmp(buf, want) != 0) {
    fprintf(stderr, "FAIL C zk.lang self-check %s: want %s got %s\n", label, want, buf);
    return 0;
  }
  return 1;
}

static void fprint_g1_be(FILE *vf, const G1 *p) {
  U256 px, py;
  g1_to_words(&px, &py, p);
  fprint_word_be(vf, &px);
  fputc(' ', vf);
  fprint_word_be(vf, &py);
}

static void blsag_challenge_c(U256 *out, const U256 *d, const U256 *w, const U256 *m,
                              const G1 *img, const G1 *l, const G1 *r) {
  U256 pt[6];
  g1_to_words(&pt[0], &pt[1], img);
  g1_to_words(&pt[2], &pt[3], l);
  g1_to_words(&pt[4], &pt[5], r);
  bn254_hash2_c(out, &BLSAG_TAG, d);
  bn254_hash2_c(out, out, w);
  bn254_hash2_c(out, out, m);
  for (unsigned i = 0; i < 6u; i++) bn254_hash2_c(out, out, &pt[i]);
}

static void blsag_nonce_c(U256 *out, const U256 *x, const U256 *d, const U256 *w,
                          const U256 *m, uint32_t idx, uint32_t role) {
  U256 t, k;
  bn254_hash2_c(&t, &BLSAG_TAG, x);
  bn254_hash2_c(&t, &t, d);
  bn254_hash2_c(&t, &t, w);
  bn254_hash2_c(&t, &t, m);
  u256_from_u64(&k, idx);
  bn254_hash2_c(&t, &t, &k);
  u256_from_u64(&k, role);
  bn254_hash2_c(&t, &t, &k);
  blsag_reduce(out, &t);
}

static void blsag_link_c(U256 *next, const U256 *d, const U256 *w, const U256 *m,
                         const G1 *img, const G1 *p, const G1 *h, const U256 *s, const U256 *c) {
  static const G1 GEN = {{{1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}}, {{2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}}};
  G1 l, r, t;
  g1_mul(&l, &GEN, s);
  g1_mul(&t, p, c);
  g1_add(&l, &l, &t);
  g1_mul(&r, h, s);
  g1_mul(&t, img, c);
  g1_add(&r, &r, &t);
  blsag_challenge_c(next, d, w, m, img, &l, &r);
}

static int emit_key_vec(FILE *vf, uint64_t idx) {
  U256 iw, out;
  u256_from_u64(&iw, idx);
  blsag_key(&out, idx);
  fputs("key ", vf);
  fprint_word_be(vf, &iw); fputc(' ', vf);
  fprint_word_be(vf, &out); fputc('\n', vf);
  return 1;
}

static int emit_digest_vec(FILE *vf, const G1 *ring, uint32_t n) {
  U256 out;
  blsag_digest(&out, ring, n);
  fprintf(vf, "digest %u", (unsigned)n);
  for (uint32_t i = 0; i < n; i++) {
    fputc(' ', vf);
    fprint_g1_be(vf, &ring[i]);
  }
  fputc(' ', vf);
  fprint_word_be(vf, &out);
  fputc('\n', vf);
  return 1;
}

static int emit_challenge_vec(FILE *vf, const U256 *d, const U256 *w, const U256 *m,
                              const G1 *img, const G1 *l, const G1 *r) {
  U256 out;
  blsag_challenge_c(&out, d, w, m, img, l, r);
  fputs("challenge ", vf);
  fprint_word_be(vf, d); fputc(' ', vf);
  fprint_word_be(vf, w); fputc(' ', vf);
  fprint_word_be(vf, m); fputc(' ', vf);
  fprint_g1_be(vf, img); fputc(' ', vf);
  fprint_g1_be(vf, l); fputc(' ', vf);
  fprint_g1_be(vf, r); fputc(' ', vf);
  fprint_word_be(vf, &out); fputc('\n', vf);
  return 1;
}

static int emit_nonce_vec(FILE *vf, const U256 *x, const U256 *d, const U256 *w,
                          const U256 *m, uint32_t idx, uint32_t role) {
  U256 out;
  blsag_nonce_c(&out, x, d, w, m, idx, role);
  fputs("nonce ", vf);
  fprint_word_be(vf, x); fputc(' ', vf);
  fprint_word_be(vf, d); fputc(' ', vf);
  fprint_word_be(vf, w); fputc(' ', vf);
  fprint_word_be(vf, m);
  fprintf(vf, " %u %u ", (unsigned)idx, (unsigned)role);
  fprint_word_be(vf, &out); fputc('\n', vf);
  return 1;
}

static int emit_link_vec(FILE *vf, const U256 *d, const U256 *w, const U256 *m,
                         const G1 *img, const G1 *p, const G1 *h, const U256 *s, const U256 *c,
                         U256 *out_save) {
  U256 out;
  blsag_link_c(&out, d, w, m, img, p, h, s, c);
  if (out_save != NULL) *out_save = out;
  fputs("link ", vf);
  fprint_word_be(vf, d); fputc(' ', vf);
  fprint_word_be(vf, w); fputc(' ', vf);
  fprint_word_be(vf, m); fputc(' ', vf);
  fprint_g1_be(vf, img); fputc(' ', vf);
  fprint_g1_be(vf, p); fputc(' ', vf);
  fprint_g1_be(vf, h); fputc(' ', vf);
  fprint_word_be(vf, s); fputc(' ', vf);
  fprint_word_be(vf, c); fputc(' ', vf);
  fprint_word_be(vf, &out); fputc('\n', vf);
  return 1;
}

static int emit_sign_vec(FILE *vf, const G1 *ring, uint32_t n, uint32_t k_pts,
                         const U256 *x, const U256 *w, const U256 *m,
                         int expect_flag, U256 *sig_save, const char *label) {
  U256 sig_buf[BLSAG_RING_MAX + 3u];
  memset(sig_buf, 0, sizeof sig_buf);
  int got = blsag_sign_at(sig_buf, ring, n, x, w, m);
  if (got != expect_flag) {
    fprintf(stderr, "FAIL C positive control sign %s: want %d got %d\n", label, expect_flag, got);
    return 0;
  }
  if (expect_flag && sig_save != NULL) {
    memcpy(sig_save, sig_buf, (size_t)(n + 3u) * sizeof(U256));
  }
  fprintf(vf, "sign %u %u ", (unsigned)n, (unsigned)k_pts);
  fprint_word_be(vf, x); fputc(' ', vf);
  fprint_word_be(vf, w); fputc(' ', vf);
  fprint_word_be(vf, m);
  for (uint32_t i = 0; i < k_pts; i++) {
    fputc(' ', vf);
    fprint_g1_be(vf, &ring[i]);
  }
  fprintf(vf, " %d", expect_flag);
  if (expect_flag) {
    for (uint32_t i = 0; i < n + 3u; i++) {
      fputc(' ', vf);
      fprint_word_be(vf, &sig_buf[i]);
    }
  }
  fputc('\n', vf);
  return 1;
}

static int emit_blsag_verify_vec(FILE *vf, const G1 *ring, uint32_t n, uint32_t k_pts,
                           const U256 *w, const U256 *m, const U256 *sig,
                           BlsagVerdict expect, const char *label) {
  BlsagVerdict got = blsag_verify_at(ring, n, w, m, sig);
  if (got != expect) {
    fprintf(stderr, "FAIL C positive control verify %s: want %d got %d\n",
            label, (int)expect, (int)got);
    return 0;
  }
  uint32_t sig_words = (n == 0u || n > BLSAG_RING_MAX) ? 3u : (n + 3u);
  fprintf(vf, "verify %u %u ", (unsigned)n, (unsigned)k_pts);
  fprint_word_be(vf, w); fputc(' ', vf);
  fprint_word_be(vf, m);
  for (uint32_t i = 0; i < k_pts; i++) {
    fputc(' ', vf);
    fprint_g1_be(vf, &ring[i]);
  }
  for (uint32_t i = 0; i < sig_words; i++) {
    fputc(' ', vf);
    fprint_word_be(vf, &sig[i]);
  }
  fprintf(vf, " %d\n", (int)expect);
  return 1;
}

static int bn254_wasm_emit(const char *dir) {
  char path[1024];
  FILE *wf = NULL;
  FILE *vf = NULL;
  U256 w0, w1, w2, w3, w5, w7, wmax, wp, wr, wrm1, wrp1, w5rp3, wpm2, wpp2, wa, wb;
  G1 pt_inf, pt_g, pt_neg_g, pt_2g;
  int ok = 1;

  if (!check_wb_layout()) return 0;

  if ((size_t)snprintf(path, sizeof path, "%s/bn254.wasm", dir) >= sizeof path) {
    fprintf(stderr, "FAIL path too long\n");
    return 0;
  }
  wf = fopen(path, "wb");
  if (wf == NULL) {
    fprintf(stderr, "FAIL open %s\n", path);
    return 0;
  }
  ok = wb_test_module(wf, stderr);
  if (fclose(wf) != 0) ok = 0;
  if (!ok) return 0;

  if ((size_t)snprintf(path, sizeof path, "%s/bn254-vectors.txt", dir) >= sizeof path) {
    fprintf(stderr, "FAIL path too long\n");
    return 0;
  }
  vf = fopen(path, "w");
  if (vf == NULL) {
    fprintf(stderr, "FAIL open %s\n", path);
    return 0;
  }
  fprintf(vf, "# io %u %u %u %u %u %u %u %u\n",
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_A),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_B),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_K),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_OUT),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_W),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_M),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_RING),
          (unsigned)(WB_TEST_BASE + WB_OFF_IO_SIG));

  u256_from_u64(&w0, 0u);
  u256_from_u64(&w1, 1u);
  u256_from_u64(&w2, 2u);
  u256_from_u64(&w3, 3u);
  u256_from_u64(&w5, 5u);
  u256_from_u64(&w7, 7u);
  wmax.limb[0] = ~0ull; wmax.limb[1] = ~0ull; wmax.limb[2] = ~0ull; wmax.limb[3] = ~0ull;
  u256_from_mod(&wp, &BN254_FP);
  u256_from_mod(&wr, &BN254_FR);
  u256_sub(&wrm1, &wr, &w1);
  ok &= u256_add(&wrp1, &wr, &w1);
  w5rp3 = wr;
  ok &= u256_scale_add(&w5rp3, 5u, 3u);
  u256_sub(&wpm2, &wp, &w2);
  ok &= u256_add(&wpp2, &wp, &w2);
  u256_from_u64(&wa, 0x0123456789abcdefull);
  u256_from_u64(&wb, 0xfedcba9876543210ull);

  ok &= g1_from_words(&pt_inf, &w0, &w0);
  ok &= g1_from_words(&pt_g, &w1, &w2);
  ok &= g1_from_words(&pt_neg_g, &w1, &wpm2);
  g1_add(&pt_2g, &pt_g, &pt_g);

  /* 6 Keccak-256 hash2 vectors. */
  ok &= emit_keccak_vec(vf, &w0, &w0);
  ok &= emit_keccak_vec(vf, &w1, &w2);
  ok &= emit_keccak_vec(vf, &wmax, &wmax);
  ok &= emit_keccak_vec(vf, &BLSAG_TAG, &w7);
  ok &= emit_keccak_vec(vf, &wa, &wb);
  ok &= emit_keccak_vec(vf, &wp, &wr);

  /* 6 blsag_reduce vectors. */
  ok &= emit_reduce_vec(vf, &w0);
  ok &= emit_reduce_vec(vf, &wrm1);
  ok &= emit_reduce_vec(vf, &wr);
  ok &= emit_reduce_vec(vf, &wrp1);
  ok &= emit_reduce_vec(vf, &w5rp3);
  ok &= emit_reduce_vec(vf, &wmax);

  /* 8 on_curve vectors (3 valid, 5 refusals). */
  ok &= emit_oncurve_vec(vf, &w0, &w0, 1, "inf");
  ok &= emit_oncurve_vec(vf, &w1, &w2, 1, "G");
  ok &= emit_oncurve_vec(vf, &w1, &wpm2, 1, "-G");
  ok &= emit_oncurve_vec(vf, &w1, &w3, 0, "off (1,3)");
  ok &= emit_oncurve_vec(vf, &w0, &w1, 0, "off (0,1)");
  ok &= emit_oncurve_vec(vf, &wp, &w2, 0, "x == p");
  ok &= emit_oncurve_vec(vf, &w1, &wpp2, 0, "y == p+2");
  ok &= emit_oncurve_vec(vf, &wmax, &wmax, 0, "max");

  /* 6 G1 add vectors. */
  ok &= emit_add_vec(vf, &pt_g, &pt_g);
  ok &= emit_add_vec(vf, &pt_g, &pt_neg_g);
  ok &= emit_add_vec(vf, &pt_inf, &pt_g);
  ok &= emit_add_vec(vf, &pt_g, &pt_inf);
  ok &= emit_add_vec(vf, &pt_inf, &pt_inf);
  ok &= emit_add_vec(vf, &pt_2g, &pt_g);

  /* 9 G1 mul vectors. */
  ok &= emit_mul_vec(vf, &pt_g, &w0);
  ok &= emit_mul_vec(vf, &pt_g, &w1);
  ok &= emit_mul_vec(vf, &pt_g, &w2);
  ok &= emit_mul_vec(vf, &pt_g, &w3);
  ok &= emit_mul_vec(vf, &pt_g, &wrm1);
  ok &= emit_mul_vec(vf, &pt_g, &wr);
  ok &= emit_mul_vec(vf, &pt_g, &wrp1);
  ok &= emit_mul_vec(vf, &pt_g, &wmax);
  ok &= emit_mul_vec(vf, &pt_inf, &w5);

  /* 5 hp_at vectors. */
  ok &= emit_hp_vec(vf, &pt_g, &w0);
  ok &= emit_hp_vec(vf, &pt_g, &w1);
  ok &= emit_hp_vec(vf, &pt_inf, &w0);
  ok &= emit_hp_vec(vf, &pt_2g, &w7);
  ok &= emit_hp_vec(vf, &pt_g, &wmax);

  /* S6 U2: 41 C-controlled bLSAG vectors (18 refusals). */
  {
    U256 keys[BLSAG_RING_MAX];
    G1 ring28[BLSAG_RING_MAX];
    G1 ring2_swap[2];
    G1 h0, h1, img_a;
    U256 w6, w9, w10, w11, w13, w100, w200;
    U256 d2, c2_a, c3_a;
    U256 sig1[4], sig2[5], sig4[7], sig28[31], bad_sig[5], short_sig[4], pad_sig[3];
    uint32_t ctr = 0;

    u256_from_u64(&w6, 6u);
    u256_from_u64(&w9, 9u);
    u256_from_u64(&w10, 10u);
    u256_from_u64(&w11, 11u);
    u256_from_u64(&w13, 13u);
    u256_from_u64(&w100, 100u);
    u256_from_u64(&w200, 200u);

    for (uint32_t i = 0; i < BLSAG_RING_MAX; i++) {
      blsag_key(&keys[i], i);
      g1_mul(&ring28[i], &pt_g, &keys[i]);
    }
    /* C self-check against test/restrict/zk.lang lines 14-16 (k0Row..k2Row). */
    ok &= word_eq_dec(&keys[0],
        "15083935376438658469273337099243728651644835498562697954037268925123139172862u", "k0Row");
    ok &= word_eq_dec(&keys[1],
        "1689986740603048180767712434556777272610696992813169008045352595718737410640u", "k1Row");
    ok &= word_eq_dec(&keys[2],
        "9164318949849171497250571870979521311949336642794713248783618994817639871809u", "k2Row");

    /* 5 key vectors. */
    ok &= emit_key_vec(vf, 0u);
    ok &= emit_key_vec(vf, 1u);
    ok &= emit_key_vec(vf, 2u);
    ok &= emit_key_vec(vf, 27u);
    ok &= emit_key_vec(vf, (1ull << 32) + 5ull);

    /* 4 digest vectors. */
    ok &= emit_digest_vec(vf, ring28, 1u);
    ok &= emit_digest_vec(vf, ring28, 2u);
    ok &= emit_digest_vec(vf, ring28, 4u);
    ok &= emit_digest_vec(vf, ring28, 28u);

    blsag_digest(&d2, ring28, 2u);
    ok &= blsag_hash_point_at(&h0, &ctr, &ring28[0], &w7);
    ok &= blsag_hash_point_at(&h1, &ctr, &ring28[1], &w7);
    g1_mul(&img_a, &h0, &keys[0]);

    /* 2 challenge vectors. */
    ok &= emit_challenge_vec(vf, &d2, &w7, &w9, &img_a, &ring28[0], &ring28[1]);
    ok &= emit_challenge_vec(vf, &wmax, &w0, &wr, &pt_g, &pt_inf, &pt_neg_g);

    /* 2 nonce vectors (role 2 and role 3). */
    ok &= emit_nonce_vec(vf, &keys[0], &d2, &w7, &w9, 0u, 2u);
    ok &= emit_nonce_vec(vf, &keys[0], &d2, &w7, &w9, 1u, 3u);

    /* 4 sign-ok vectors (n = 1, 2 sigA, 4, 28). */
    ok &= emit_sign_vec(vf, ring28, 1u, 1u, &keys[0], &w7, &w9, 1, sig1, "sign n=1");
    ok &= emit_sign_vec(vf, ring28, 2u, 2u, &keys[0], &w7, &w9, 1, sig2, "sign n=2 sigA");
    /* C self-check against test/restrict/zk.lang lines 35-37 (c1A, s0A, s1A). */
    ok &= word_eq_dec(&sig2[0],
        "111250360150367192514524703725406964096579597928314894319065368664538860152213u", "c1A");
    ok &= word_eq_dec(&sig2[1],
        "487876388501998621893398799031344768515190377771037860356983027123819003245u", "s0A");
    ok &= word_eq_dec(&sig2[2],
        "12622430258850586965072860185789896548722074639506091357067284564128291044078u", "s1A");
    ok &= emit_sign_vec(vf, ring28, 4u, 4u, &keys[3], &w11, &w13, 1, sig4, "sign n=4");
    ok &= emit_sign_vec(vf, ring28, 28u, 28u, &keys[13], &w100, &w200, 1, sig28, "sign n=28");

    /* 2 link vectors (sigA chain; verify c1A >= r and chain closes in C). */
    if (u256_cmp(&sig2[0], &wr) < 0) {
      fprintf(stderr, "FAIL C self-check c1A < r\n");
      ok = 0;
    }
    ok &= emit_link_vec(vf, &d2, &w7, &w9, &img_a, &ring28[0], &h0, &sig2[1], &sig2[0], &c2_a);
    ok &= emit_link_vec(vf, &d2, &w7, &w9, &img_a, &ring28[1], &h1, &sig2[2], &c2_a, &c3_a);
    if (u256_cmp(&c3_a, &sig2[0]) != 0) {
      fprintf(stderr, "FAIL C link_c chain mismatch\n");
      ok = 0;
    }

    /* 6 sign-fail vectors (6 refusals). */
    ok &= emit_sign_vec(vf, ring28, 2u, 2u, &keys[2], &w7, &w9, 0, NULL, "signer not in ring");
    ok &= emit_sign_vec(vf, ring28, 2u, 2u, &w0, &w7, &w9, 0, NULL, "x == 0");
    ok &= emit_sign_vec(vf, ring28, 2u, 2u, &wr, &w7, &w9, 0, NULL, "x == r");
    ok &= emit_sign_vec(vf, ring28, 2u, 2u, &wmax, &w7, &w9, 0, NULL, "x == 2^256-1");
    ok &= emit_sign_vec(vf, ring28, 0u, 0u, &keys[0], &w7, &w9, 0, NULL, "n == 0");
    ok &= emit_sign_vec(vf, ring28, 29u, 28u, &keys[0], &w7, &w9, 0, NULL, "n == 29");

    /* 4 verify-accept vectors. */
    ok &= emit_blsag_verify_vec(vf, ring28, 1u, 1u, &w7, &w9, sig1, BLSAG_ACCEPT, "verify n=1");
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, sig2, BLSAG_ACCEPT, "verify n=2");
    ok &= emit_blsag_verify_vec(vf, ring28, 4u, 4u, &w11, &w13, sig4, BLSAG_ACCEPT, "verify n=4");
    ok &= emit_blsag_verify_vec(vf, ring28, 28u, 28u, &w100, &w200, sig28, BLSAG_ACCEPT, "verify n=28");

    /* 8 verify-reject vectors (verdict 0, 8 refusals). */
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w10, sig2, BLSAG_REJECT, "m + 1");
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w6, &w9, sig2, BLSAG_REJECT, "w - 1");
    ring2_swap[0] = ring28[1];
    ring2_swap[1] = ring28[0];
    ok &= emit_blsag_verify_vec(vf, ring2_swap, 2u, 2u, &w7, &w9, sig2, BLSAG_REJECT, "ring swap");
    short_sig[0] = sig2[0];
    short_sig[1] = sig2[1];
    short_sig[2] = sig2[3];
    short_sig[3] = sig2[4];
    ok &= emit_blsag_verify_vec(vf, ring28, 1u, 1u, &w7, &w9, short_sig, BLSAG_REJECT, "ring len");
    memcpy(bad_sig, sig2, sizeof bad_sig);
    ok &= u256_add(&bad_sig[0], &sig2[0], &w1);
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_REJECT, "c1 + 1");
    memcpy(bad_sig, sig2, sizeof bad_sig);
    bad_sig[1] = wr;
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_REJECT, "s0 == r");
    memcpy(bad_sig, sig2, sizeof bad_sig);
    bad_sig[2] = wmax;
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_REJECT, "s1 == max");
    memcpy(bad_sig, sig2, sizeof bad_sig);
    bad_sig[3] = w0;
    bad_sig[4] = w0;
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_REJECT, "img inf");

    /* 4 verify-trap vectors (verdict 2, 4 refusals). */
    memcpy(bad_sig, sig2, sizeof bad_sig);
    bad_sig[3] = w1;
    bad_sig[4] = w1;
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_TRAP, "img (1,1)");
    memcpy(bad_sig, sig2, sizeof bad_sig);
    bad_sig[3] = wp;
    ok &= emit_blsag_verify_vec(vf, ring28, 2u, 2u, &w7, &w9, bad_sig, BLSAG_TRAP, "img x == p");
    pad_sig[0] = w0;
    pad_sig[1] = w0;
    pad_sig[2] = w0;
    ok &= emit_blsag_verify_vec(vf, ring28, 0u, 0u, &w7, &w9, pad_sig, BLSAG_TRAP, "verify n=0");
    ok &= emit_blsag_verify_vec(vf, ring28, 29u, 28u, &w7, &w9, pad_sig, BLSAG_TRAP, "verify n=29");
  }

  if (fclose(vf) != 0) ok = 0;
  return ok;
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--frost-wasm") == 0)
    return frost_wasm_emit(argv[2]) ? 0 : 1;
  if (argc == 3 && strcmp(argv[1], "--bn254-wasm") == 0)
    return bn254_wasm_emit(argv[2]) ? 0 : 1;
  if (argc != 1) {
    fprintf(stderr, "usage: fronttool [--frost-wasm DIR | --bn254-wasm DIR]\n");
    return 2;
  }
  int ok = 1;
  ok &= domain("family F := makeF (field : Nat) (field : Flag)", "REFUSE_NAME");
  ok &= domain("family F := makeF (makeF : Nat)", "REFUSE_NAME");
  ok &= domain("family F := makeF (firstField : Nat) (secondField : Flag)", NULL);
  ok &= domain("family F := a (field : Nat) | b (field : Nat)", "REFUSE_NAME");
  ok &= domain("def s : Sum Nat Nat := inl 7\ndef bad : Sum Flag Nat := bind s (fun x => inr x)", "TYPE_MISMATCH");
  ok &= domain("family Lot (n : Nat) := makeLot (amount : Nat)\n"
               "def s : Sum Nat Nat := inl 0\n"
               "def f : (n : Nat) -> Nat -> Lot n := fun n x => makeLot n x\n"
               "def bad : (n : Nat) -> Lot n := first (pair (either f f s) 0)", "TYPE_MISMATCH");
  ok &= domain("def bad : Type 1 := Nat", "TYPE_MISMATCH");
  ok &= domain("def bad : Type 2 := Type 1", "TYPE_UNIVERSE");
  ok &= domain("family U := makeU (decode : Type 0)\ndef bad : Type 0 := U", "TYPE_MISMATCH");
  ok &= domain("family U := makeU (decode : Type 0)\nfamily W := makeW (wrapped : U)\ndef bad : Type 0 := W", "TYPE_MISMATCH");
  ok &= domain("family Box (A : Type 1) := box (unbox : A)\ndef bad : Type 0 := Box (Type 0)", "TYPE_MISMATCH");
  ok &= domain("family U := makeU (decode : Type 0)\ndef good : Type 1 := U", NULL);
  ok &= domain("def eta : (p : Prod Nat Nat) -> Eq (Prod Nat Nat) (pair (first p) (second p)) p := fun p => refl", NULL);
  ok &= domain("def eta : (p : Sigma (n : Nat) (Eq Nat n n)) -> Eq (Sigma (n : Nat) (Eq Nat n n)) (pack (witness p) (payload p)) p := fun p => refl", NULL);
  if (ok) puts("domain regressions: passed");
  ok &= sha256_tests();
  ok &= secp_tests();
  ok &= frost_tests();
  ok &= check_wf_layout();
  ok &= check_amend_layout();
  ok &= check_wb_layout();
  return ok ? 0 : 1;
}
