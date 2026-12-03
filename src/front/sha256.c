/* SHA-256 (FIPS 180-4 sections 4.2.2, 5.1.1, 5.3.3 and 6.2). Words are
 * read and written big-endian byte by byte, so the result does not depend
 * on the byte order of the host. */
#include "front/sha256.h"

enum { SHA256_ROUNDS = 64, XMD_MAX_ELL = 255, XMD_MAX_DST = 255 };

static const uint32_t round_constant[SHA256_ROUNDS] = {
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static const uint32_t initial_hash[8] = {
  0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
};

static uint32_t rotate(uint32_t value, unsigned bits) {
  return (value >> bits) | (value << (32 - bits));
}

/* One 64-byte block into STATE (section 6.2.2). */
static void compress(uint32_t state[8], const unsigned char *block) {
  uint32_t w[SHA256_ROUNDS];
  uint32_t v[8];
  for (unsigned t = 0; t < 16; t++)
    w[t] = ((uint32_t)block[4 * t] << 24) | ((uint32_t)block[4 * t + 1] << 16) |
           ((uint32_t)block[4 * t + 2] << 8) | (uint32_t)block[4 * t + 3];
  for (unsigned t = 16; t < SHA256_ROUNDS; t++) {
    uint32_t s0 = rotate(w[t - 15], 7) ^ rotate(w[t - 15], 18) ^ (w[t - 15] >> 3);
    uint32_t s1 = rotate(w[t - 2], 17) ^ rotate(w[t - 2], 19) ^ (w[t - 2] >> 10);
    w[t] = s1 + w[t - 7] + s0 + w[t - 16];
  }
  for (unsigned i = 0; i < 8; i++)
    v[i] = state[i];
  for (unsigned t = 0; t < SHA256_ROUNDS; t++) {
    uint32_t a = v[0];
    uint32_t e = v[4];
    uint32_t ch = (e & v[5]) ^ (~e & v[6]);
    uint32_t maj = (a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]);
    uint32_t t1 = v[7] + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) + ch + round_constant[t] + w[t];
    uint32_t t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + maj;
    v[7] = v[6];
    v[6] = v[5];
    v[5] = v[4];
    v[4] = v[3] + t1;
    v[3] = v[2];
    v[2] = v[1];
    v[1] = v[0];
    v[0] = t1 + t2;
  }
  for (unsigned i = 0; i < 8; i++)
    state[i] += v[i];
}

void sha256_init(Sha256 *c) {
  for (unsigned i = 0; i < 8; i++)
    c->state[i] = initial_hash[i];
  c->total = 0;
  c->fill = 0;
}

void sha256_update(Sha256 *c, const unsigned char *data, size_t size) {
  for (size_t i = 0; i < size; i++) {
    c->block[c->fill] = data[i];
    c->fill++;
    if (c->fill == SHA256_BLOCK) {
      compress(c->state, c->block);
      c->fill = 0;
    }
  }
  c->total += (uint64_t)size;
}

/* The pad (section 5.1.1): 0x80, zero bytes, then the 64-bit length in
   bits. A tail of 56 bytes or more leaves no room for the length, so the
   pad takes a second block. */
void sha256_final(Sha256 *c, unsigned char digest[SHA256_DIGEST]) {
  uint64_t bits = c->total * 8u;
  c->block[c->fill] = 0x80u;
  for (size_t i = c->fill + 1; i < SHA256_BLOCK; i++)
    c->block[i] = 0;
  if (c->fill + 9 > SHA256_BLOCK) {
    compress(c->state, c->block);
    for (size_t i = 0; i < SHA256_BLOCK; i++)
      c->block[i] = 0;
  }
  for (unsigned i = 0; i < 8; i++)
    c->block[SHA256_BLOCK - 1 - i] = (unsigned char)(bits >> (8 * i));
  compress(c->state, c->block);
  for (unsigned i = 0; i < SHA256_DIGEST; i++)
    digest[i] = (unsigned char)(c->state[i / 4] >> (24 - 8 * (i % 4)));
  c->fill = 0;
}

void sha256(const unsigned char *data, size_t size, unsigned char digest[SHA256_DIGEST]) {
  Sha256 c;
  sha256_init(&c);
  sha256_update(&c, data, size);
  sha256_final(&c, digest);
}

/* DST_prime = DST || I2OSP(len(DST), 1). */
static void absorb_dst(Sha256 *c, const unsigned char *dst, size_t dst_len) {
  unsigned char size = (unsigned char)dst_len;
  sha256_update(c, dst, dst_len);
  sha256_update(c, &size, 1);
}

int expand_message_xmd(unsigned char *out, size_t len, const unsigned char *msg, size_t msg_len,
                       const unsigned char *dst, size_t dst_len) {
  static const unsigned char z_pad[SHA256_BLOCK] = {0};
  size_t ell = (len + SHA256_DIGEST - 1) / SHA256_DIGEST;
  unsigned char b0[SHA256_DIGEST];
  unsigned char bi[SHA256_DIGEST];
  unsigned char head[3];
  Sha256 c;
  if (ell > XMD_MAX_ELL || dst_len > XMD_MAX_DST)
    return 0;
  /* b_0 = H(Z_pad || msg || I2OSP(len, 2) || I2OSP(0, 1) || DST_prime). */
  head[0] = (unsigned char)(len >> 8);
  head[1] = (unsigned char)len;
  head[2] = 0;
  sha256_init(&c);
  sha256_update(&c, z_pad, sizeof z_pad);
  sha256_update(&c, msg, msg_len);
  sha256_update(&c, head, sizeof head);
  absorb_dst(&c, dst, dst_len);
  sha256_final(&c, b0);
  /* b_1 = H(b_0 || I2OSP(1, 1) || DST_prime); b_i = H((b_0 xor b_(i - 1))
     || I2OSP(i, 1) || DST_prime). */
  for (size_t i = 0; i < SHA256_DIGEST; i++)
    bi[i] = 0;
  for (size_t i = 1; i <= ell; i++) {
    unsigned char index = (unsigned char)i;
    size_t done = (i - 1) * SHA256_DIGEST;
    for (size_t j = 0; j < SHA256_DIGEST; j++)
      bi[j] = (unsigned char)(b0[j] ^ bi[j]);
    sha256_init(&c);
    sha256_update(&c, bi, sizeof bi);
    sha256_update(&c, &index, 1);
    absorb_dst(&c, dst, dst_len);
    sha256_final(&c, bi);
    for (size_t j = 0; j < SHA256_DIGEST && done + j < len; j++)
      out[done + j] = bi[j];
  }
  return 1;
}
