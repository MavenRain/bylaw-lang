/* RFC 9591 FROST(secp256k1, SHA-256) threshold signature protocol and
   canonical governance hashes (S5 U2). See front/frost.h. */
#include "front/frost.h"

#include <string.h>

static const unsigned char DST_H1[] = "FROST-secp256k1-SHA256-v1rho";
static const unsigned char DST_H2[] = "FROST-secp256k1-SHA256-v1chal";
static const unsigned char DST_H3[] = "FROST-secp256k1-SHA256-v1nonce";
static const unsigned char PFX_H4[] = "FROST-secp256k1-SHA256-v1msg";
static const unsigned char PFX_H5[] = "FROST-secp256k1-SHA256-v1com";

static const unsigned char TAG_MEMBERS[] = "bylaw-members-v1";
static const unsigned char TAG_CONST[] = "bylaw-const-v1";
static const unsigned char TAG_AMEND[] = "bylaw-amend-v1";

static int scalar_valid(const Fe *s) {
  Fe q;
  memcpy(q.w, SECP256K1_FR.w, sizeof q.w);
  return fe_lt(s, &q);
}

static int scalar_nonzero(const Fe *s) {
  Fe zero;
  fe_from_u64(&zero, 0);
  return scalar_valid(s) && !fe_eq(s, &zero);
}

static int point_eq(const G1 *a, const G1 *b) {
  return fe_eq(&a->x, &b->x) && fe_eq(&a->y, &b->y);
}

static void put_be32(unsigned char out[4], uint32_t v) {
  out[0] = (unsigned char)(v >> 24);
  out[1] = (unsigned char)(v >> 16);
  out[2] = (unsigned char)(v >> 8);
  out[3] = (unsigned char)v;
}

static void put_be64(unsigned char out[8], uint64_t v) {
  for (unsigned i = 0; i < 8u; i++)
    out[i] = (unsigned char)(v >> (56u - 8u * i));
}

/* Streaming 48-byte expand_message_xmd (RFC 9380 section 5.3.1, ell = 2) over
   the concatenation A || B, avoiding heap allocation for arbitrary messages. */
static void xmd_48_two(unsigned char out[SECP_WIDE_BYTES], const unsigned char *a, size_t a_len,
                       const unsigned char *b, size_t b_len, const unsigned char *dst,
                       size_t dst_len) {
  static const unsigned char z_pad[SHA256_BLOCK] = {0};
  static const unsigned char head[3] = {0x00u, 0x30u, 0x00u};
  unsigned char dlen = (unsigned char)dst_len;
  unsigned char b0[SHA256_DIGEST];
  unsigned char b1[SHA256_DIGEST];
  unsigned char b2[SHA256_DIGEST];
  unsigned char xored[SHA256_DIGEST];
  unsigned char idx;
  Sha256 c;

  sha256_init(&c);
  sha256_update(&c, z_pad, sizeof z_pad);
  sha256_update(&c, a, a_len);
  sha256_update(&c, b, b_len);
  sha256_update(&c, head, sizeof head);
  sha256_update(&c, dst, dst_len);
  sha256_update(&c, &dlen, 1);
  sha256_final(&c, b0);

  idx = 1u;
  sha256_init(&c);
  sha256_update(&c, b0, sizeof b0);
  sha256_update(&c, &idx, 1);
  sha256_update(&c, dst, dst_len);
  sha256_update(&c, &dlen, 1);
  sha256_final(&c, b1);

  for (size_t i = 0; i < SHA256_DIGEST; i++)
    xored[i] = (unsigned char)(b0[i] ^ b1[i]);
  idx = 2u;
  sha256_init(&c);
  sha256_update(&c, xored, sizeof xored);
  sha256_update(&c, &idx, 1);
  sha256_update(&c, dst, dst_len);
  sha256_update(&c, &dlen, 1);
  sha256_final(&c, b2);

  memcpy(out, b1, SHA256_DIGEST);
  memcpy(out + SHA256_DIGEST, b2, SECP_WIDE_BYTES - SHA256_DIGEST);
}

static int hash_to_scalar(Fe *out, const unsigned char *msg, size_t len, const unsigned char *dst,
                          size_t dst_len) {
  unsigned char wide[SECP_WIDE_BYTES];
  if (!expand_message_xmd(wide, sizeof wide, msg, len, dst, dst_len)) {
    fe_from_u64(out, 0);
    return 0;
  }
  secp_scalar_from_wide(out, wide);
  return 1;
}

int frost_h1(Fe *out, const unsigned char *msg, size_t len) {
  return hash_to_scalar(out, msg, len, DST_H1, sizeof DST_H1 - 1u);
}

int frost_h2(Fe *out, const unsigned char *msg, size_t len) {
  return hash_to_scalar(out, msg, len, DST_H2, sizeof DST_H2 - 1u);
}

int frost_h3(Fe *out, const unsigned char *msg, size_t len) {
  return hash_to_scalar(out, msg, len, DST_H3, sizeof DST_H3 - 1u);
}

void frost_h4(unsigned char out[FROST_HASH_BYTES], const unsigned char *msg, size_t len) {
  Sha256 c;
  sha256_init(&c);
  sha256_update(&c, PFX_H4, sizeof PFX_H4 - 1u);
  sha256_update(&c, msg, len);
  sha256_final(&c, out);
}

void frost_h5(unsigned char out[FROST_HASH_BYTES], const unsigned char *msg, size_t len) {
  Sha256 c;
  sha256_init(&c);
  sha256_update(&c, PFX_H5, sizeof PFX_H5 - 1u);
  sha256_update(&c, msg, len);
  sha256_final(&c, out);
}

int frost_sig_encode(unsigned char out[FROST_SIG_BYTES], const FrostSig *sig) {
  memset(out, 0, FROST_SIG_BYTES);
  if (!scalar_valid(&sig->z))
    return 0;
  if (!secp_compress(out, &sig->r))
    return 0;
  secp_scalar_to_bytes(out + FROST_POINT_BYTES, &sig->z);
  return 1;
}

int frost_sig_decode(FrostSig *out, const unsigned char in[FROST_SIG_BYTES]) {
  memset(out, 0, sizeof *out);
  if (!secp_decompress(&out->r, in))
    return 0;
  if (!secp_scalar_from_bytes(&out->z, in + FROST_POINT_BYTES)) {
    memset(out, 0, sizeof *out);
    return 0;
  }
  return 1;
}

int frost_challenge(Fe *out, const G1 *r, const G1 *pk, const unsigned char *msg, size_t msg_len) {
  unsigned char pfx[2u * FROST_POINT_BYTES];
  unsigned char wide[SECP_WIDE_BYTES];
  if (!secp_compress(pfx, r) || !secp_compress(pfx + FROST_POINT_BYTES, pk)) {
    fe_from_u64(out, 0);
    return 0;
  }
  xmd_48_two(wide, pfx, sizeof pfx, msg, msg_len, DST_H2, sizeof DST_H2 - 1u);
  secp_scalar_from_wide(out, wide);
  return 1;
}

int frost_verify(const unsigned char pk_bytes[FROST_POINT_BYTES], const unsigned char *msg,
                 size_t msg_len, const unsigned char sig_bytes[FROST_SIG_BYTES]) {
  G1 pk;
  FrostSig sig;
  Fe c;
  G1 lhs;
  G1 cpk;
  G1 rhs;
  if (!secp_decompress(&pk, pk_bytes))
    return 0;
  if (!frost_sig_decode(&sig, sig_bytes))
    return 0;
  if (!frost_challenge(&c, &sig.r, &pk, msg, msg_len))
    return 0;
  secp_mul(&lhs, &SECP256K1_G, &sig.z);
  secp_mul(&cpk, &pk, &c);
  secp_add(&rhs, &sig.r, &cpk);
  return point_eq(&lhs, &rhs);
}

void frost_poly_eval(Fe *out, const Fe *coeffs, size_t count, const Fe *x) {
  Fe val;
  fe_from_u64(&val, 0);
  for (size_t i = count; i > 0; i--) {
    fe_mul(&val, &val, x, &SECP256K1_FR);
    fe_add(&val, &val, &coeffs[i - 1u], &SECP256K1_FR);
  }
  *out = val;
}

int frost_lagrange(Fe *out, const Fe *ids, size_t count, const Fe *id) {
  Fe num;
  Fe den;
  Fe inv;
  Fe diff;
  int seen = 0;
  fe_from_u64(out, 0);
  if (count == 0 || count > FROST_MAX_SIGNERS || !scalar_nonzero(id))
    return 0;
  for (size_t i = 0; i < count; i++) {
    if (!scalar_nonzero(&ids[i]))
      return 0;
    if (fe_eq(&ids[i], id))
      seen = 1;
    for (size_t j = i + 1u; j < count; j++) {
      if (fe_eq(&ids[i], &ids[j]))
        return 0;
    }
  }
  if (!seen)
    return 0;
  fe_from_u64(&num, 1);
  fe_from_u64(&den, 1);
  for (size_t i = 0; i < count; i++) {
    if (fe_eq(&ids[i], id))
      continue;
    fe_mul(&num, &num, &ids[i], &SECP256K1_FR);
    fe_sub(&diff, &ids[i], id, &SECP256K1_FR);
    fe_mul(&den, &den, &diff, &SECP256K1_FR);
  }
  fe_inv(&inv, &den, &SECP256K1_FR);
  fe_mul(out, &num, &inv, &SECP256K1_FR);
  return 1;
}

int frost_combine_shares(Fe *out, const FrostShare *shares, size_t count) {
  Fe ids[FROST_MAX_SIGNERS];
  Fe acc;
  Fe lam;
  Fe term;
  fe_from_u64(out, 0);
  if (count < FROST_MIN_SIGNERS || count > FROST_MAX_SIGNERS)
    return 0;
  for (size_t i = 0; i < count; i++) {
    if (!scalar_nonzero(&shares[i].id) || !scalar_valid(&shares[i].sk))
      return 0;
    ids[i] = shares[i].id;
  }
  fe_from_u64(&acc, 0);
  for (size_t i = 0; i < count; i++) {
    if (!frost_lagrange(&lam, ids, count, &shares[i].id))
      return 0;
    fe_mul(&term, &shares[i].sk, &lam, &SECP256K1_FR);
    fe_add(&acc, &acc, &term, &SECP256K1_FR);
  }
  *out = acc;
  return 1;
}

int frost_keygen_with_coeffs(const Fe *secret, const Fe *extra_coeffs, uint32_t t, uint32_t n,
                             FrostShare *shares_out, G1 *vss_out, G1 *pk_out, G1 *member_pks_out) {
  Fe coeffs[FROST_MAX_SIGNERS];
  if (t < FROST_MIN_SIGNERS || t > n || n > FROST_MAX_SIGNERS)
    return 0;
  if (!scalar_nonzero(secret) || extra_coeffs == NULL || shares_out == NULL)
    return 0;
  coeffs[0] = *secret;
  for (uint32_t j = 1u; j < t; j++) {
    if (!scalar_valid(&extra_coeffs[j - 1u]))
      return 0;
    coeffs[j] = extra_coeffs[j - 1u];
  }
  for (uint32_t i = 1u; i <= n; i++) {
    fe_from_u64(&shares_out[i - 1u].id, i);
    frost_poly_eval(&shares_out[i - 1u].sk, coeffs, t, &shares_out[i - 1u].id);
  }
  if (vss_out != NULL) {
    for (uint32_t j = 0; j < t; j++)
      secp_mul(&vss_out[j], &SECP256K1_G, &coeffs[j]);
  }
  if (pk_out != NULL)
    secp_mul(pk_out, &SECP256K1_G, secret);
  if (member_pks_out != NULL) {
    for (uint32_t i = 0; i < n; i++)
      secp_mul(&member_pks_out[i], &SECP256K1_G, &shares_out[i].sk);
  }
  return 1;
}

int frost_derive_member_pk(G1 *out, const Fe *id, const G1 *vss, uint32_t t) {
  G1 acc;
  G1 term;
  Fe pow_i;
  memset(out, 0, sizeof *out);
  if (t < FROST_MIN_SIGNERS || t > FROST_MAX_SIGNERS || !scalar_nonzero(id) || vss == NULL)
    return 0;
  if (!secp_on_curve(&vss[0]))
    return 0;
  for (uint32_t j = 1u; j < t; j++) {
    if (!secp_is_identity(&vss[j]) && !secp_on_curve(&vss[j]))
      return 0;
  }
  memset(&acc, 0, sizeof acc);
  fe_from_u64(&pow_i, 1);
  for (uint32_t j = 0; j < t; j++) {
    secp_mul(&term, &vss[j], &pow_i);
    secp_add(&acc, &acc, &term);
    fe_mul(&pow_i, &pow_i, id, &SECP256K1_FR);
  }
  *out = acc;
  return 1;
}

int frost_vss_verify(const FrostShare *share, const G1 *vss, uint32_t t) {
  G1 lhs;
  G1 rhs;
  if (share == NULL || !scalar_valid(&share->sk))
    return 0;
  if (!frost_derive_member_pk(&rhs, &share->id, vss, t))
    return 0;
  secp_mul(&lhs, &SECP256K1_G, &share->sk);
  return point_eq(&lhs, &rhs);
}

int frost_nonce_generate(Fe *out, const Fe *secret, const unsigned char random32[32]) {
  unsigned char buf[32u + FROST_SCALAR_BYTES];
  if (!scalar_valid(secret)) {
    fe_from_u64(out, 0);
    return 0;
  }
  memcpy(buf, random32, 32u);
  secp_scalar_to_bytes(buf + 32u, secret);
  return frost_h3(out, buf, sizeof buf);
}

int frost_commit(FrostNonces *nonces_out, FrostCommit *commit_out, const FrostShare *share,
                 const unsigned char hiding_rand[32], const unsigned char binding_rand[32]) {
  if (!scalar_nonzero(&share->id) || !scalar_valid(&share->sk))
    return 0;
  if (!frost_nonce_generate(&nonces_out->hiding, &share->sk, hiding_rand))
    return 0;
  if (!frost_nonce_generate(&nonces_out->binding, &share->sk, binding_rand))
    return 0;
  commit_out->id = share->id;
  secp_mul(&commit_out->hiding, &SECP256K1_G, &nonces_out->hiding);
  secp_mul(&commit_out->binding, &SECP256K1_G, &nonces_out->binding);
  return secp_on_curve(&commit_out->hiding) && secp_on_curve(&commit_out->binding);
}

/* Validates a commitment list: 2..64 entries, non-zero strictly ascending ids,
   all hiding and binding points on the curve (not identity). */
static int validate_commits(const FrostCommit *comms, size_t count) {
  if (comms == NULL || count < FROST_MIN_SIGNERS || count > FROST_MAX_SIGNERS)
    return 0;
  for (size_t i = 0; i < count; i++) {
    if (!scalar_nonzero(&comms[i].id))
      return 0;
    if (i > 0 && !fe_lt(&comms[i - 1u].id, &comms[i].id))
      return 0;
    if (!secp_on_curve(&comms[i].hiding) || !secp_on_curve(&comms[i].binding))
      return 0;
  }
  return 1;
}

static int locate_commit(const FrostCommit *comms, size_t count, const Fe *id, size_t *out) {
  for (size_t i = 0; i < count; i++) {
    if (fe_eq(&comms[i].id, id)) {
      *out = i;
      return 1;
    }
  }
  return 0;
}

int frost_binding_factors(Fe *rhos_out, const G1 *group_pk, const FrostCommit *comms, size_t count,
                          const unsigned char *msg, size_t msg_len) {
  unsigned char rho_in[FROST_POINT_BYTES + 2u * FROST_HASH_BYTES + FROST_SCALAR_BYTES];
  unsigned char id_buf[FROST_SCALAR_BYTES];
  unsigned char pt_buf[FROST_POINT_BYTES];
  Sha256 h5;
  if (!validate_commits(comms, count) || rhos_out == NULL)
    return 0;
  if (!secp_compress(rho_in, group_pk))
    return 0;
  frost_h4(rho_in + FROST_POINT_BYTES, msg, msg_len);
  sha256_init(&h5);
  sha256_update(&h5, PFX_H5, sizeof PFX_H5 - 1u);
  for (size_t i = 0; i < count; i++) {
    secp_scalar_to_bytes(id_buf, &comms[i].id);
    sha256_update(&h5, id_buf, sizeof id_buf);
    if (!secp_compress(pt_buf, &comms[i].hiding))
      return 0;
    sha256_update(&h5, pt_buf, sizeof pt_buf);
    if (!secp_compress(pt_buf, &comms[i].binding))
      return 0;
    sha256_update(&h5, pt_buf, sizeof pt_buf);
  }
  sha256_final(&h5, rho_in + FROST_POINT_BYTES + FROST_HASH_BYTES);
  for (size_t i = 0; i < count; i++) {
    secp_scalar_to_bytes(rho_in + FROST_POINT_BYTES + 2u * FROST_HASH_BYTES, &comms[i].id);
    if (!frost_h1(&rhos_out[i], rho_in, sizeof rho_in))
      return 0;
  }
  return 1;
}

int frost_group_commitment(G1 *out, const FrostCommit *comms, const Fe *rhos, size_t count) {
  G1 acc;
  G1 term;
  memset(&acc, 0, sizeof acc);
  memset(out, 0, sizeof *out);
  if (!validate_commits(comms, count) || rhos == NULL)
    return 0;
  for (size_t i = 0; i < count; i++) {
    if (!scalar_valid(&rhos[i]))
      return 0;
    secp_add(&acc, &acc, &comms[i].hiding);
    secp_mul(&term, &comms[i].binding, &rhos[i]);
    secp_add(&acc, &acc, &term);
  }
  if (!secp_on_curve(&acc))
    return 0;
  *out = acc;
  return 1;
}

int frost_sign(FrostSigShare *out, const FrostShare *share, const G1 *group_pk,
               const FrostNonces *nonces, const unsigned char *msg, size_t msg_len,
               const FrostCommit *comms, size_t count) {
  Fe rhos[FROST_MAX_SIGNERS];
  Fe ids[FROST_MAX_SIGNERS];
  G1 r;
  G1 check_pt;
  Fe lam;
  Fe chal;
  Fe term;
  Fe z;
  size_t idx = 0;
  if (out == NULL || share == NULL || nonces == NULL)
    return 0;
  if (!scalar_nonzero(&share->id) || !scalar_valid(&share->sk))
    return 0;
  if (!scalar_valid(&nonces->hiding) || !scalar_valid(&nonces->binding))
    return 0;
  if (!frost_binding_factors(rhos, group_pk, comms, count, msg, msg_len))
    return 0;
  if (!locate_commit(comms, count, &share->id, &idx))
    return 0;
  secp_mul(&check_pt, &SECP256K1_G, &nonces->hiding);
  if (!point_eq(&check_pt, &comms[idx].hiding))
    return 0;
  secp_mul(&check_pt, &SECP256K1_G, &nonces->binding);
  if (!point_eq(&check_pt, &comms[idx].binding))
    return 0;
  if (!frost_group_commitment(&r, comms, rhos, count))
    return 0;
  for (size_t i = 0; i < count; i++)
    ids[i] = comms[i].id;
  if (!frost_lagrange(&lam, ids, count, &share->id))
    return 0;
  if (!frost_challenge(&chal, &r, group_pk, msg, msg_len))
    return 0;
  /* z_i = hiding + binding * rho_i + lambda_i * sk_i * chal mod q. */
  fe_mul(&z, &nonces->binding, &rhos[idx], &SECP256K1_FR);
  fe_add(&z, &nonces->hiding, &z, &SECP256K1_FR);
  fe_mul(&term, &lam, &share->sk, &SECP256K1_FR);
  fe_mul(&term, &term, &chal, &SECP256K1_FR);
  fe_add(&z, &z, &term, &SECP256K1_FR);
  out->id = share->id;
  out->z = z;
  return 1;
}

static int check_one_share(const FrostCommit *comm, const G1 *member_pk, const Fe *sig_z,
                           const Fe *rho, const Fe *chal, const Fe *lam) {
  G1 comm_share;
  G1 term;
  G1 lhs;
  G1 rhs;
  Fe cl;
  if (!secp_on_curve(member_pk) || !scalar_valid(sig_z))
    return 0;
  secp_mul(&term, &comm->binding, rho);
  secp_add(&comm_share, &comm->hiding, &term);
  fe_mul(&cl, chal, lam, &SECP256K1_FR);
  secp_mul(&term, member_pk, &cl);
  secp_add(&rhs, &comm_share, &term);
  secp_mul(&lhs, &SECP256K1_G, sig_z);
  return point_eq(&lhs, &rhs);
}

int frost_verify_share(const Fe *id, const G1 *member_pk, const FrostCommit *comm_i,
                       const Fe *sig_share_i, const FrostCommit *comms, size_t count,
                       const G1 *group_pk, const unsigned char *msg, size_t msg_len) {
  Fe rhos[FROST_MAX_SIGNERS];
  Fe ids[FROST_MAX_SIGNERS];
  G1 r;
  Fe chal;
  Fe lam;
  size_t idx = 0;
  if (id == NULL || member_pk == NULL || comm_i == NULL || sig_share_i == NULL)
    return 0;
  if (!frost_binding_factors(rhos, group_pk, comms, count, msg, msg_len))
    return 0;
  if (!locate_commit(comms, count, id, &idx))
    return 0;
  if (!point_eq(&comm_i->hiding, &comms[idx].hiding) ||
      !point_eq(&comm_i->binding, &comms[idx].binding))
    return 0;
  if (!frost_group_commitment(&r, comms, rhos, count))
    return 0;
  if (!frost_challenge(&chal, &r, group_pk, msg, msg_len))
    return 0;
  for (size_t i = 0; i < count; i++)
    ids[i] = comms[i].id;
  if (!frost_lagrange(&lam, ids, count, id))
    return 0;
  return check_one_share(&comms[idx], member_pk, sig_share_i, &rhos[idx], &chal, &lam);
}

int frost_aggregate(FrostSig *sig_out, const FrostCommit *comms, const FrostSigShare *shares,
                    size_t count, const G1 *group_pk, const G1 *member_pks,
                    const unsigned char *msg, size_t msg_len, size_t *bad_index) {
  Fe rhos[FROST_MAX_SIGNERS];
  Fe ids[FROST_MAX_SIGNERS];
  Fe ordered_z[FROST_MAX_SIGNERS];
  unsigned char matched[FROST_MAX_SIGNERS];
  G1 r;
  G1 lhs;
  G1 cpk;
  G1 rhs;
  Fe chal;
  Fe lam;
  Fe z;
  if (bad_index != NULL)
    *bad_index = count;
  if (sig_out != NULL)
    memset(sig_out, 0, sizeof *sig_out);
  if (sig_out == NULL || shares == NULL)
    return 0;
  if (!frost_binding_factors(rhos, group_pk, comms, count, msg, msg_len))
    return 0;
  memset(matched, 0, count);
  for (size_t i = 0; i < count; i++) {
    size_t idx = 0;
    if (!scalar_valid(&shares[i].z) || !locate_commit(comms, count, &shares[i].id, &idx))
      return 0;
    if (matched[idx])
      return 0;
    matched[idx] = 1u;
    ordered_z[idx] = shares[i].z;
  }
  for (size_t i = 0; i < count; i++) {
    if (!matched[i])
      return 0;
    ids[i] = comms[i].id;
  }
  if (!frost_group_commitment(&r, comms, rhos, count))
    return 0;
  if (!frost_challenge(&chal, &r, group_pk, msg, msg_len))
    return 0;
  if (member_pks != NULL) {
    for (size_t i = 0; i < count; i++) {
      if (!frost_lagrange(&lam, ids, count, &comms[i].id))
        return 0;
      if (!check_one_share(&comms[i], &member_pks[i], &ordered_z[i], &rhos[i], &chal, &lam)) {
        if (bad_index != NULL)
          *bad_index = i;
        return 0;
      }
    }
  }
  fe_from_u64(&z, 0);
  for (size_t i = 0; i < count; i++)
    fe_add(&z, &z, &ordered_z[i], &SECP256K1_FR);
  secp_mul(&lhs, &SECP256K1_G, &z);
  secp_mul(&cpk, group_pk, &chal);
  secp_add(&rhs, &r, &cpk);
  if (!point_eq(&lhs, &rhs))
    return 0;
  sig_out->r = r;
  sig_out->z = z;
  return 1;
}

int frost_members_hash(unsigned char out[FROST_HASH_BYTES], const unsigned char *member_pks,
                       uint32_t n) {
  unsigned char n_be[4];
  Sha256 c;
  if (member_pks == NULL || n == 0 || n > FROST_MAX_SIGNERS)
    return 0;
  put_be32(n_be, n);
  sha256_init(&c);
  sha256_update(&c, TAG_MEMBERS, sizeof TAG_MEMBERS - 1u);
  sha256_update(&c, n_be, sizeof n_be);
  sha256_update(&c, member_pks, (size_t)n * FROST_POINT_BYTES);
  sha256_final(&c, out);
  return 1;
}

int frost_constitution_hash(unsigned char out[FROST_HASH_BYTES], uint64_t epoch, uint32_t t,
                            uint32_t n, const unsigned char group_pk[FROST_POINT_BYTES],
                            const unsigned char members_hash[FROST_HASH_BYTES], uint64_t ruleset,
                            const unsigned char *params, uint32_t param_count) {
  unsigned char b8[8];
  unsigned char b4[4];
  Sha256 c;
  if (group_pk == NULL || members_hash == NULL || param_count > FROST_MAX_SIGNERS)
    return 0;
  if (param_count > 0 && params == NULL)
    return 0;
  sha256_init(&c);
  sha256_update(&c, TAG_CONST, sizeof TAG_CONST - 1u);
  put_be64(b8, epoch);
  sha256_update(&c, b8, sizeof b8);
  put_be32(b4, t);
  sha256_update(&c, b4, sizeof b4);
  put_be32(b4, n);
  sha256_update(&c, b4, sizeof b4);
  sha256_update(&c, group_pk, FROST_POINT_BYTES);
  sha256_update(&c, members_hash, FROST_HASH_BYTES);
  put_be64(b8, ruleset);
  sha256_update(&c, b8, sizeof b8);
  put_be32(b4, param_count);
  sha256_update(&c, b4, sizeof b4);
  if (param_count > 0)
    sha256_update(&c, params, (size_t)param_count * FROST_SCALAR_BYTES);
  sha256_final(&c, out);
  return 1;
}

void frost_amend_msg(unsigned char out[FROST_HASH_BYTES],
                     const unsigned char prev_const_hash[FROST_HASH_BYTES], uint64_t next_epoch,
                     const unsigned char next_const_hash[FROST_HASH_BYTES]) {
  unsigned char b8[8];
  Sha256 c;
  put_be64(b8, next_epoch);
  sha256_init(&c);
  sha256_update(&c, TAG_AMEND, sizeof TAG_AMEND - 1u);
  sha256_update(&c, prev_const_hash, FROST_HASH_BYTES);
  sha256_update(&c, b8, sizeof b8);
  sha256_update(&c, next_const_hash, FROST_HASH_BYTES);
  sha256_final(&c, out);
}
