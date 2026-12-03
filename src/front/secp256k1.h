/* secp256k1 (SEC 2 section 2.4.1) for RFC 9591 FROST(secp256k1, SHA-256)
   (S5 U1): the curve y^2 = x^3 + 7 over the generic fe_* and ec0_* of
   front/bn254.h, and the SEC1 33-byte compressed point form.

   p = 0xfffffffffffffffffffffffffffffffffffffffffffffffffffffffefffffc2f (Fp)
   q = 0xfffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141 (Fr)

   A point is a G1 in affine form; (0, 0) is the identity. (0, 0) is not on
   the curve (0 is not 7), and the identity has no 33-byte form. */
#ifndef LANG_FRONT_SECP256K1_H
#define LANG_FRONT_SECP256K1_H

#include "front/bn254.h"

enum { SECP_POINT_BYTES = 33, SECP_SCALAR_BYTES = 32, SECP_WIDE_BYTES = 48 };

extern const Modulus SECP256K1_FP;
extern const Modulus SECP256K1_FR;
extern const G1 SECP256K1_G;

/* 1 when P is the identity (0, 0). */
int secp_is_identity(const G1 *p);
/* 1 when P is a point of the curve with coordinates below p; 0 for the
   identity. */
int secp_on_curve(const G1 *p);
/* SEC1 compressed form: 0x02 (y even) or 0x03 (y odd), then x as 32 bytes
   big endian. Returns 1, or 0 (OUT all zero) when P is the identity or not
   on the curve (RFC 9591 section 4.3). */
int secp_compress(unsigned char out[SECP_POINT_BYTES], const G1 *p);
/* The point of IN. Returns 1, or 0 (OUT the identity) when the prefix is
   not 0x02 or 0x03, x is p or more, or x^3 + 7 is no square. The y is
   (x^3 + 7)^((p + 1) / 4), negated when its parity is not the prefix bit. */
int secp_decompress(G1 *out, const unsigned char in[SECP_POINT_BYTES]);

/* A scalar is an Fe with a value below q. Returns 1, or 0 (OUT zero) when
   the 32 big-endian bytes of IN are q or more (RFC 9591 DeserializeScalar). */
int secp_scalar_from_bytes(Fe *out, const unsigned char in[SECP_SCALAR_BYTES]);
/* The 48 big-endian bytes of IN mod q (RFC 9591 H1, H2 and H3 after
   expand_message_xmd with 48 bytes). */
void secp_scalar_from_wide(Fe *out, const unsigned char in[SECP_WIDE_BYTES]);
void secp_scalar_to_bytes(unsigned char out[SECP_SCALAR_BYTES], const Fe *s);

/* Each operation takes points on the curve or the identity. OUT can be A,
   B or P. */
void secp_add(G1 *out, const G1 *a, const G1 *b);
void secp_neg(G1 *out, const G1 *a);
/* K times P for a scalar K (below q). */
void secp_mul(G1 *out, const G1 *p, const Fe *k);

#endif
