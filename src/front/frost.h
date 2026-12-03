/* RFC 9591 FROST(secp256k1, SHA-256) threshold signatures and canonical
   governance hashes (S5 U2, Q-S1-5 (a), Q-S5-4 (a)).

   Ciphersuite context string: "FROST-secp256k1-SHA256-v1".
   Canonical signature encoding (Appendix A): R_encoded[33] || z_encoded[32].
   Verification (Appendix B): z * G == R + H2(R || PK || msg) * PK. */
#ifndef LANG_FRONT_FROST_H
#define LANG_FRONT_FROST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "front/secp256k1.h"
#include "front/sha256.h"

enum {
  FROST_POINT_BYTES = SECP_POINT_BYTES,
  FROST_SCALAR_BYTES = SECP_SCALAR_BYTES,
  FROST_SIG_BYTES = SECP_POINT_BYTES + SECP_SCALAR_BYTES,
  FROST_HASH_BYTES = SHA256_DIGEST,
  FROST_MIN_SIGNERS = 2,
  FROST_MAX_SIGNERS = 64
};

/* A participant's Shamir share (id, sk) where id is a non-zero scalar. */
typedef struct {
  Fe id;
  Fe sk;
} FrostShare;

/* Round 1 secret nonce pair (hiding, binding). Single use only. */
typedef struct {
  Fe hiding;
  Fe binding;
} FrostNonces;

/* Round 1 public commitment entry (id, D_i, E_i). */
typedef struct {
  Fe id;
  G1 hiding;
  G1 binding;
} FrostCommit;

/* Round 2 signature share (id, z_i). */
typedef struct {
  Fe id;
  Fe z;
} FrostSigShare;

/* Aggregate Schnorr signature (R, z). */
typedef struct {
  G1 r;
  Fe z;
} FrostSig;

/* RFC 9591 section 6.5 domain-separated hash functions H1 to H5.
   H1, H2, H3 return 1 on success (0 only if expand_message_xmd fails). */
int frost_h1(Fe *out, const unsigned char *msg, size_t len);
int frost_h2(Fe *out, const unsigned char *msg, size_t len);
int frost_h3(Fe *out, const unsigned char *msg, size_t len);
void frost_h4(unsigned char out[FROST_HASH_BYTES], const unsigned char *msg, size_t len);
void frost_h5(unsigned char out[FROST_HASH_BYTES], const unsigned char *msg, size_t len);

/* Canonical 65-byte signature encoding (Appendix A). Return 1 on success. */
int frost_sig_encode(unsigned char out[FROST_SIG_BYTES], const FrostSig *sig);
int frost_sig_decode(FrostSig *out, const unsigned char in[FROST_SIG_BYTES]);

/* Challenge H2(SerializeElement(R) || SerializeElement(PK) || msg). */
int frost_challenge(Fe *out, const G1 *r, const G1 *pk, const unsigned char *msg, size_t msg_len);

/* RFC 9591 Appendix B prime_order_verify on canonical serialized bytes.
   Returns 1 when PK and SIG decode cleanly and z * G == R + c * PK. */
int frost_verify(const unsigned char pk_bytes[FROST_POINT_BYTES], const unsigned char *msg,
                 size_t msg_len, const unsigned char sig_bytes[FROST_SIG_BYTES]);

/* Polynomial evaluation (Horner, Appendix C.1.1), Lagrange coefficient
   (section 4.2) and share combination (Appendix C.1). */
void frost_poly_eval(Fe *out, const Fe *coeffs, size_t count, const Fe *x);
int frost_lagrange(Fe *out, const Fe *ids, size_t count, const Fe *id);
int frost_combine_shares(Fe *out, const FrostShare *shares, size_t count);

/* Appendix C.1 trusted-dealer keygen with explicit secret and T - 1 higher
   coefficients. Writes N shares, optional T VSS commitments, optional group
   PK, and optional N participant public keys. Requires 2 <= T <= N <= 64. */
int frost_keygen_with_coeffs(const Fe *secret, const Fe *extra_coeffs, uint32_t t, uint32_t n,
                             FrostShare *shares_out, G1 *vss_out, G1 *pk_out, G1 *member_pks_out);

/* Appendix C.2 Feldman VSS verification and participant public key derivation. */
int frost_vss_verify(const FrostShare *share, const G1 *vss, uint32_t t);
int frost_derive_member_pk(G1 *out, const Fe *id, const G1 *vss, uint32_t t);

/* Section 4.1 nonce_generate and section 5.1 Round 1 commit. */
int frost_nonce_generate(Fe *out, const Fe *secret, const unsigned char random32[32]);
int frost_commit(FrostNonces *nonces_out, FrostCommit *commit_out, const FrostShare *share,
                 const unsigned char hiding_rand[32], const unsigned char binding_rand[32]);

/* Section 4.4 binding factors and section 4.5 group commitment.
   COMMS must have 2 <= COUNT <= 64 entries sorted strictly ascending by id. */
int frost_binding_factors(Fe *rhos_out, const G1 *group_pk, const FrostCommit *comms, size_t count,
                          const unsigned char *msg, size_t msg_len);
int frost_group_commitment(G1 *out, const FrostCommit *comms, const Fe *rhos, size_t count);

/* Section 5.2 Round 2 signature share generation. */
int frost_sign(FrostSigShare *out, const FrostShare *share, const G1 *group_pk,
               const FrostNonces *nonces, const unsigned char *msg, size_t msg_len,
               const FrostCommit *comms, size_t count);

/* Section 5.3 signature share verification and aggregation.
   When MEMBER_PKS is non-NULL (COUNT entries aligned with COMMS), each share
   is verified; on a bad share *BAD_INDEX (if non-NULL) receives its index in
   COMMS and 0 is returned. The final signature is always verified under
   GROUP_PK before returning 1. */
int frost_verify_share(const Fe *id, const G1 *member_pk, const FrostCommit *comm_i,
                       const Fe *sig_share_i, const FrostCommit *comms, size_t count,
                       const G1 *group_pk, const unsigned char *msg, size_t msg_len);
int frost_aggregate(FrostSig *sig_out, const FrostCommit *comms, const FrostSigShare *shares,
                    size_t count, const G1 *group_pk, const G1 *member_pks,
                    const unsigned char *msg, size_t msg_len, size_t *bad_index);

/* Canonical governance SHA-256 digests (shared by CLI, U3 checker and U4c Wasm).
   MEMBER_PKS holds N * 33 contiguous compressed keys; PARAMS holds PARAM_COUNT * 32
   contiguous big-endian U256 words. */
int frost_members_hash(unsigned char out[FROST_HASH_BYTES], const unsigned char *member_pks,
                       uint32_t n);
int frost_constitution_hash(unsigned char out[FROST_HASH_BYTES], uint64_t epoch, uint32_t t,
                            uint32_t n, const unsigned char group_pk[FROST_POINT_BYTES],
                            const unsigned char members_hash[FROST_HASH_BYTES], uint64_t ruleset,
                            const unsigned char *params, uint32_t param_count);
void frost_amend_msg(unsigned char out[FROST_HASH_BYTES],
                     const unsigned char prev_const_hash[FROST_HASH_BYTES], uint64_t next_epoch,
                     const unsigned char next_const_hash[FROST_HASH_BYTES]);

/* Entry point for `langc frost <subcmd> [ARGS...]` (src/front/frost_cli.c).
   Exit 0 ok, 1 crypto/verification refusal, 2 usage or IO. */
int frost_cli(int argc, char **argv, FILE *out, FILE *err);

#endif
