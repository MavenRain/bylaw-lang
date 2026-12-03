/* SHA-256 (FIPS 180-4) and expand_message_xmd with SHA-256 (RFC 9380
   section 5.3.1) for the RFC 9591 FROST(secp256k1, SHA-256) hashes (S5 U1).
   The compression is from tranche-lang 6f9ea96 src/sha256.c; the stream
   form and expand_message_xmd are new. */
#ifndef LANG_FRONT_SHA256_H
#define LANG_FRONT_SHA256_H
#include <stddef.h>
#include <stdint.h>

enum { SHA256_BLOCK = 64, SHA256_DIGEST = 32 };

/* A hash in progress. FILL bytes of BLOCK wait for the next compression. */
typedef struct {
  uint32_t state[8];
  uint64_t total;
  unsigned char block[SHA256_BLOCK];
  size_t fill;
} Sha256;

void sha256_init(Sha256 *c);
void sha256_update(Sha256 *c, const unsigned char *data, size_t size);
/* Writes the digest. C must be initialized again before the next use. */
void sha256_final(Sha256 *c, unsigned char digest[SHA256_DIGEST]);
void sha256(const unsigned char *data, size_t size, unsigned char digest[SHA256_DIGEST]);

/* expand_message_xmd (RFC 9380 section 5.3.1) with H = SHA-256
   (b_in_bytes 32, s_in_bytes 64): LEN uniform bytes at OUT from MSG and
   DST. Returns 1, or 0 (OUT unchanged) when ell = ceil(LEN / 32) is above
   255 (LEN above 8160) or DST is longer than 255 bytes. */
int expand_message_xmd(unsigned char *out, size_t len, const unsigned char *msg, size_t msg_len,
                       const unsigned char *dst, size_t dst_len);
#endif
