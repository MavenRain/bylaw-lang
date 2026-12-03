/* secp256k1 over the generic field and a = 0 curve code of front/bn254.c.
   The square root and the parity rule are from restrict-lang a0f4784
   src/front/secp256k1.c (lift_x). */
#include "front/secp256k1.h"

#include <string.h>

const Modulus SECP256K1_FP = {{0xfffffc2fu, 0xfffffffeu, 0xffffffffu, 0xffffffffu,
                               0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu}};
const Modulus SECP256K1_FR = {{0xd0364141u, 0xbfd25e8cu, 0xaf48a03bu, 0xbaaedce6u,
                               0xfffffffeu, 0xffffffffu, 0xffffffffu, 0xffffffffu}};
const G1 SECP256K1_G = {{{0x16f81798u, 0x59f2815bu, 0x2dce28d9u, 0x029bfcdbu,
                          0xce870b07u, 0x55a06295u, 0xf9dcbbacu, 0x79be667eu}},
                        {{0xfb10d4b8u, 0x9c47d08fu, 0xa6855419u, 0xfd17b448u,
                          0x0e1108a8u, 0x5da4fbfcu, 0x26a3c465u, 0x483ada77u}}};

/* (p + 1) / 4: p = 3 mod 4, so A^((p + 1) / 4) is a square root of a square A. */
static const U256 SQRT_EXP = {{0xffffffffbfffff0cull, 0xffffffffffffffffull, 0xffffffffffffffffull, 0x3fffffffffffffffull}};

/* The 32 big-endian bytes at IN as a word. */
static void get_word(U256 *out, const unsigned char *in) {
  for (unsigned k = 0; k < 4u; k++) {
    out->limb[3u - k] = 0;
    for (unsigned j = 0; j < 8u; j++)
      out->limb[3u - k] = (out->limb[3u - k] << 8) | in[8u * k + j];
  }
}

/* The 32 big-endian bytes of X at OUT. */
static void put_word(unsigned char *out, const U256 *x) {
  for (unsigned i = 0; i < 32u; i++)
    out[i] = (unsigned char)(x->limb[3u - i / 8u] >> (56u - 8u * (i % 8u)));
}

/* 1 when the limbs of A are below p. */
static int below_p(const Fe *a) {
  Fe p;
  memcpy(p.w, SECP256K1_FP.w, sizeof p.w);
  return fe_lt(a, &p);
}

/* x^3 + 7 mod p. */
static void curve_rhs(Fe *out, const Fe *x) {
  Fe seven;
  fe_from_u64(&seven, 7);
  fe_mul(out, x, x, &SECP256K1_FP);
  fe_mul(out, out, x, &SECP256K1_FP);
  fe_add(out, out, &seven, &SECP256K1_FP);
}

int secp_is_identity(const G1 *p) {
  Fe zero;
  fe_from_u64(&zero, 0);
  return fe_eq(&p->x, &zero) && fe_eq(&p->y, &zero);
}

int secp_on_curve(const G1 *p) {
  Fe lhs;
  Fe rhs;
  if (!below_p(&p->x) || !below_p(&p->y))
    return 0;
  fe_mul(&lhs, &p->y, &p->y, &SECP256K1_FP);
  curve_rhs(&rhs, &p->x);
  return fe_eq(&lhs, &rhs);
}

int secp_compress(unsigned char out[SECP_POINT_BYTES], const G1 *p) {
  U256 w;
  memset(out, 0, SECP_POINT_BYTES);
  if (secp_is_identity(p) || !secp_on_curve(p))
    return 0;
  fe_to_u256(&w, &p->y);
  out[0] = (unsigned char)(0x02u | (unsigned)(w.limb[0] & 1u));
  fe_to_u256(&w, &p->x);
  put_word(out + 1, &w);
  return 1;
}

int secp_decompress(G1 *out, const unsigned char in[SECP_POINT_BYTES]) {
  U256 w;
  Fe x;
  Fe rhs;
  Fe y;
  Fe sq;
  memset(out, 0, sizeof *out);
  if (in[0] != 0x02u && in[0] != 0x03u)
    return 0;
  get_word(&w, in + 1);
  if (!fe_from_u256(&x, &w, &SECP256K1_FP))
    return 0;
  curve_rhs(&rhs, &x);
  fe_pow(&y, &rhs, &SQRT_EXP, &SECP256K1_FP);
  fe_mul(&sq, &y, &y, &SECP256K1_FP);
  if (!fe_eq(&sq, &rhs))
    return 0;
  fe_to_u256(&w, &y);
  if ((unsigned)(w.limb[0] & 1u) != (unsigned)(in[0] & 1u))
    fe_neg(&y, &y, &SECP256K1_FP);
  out->x = x;
  out->y = y;
  return 1;
}

int secp_scalar_from_bytes(Fe *out, const unsigned char in[SECP_SCALAR_BYTES]) {
  U256 w;
  get_word(&w, in);
  if (fe_from_u256(out, &w, &SECP256K1_FR))
    return 1;
  fe_from_u64(out, 0);
  return 0;
}

/* Horner over the bytes: S = S * 256 + byte mod q. */
void secp_scalar_from_wide(Fe *out, const unsigned char in[SECP_WIDE_BYTES]) {
  Fe base;
  Fe digit;
  fe_from_u64(&base, 256);
  fe_from_u64(out, 0);
  for (unsigned i = 0; i < (unsigned)SECP_WIDE_BYTES; i++) {
    fe_from_u64(&digit, in[i]);
    fe_mul(out, out, &base, &SECP256K1_FR);
    fe_add(out, out, &digit, &SECP256K1_FR);
  }
}

void secp_scalar_to_bytes(unsigned char out[SECP_SCALAR_BYTES], const Fe *s) {
  U256 w;
  fe_to_u256(&w, s);
  put_word(out, &w);
}

void secp_add(G1 *out, const G1 *a, const G1 *b) {
  ec0_add(out, a, b, &SECP256K1_FP);
}

void secp_neg(G1 *out, const G1 *a) {
  out->x = a->x;
  fe_neg(&out->y, &a->y, &SECP256K1_FP);
}

void secp_mul(G1 *out, const G1 *p, const Fe *k) {
  U256 w;
  fe_to_u256(&w, k);
  ec0_mul(out, p, &w, &SECP256K1_FP);
}
