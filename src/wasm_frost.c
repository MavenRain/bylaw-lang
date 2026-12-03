/* Zero-trap Wasm MVP RFC 9591 FROST(secp256k1, SHA-256) verifier core
   (S5 U4b, Q-S5-2 (a)).

   Emits 21 self-contained Wasm MVP functions with zero trap opcodes (per
   src/scan.c TRAPS) and fixed linear memory. All field operations are
   Montgomery CIOS parameterized by a 136-byte modulus record so S6 can
   reuse fe_* and secp_* (a = 0 curves) for BN254. */
#include "wasm_frost.h"

#include <stdlib.h>
#include <string.h>

#include "front/bn254.h"
#include "front/secp256k1.h"

/* Wasm 1.0 opcodes used by the verifier core. None is in src/scan.c TRAPS. */
enum {
  OP_BLOCK = 0x02,
  OP_LOOP = 0x03,
  OP_IF = 0x04,
  OP_ELSE = 0x05,
  OP_END = 0x0B,
  OP_BR = 0x0C,
  OP_BR_IF = 0x0D,
  OP_RETURN = 0x0F,
  OP_CALL = 0x10,
  OP_SELECT = 0x1B,
  OP_LOCAL_GET = 0x20,
  OP_LOCAL_SET = 0x21,
  OP_LOCAL_TEE = 0x22,
  OP_I32_LOAD = 0x28,
  OP_I32_LOAD8_U = 0x2D,
  OP_I64_LOAD32_U = 0x35,
  OP_I32_STORE = 0x36,
  OP_I32_STORE8 = 0x3A,
  OP_I64_STORE32 = 0x3E,
  OP_I32_CONST = 0x41,
  OP_I64_CONST = 0x42,
  OP_I32_EQZ = 0x45,
  OP_I32_EQ = 0x46,
  OP_I32_NE = 0x47,
  OP_I32_LT_U = 0x49,
  OP_I32_GT_U = 0x4B,
  OP_I32_LE_U = 0x4D,
  OP_I32_GE_U = 0x4F,
  OP_I32_ADD = 0x6A,
  OP_I32_SUB = 0x6B,
  OP_I32_AND = 0x71,
  OP_I32_OR = 0x72,
  OP_I32_XOR = 0x73,
  OP_I32_SHL = 0x74,
  OP_I32_SHR_U = 0x76,
  OP_I32_ROTR = 0x78,
  OP_I64_ADD = 0x7C,
  OP_I64_SUB = 0x7D,
  OP_I64_MUL = 0x7E,
  OP_I64_AND = 0x83,
  OP_I64_SHR_U = 0x88,
  OP_I32_WRAP_I64 = 0xA7
};

enum {
  WT_VOID = 0x40,
  WT_FUNC = 0x60,
  WT_I64 = 0x7E,
  WT_I32 = 0x7F
};

enum {
  WSEC_TYPE = 1,
  WSEC_FUNC = 3,
  WSEC_MEM = 5,
  WSEC_EXPORT = 7,
  WSEC_CODE = 10,
  WSEC_DATA = 11
};

/* --- Byte buffer and LEB128 writers --- */

static void put_b(WfBuf *b, unsigned char v) {
  if (!b->ok || b->len >= b->cap) {
    b->ok = 0;
    return;
  }
  b->p[b->len++] = v;
}

static void put_bytes(WfBuf *b, const unsigned char *src, size_t n) {
  if (!b->ok || n > b->cap - b->len) {
    b->ok = 0;
    return;
  }
  if (n > 0) memcpy(b->p + b->len, src, n);
  b->len += n;
}

static void put_uleb(WfBuf *b, uint32_t v) {
  do {
    unsigned char byte = (unsigned char)(v & 0x7Fu);
    v >>= 7;
    if (v != 0) byte |= 0x80u;
    put_b(b, byte);
  } while (v != 0);
}

static void put_sleb(WfBuf *b, int32_t v) {
  int more = 1;
  while (more) {
    unsigned char byte = (unsigned char)(v & 0x7F);
    int sign = (byte & 0x40) != 0;
    v = v >= 0 ? (v >> 7) : (int32_t)(~((~(uint32_t)v) >> 7));
    if ((v == 0 && !sign) || (v == -1 && sign)) more = 0;
    else byte |= 0x80u;
    put_b(b, byte);
  }
}

static void put_sleb64(WfBuf *b, int64_t v) {
  int more = 1;
  while (more) {
    unsigned char byte = (unsigned char)(v & 0x7F);
    int sign = (byte & 0x40) != 0;
    v = v >= 0 ? (v >> 7) : (int64_t)(~((~(uint64_t)v) >> 7));
    if ((v == 0 && !sign) || (v == -1 && sign)) more = 0;
    else byte |= 0x80u;
    put_b(b, byte);
  }
}

static void put_str(WfBuf *b, const char *s) {
  size_t n = strlen(s);
  put_uleb(b, (uint32_t)n);
  put_bytes(b, (const unsigned char *)s, n);
}

/* --- Emitter context and instruction helpers --- */

typedef struct {
  WfBuf *b;
  uint32_t fbase;
  uint32_t mbase;
} WfCtx;

typedef struct {
  int is_loc;
  uint32_t v;
  uint32_t off;
} WfArg;

static WfArg AL(uint32_t loc) {
  WfArg a = {1, loc, 0};
  return a;
}

static WfArg ALO(uint32_t loc, uint32_t off) {
  WfArg a = {1, loc, off};
  return a;
}

static WfArg AM(uint32_t off) {
  WfArg a = {0, off, 0};
  return a;
}

static void op(WfBuf *b, unsigned opc) { put_b(b, (unsigned char)opc); }
static void op_u(WfBuf *b, unsigned opc, uint32_t u) { put_b(b, (unsigned char)opc); put_uleb(b, u); }
static void op_mem(WfBuf *b, unsigned opc, uint32_t align, uint32_t off) {
  put_b(b, (unsigned char)opc);
  put_uleb(b, align);
  put_uleb(b, off);
}
static void i32c(WfBuf *b, int32_t v) { put_b(b, OP_I32_CONST); put_sleb(b, v); }
static void i64c(WfBuf *b, int64_t v) { put_b(b, OP_I64_CONST); put_sleb64(b, v); }
static void lget(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_GET, n); }
static void lset(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_SET, n); }
static void ltee(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_TEE, n); }
static void blk(WfBuf *b) { put_b(b, OP_BLOCK); put_b(b, WT_VOID); }
static void lp(WfBuf *b) { put_b(b, OP_LOOP); put_b(b, WT_VOID); }
static void if_v(WfBuf *b) { put_b(b, OP_IF); put_b(b, WT_VOID); }
static void els(WfBuf *b) { put_b(b, OP_ELSE); }
static void end(WfBuf *b) { put_b(b, OP_END); }
static void br(WfBuf *b, uint32_t d) { op_u(b, OP_BR, d); }
static void brif(WfBuf *b, uint32_t d) { op_u(b, OP_BR_IF, d); }
static void ret(WfBuf *b) { put_b(b, OP_RETURN); }
static void sel(WfBuf *b) { put_b(b, OP_SELECT); }
static void ld32(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_LOAD, 2, off); }
static void st32(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_STORE, 2, off); }
static void ld8(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_LOAD8_U, 0, off); }
static void st8(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_STORE8, 0, off); }
static void ld64u32(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_LOAD32_U, 2, off); }
static void st64u32(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_STORE32, 2, off); }

static void wcall(const WfCtx *c, uint32_t fn) { op_u(c->b, OP_CALL, c->fbase + fn); }

static void push_arg(const WfCtx *c, WfArg x) {
  if (x.is_loc) {
    lget(c->b, x.v);
    if (x.off != 0) {
      i32c(c->b, (int32_t)x.off);
      op(c->b, OP_I32_ADD);
    }
  } else {
    i32c(c->b, (int32_t)(c->mbase + x.v + x.off));
  }
}

static void call1(const WfCtx *c, uint32_t fn, WfArg a0) {
  push_arg(c, a0);
  wcall(c, fn);
}

static void call2(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1) {
  push_arg(c, a0);
  push_arg(c, a1);
  wcall(c, fn);
}

static void call3(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1, WfArg a2) {
  push_arg(c, a0);
  push_arg(c, a1);
  push_arg(c, a2);
  wcall(c, fn);
}

static void call4(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1, WfArg a2, WfArg a3) {
  push_arg(c, a0);
  push_arg(c, a1);
  push_arg(c, a2);
  push_arg(c, a3);
  wcall(c, fn);
}

static void put_locals(WfBuf *b, uint32_t ni32, uint32_t ni64) {
  uint32_t ng = (ni32 > 0 ? 1u : 0u) + (ni64 > 0 ? 1u : 0u);
  put_uleb(b, ng);
  if (ni32 > 0) {
    put_uleb(b, ni32);
    put_b(b, WT_I32);
  }
  if (ni64 > 0) {
    put_uleb(b, ni64);
    put_b(b, WT_I64);
  }
}

/* Load big-endian u32 at *(addr_loc + off .. +3), leaving i32 on stack. */
static void emit_be32_load(WfBuf *b, uint32_t addr_loc, uint32_t off) {
  lget(b, addr_loc); ld8(b, off); i32c(b, 24); op(b, OP_I32_SHL);
  lget(b, addr_loc); ld8(b, off + 1u); i32c(b, 16); op(b, OP_I32_SHL); op(b, OP_I32_OR);
  lget(b, addr_loc); ld8(b, off + 2u); i32c(b, 8); op(b, OP_I32_SHL); op(b, OP_I32_OR);
  lget(b, addr_loc); ld8(b, off + 3u); op(b, OP_I32_OR);
}

/* Store u32 val_loc big-endian to *(addr_loc + off .. +3). */
static void emit_be32_store(WfBuf *b, uint32_t addr_loc, uint32_t off, uint32_t val_loc) {
  lget(b, addr_loc); lget(b, val_loc); i32c(b, 24); op(b, OP_I32_SHR_U); st8(b, off);
  lget(b, addr_loc); lget(b, val_loc); i32c(b, 16); op(b, OP_I32_SHR_U); st8(b, off + 1u);
  lget(b, addr_loc); lget(b, val_loc); i32c(b, 8); op(b, OP_I32_SHR_U); st8(b, off + 2u);
  lget(b, addr_loc); lget(b, val_loc); st8(b, off + 3u);
}

static void emit_rotr(WfBuf *b, uint32_t val_loc, int32_t s) {
  lget(b, val_loc);
  i32c(b, s);
  op(b, OP_I32_ROTR);
}

/* Copy N bytes (dynamic local len_loc, may be 0) from src_arg to dst_arg. */
static void emit_copy_bytes_dyn(const WfCtx *c, WfArg dst, WfArg src, uint32_t len_loc, uint32_t idx_loc) {
  WfBuf *b = c->b;
  i32c(b, 0); lset(b, idx_loc);
  blk(b); lp(b);
  lget(b, idx_loc); lget(b, len_loc); op(b, OP_I32_GE_U); brif(b, 1);
  push_arg(c, dst); lget(b, idx_loc); op(b, OP_I32_ADD);
  push_arg(c, src); lget(b, idx_loc); op(b, OP_I32_ADD); ld8(b, 0);
  st8(b, 0);
  lget(b, idx_loc); i32c(b, 1); op(b, OP_I32_ADD); lset(b, idx_loc);
  br(b, 0);
  end(b); end(b);
}

/* Copy constant count > 0 bytes from src_arg to dst_arg. */
static void emit_copy_bytes_fix(const WfCtx *c, WfArg dst, WfArg src, int32_t count, uint32_t idx_loc) {
  WfBuf *b = c->b;
  i32c(b, 0); lset(b, idx_loc);
  lp(b);
  push_arg(c, dst); lget(b, idx_loc); op(b, OP_I32_ADD);
  push_arg(c, src); lget(b, idx_loc); op(b, OP_I32_ADD); ld8(b, 0);
  st8(b, 0);
  lget(b, idx_loc); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, idx_loc);
  i32c(b, count); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
}

/* --- Function 0: sha256_block(st, blk) -> () --- */

static void emit_sha256_block(const WfCtx *c) {
  WfBuf *b = c->b;
  enum {
    L_ST = 0, L_BLK = 1,
    L_I = 2, L_A = 3, L_B = 4, L_C = 5, L_D = 6, L_E = 7, L_F = 8, L_G = 9, L_H = 10,
    L_T1 = 11, L_T2 = 12, L_TMP = 13
  };
  uint32_t wbase = c->mbase + WF_OFF_SHA_W;
  uint32_t kbase = c->mbase + WF_OFF_SHA_K;
  put_locals(b, 12, 0);

  /* W[0..15] from big-endian blk. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  i32c(b, (int32_t)wbase); lget(b, L_I); op(b, OP_I32_ADD);
  lget(b, L_BLK); lget(b, L_I); op(b, OP_I32_ADD); lset(b, L_TMP);
  emit_be32_load(b, L_TMP, 0);
  st32(b, 0);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 64); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* W[16..63] schedule extension (L_I is byte offset 64..252 step 4). */
  i32c(b, 64); lset(b, L_I);
  lp(b);
  /* s0 = rotr(W[t-15], 7) ^ rotr(W[t-15], 18) ^ (W[t-15] >> 3) */
  i32c(b, (int32_t)(wbase - 60u)); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); lset(b, L_TMP);
  emit_rotr(b, L_TMP, 7); emit_rotr(b, L_TMP, 18); op(b, OP_I32_XOR);
  lget(b, L_TMP); i32c(b, 3); op(b, OP_I32_SHR_U); op(b, OP_I32_XOR);
  lset(b, L_T1);
  /* s1 = rotr(W[t-2], 17) ^ rotr(W[t-2], 19) ^ (W[t-2] >> 10) */
  i32c(b, (int32_t)(wbase - 8u)); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); lset(b, L_TMP);
  emit_rotr(b, L_TMP, 17); emit_rotr(b, L_TMP, 19); op(b, OP_I32_XOR);
  lget(b, L_TMP); i32c(b, 10); op(b, OP_I32_SHR_U); op(b, OP_I32_XOR);
  lset(b, L_T2);
  /* W[t] = s1 + W[t-7] + s0 + W[t-16] */
  i32c(b, (int32_t)wbase); lget(b, L_I); op(b, OP_I32_ADD);
  lget(b, L_T1); lget(b, L_T2); op(b, OP_I32_ADD);
  i32c(b, (int32_t)(wbase - 28u)); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); op(b, OP_I32_ADD);
  i32c(b, (int32_t)(wbase - 64u)); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); op(b, OP_I32_ADD);
  st32(b, 0);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 256); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Load working variables a..h from st. */
  for (uint32_t k = 0; k < 8u; k++) {
    lget(b, L_ST); ld32(b, k * 4u); lset(b, L_A + k);
  }

  /* 64 compression rounds (L_I is byte offset 0..252 step 4). */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  /* S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25) */
  emit_rotr(b, L_E, 6); emit_rotr(b, L_E, 11); op(b, OP_I32_XOR);
  emit_rotr(b, L_E, 25); op(b, OP_I32_XOR);
  /* ch = g ^ (e & (f ^ g)) */
  lget(b, L_G); lget(b, L_E); lget(b, L_F); lget(b, L_G); op(b, OP_I32_XOR);
  op(b, OP_I32_AND); op(b, OP_I32_XOR);
  op(b, OP_I32_ADD);
  lget(b, L_H); op(b, OP_I32_ADD);
  i32c(b, (int32_t)kbase); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); op(b, OP_I32_ADD);
  i32c(b, (int32_t)wbase); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); op(b, OP_I32_ADD);
  lset(b, L_T1);
  /* S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22) */
  emit_rotr(b, L_A, 2); emit_rotr(b, L_A, 13); op(b, OP_I32_XOR);
  emit_rotr(b, L_A, 22); op(b, OP_I32_XOR);
  /* maj = (a & b) ^ (a & c) ^ (b & c) */
  lget(b, L_A); lget(b, L_B); op(b, OP_I32_AND);
  lget(b, L_A); lget(b, L_C); op(b, OP_I32_AND); op(b, OP_I32_XOR);
  lget(b, L_B); lget(b, L_C); op(b, OP_I32_AND); op(b, OP_I32_XOR);
  op(b, OP_I32_ADD);
  lset(b, L_T2);
  /* Shift working vars. */
  lget(b, L_G); lset(b, L_H);
  lget(b, L_F); lset(b, L_G);
  lget(b, L_E); lset(b, L_F);
  lget(b, L_D); lget(b, L_T1); op(b, OP_I32_ADD); lset(b, L_E);
  lget(b, L_C); lset(b, L_D);
  lget(b, L_B); lset(b, L_C);
  lget(b, L_A); lset(b, L_B);
  lget(b, L_T1); lget(b, L_T2); op(b, OP_I32_ADD); lset(b, L_A);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 256); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Add working vars back to st. */
  for (uint32_t k = 0; k < 8u; k++) {
    lget(b, L_ST);
    lget(b, L_ST); ld32(b, k * 4u); lget(b, L_A + k); op(b, OP_I32_ADD);
    st32(b, k * 4u);
  }
  end(b);
}

/* --- Function 1: sha256(out, in, len) -> () --- */

static void emit_sha256(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_IN = 1, L_LEN = 2, L_I = 3, L_REM = 4, L_W = 5, L_TMP = 6 };
  uint32_t st = c->mbase + WF_OFF_SHA_ST;
  uint32_t h0 = c->mbase + WF_OFF_SHA_H0;
  uint32_t pad = c->mbase + WF_OFF_SHA_PAD;
  put_locals(b, 4, 0);

  /* Clamp len to WF_SHA_MAX. */
  lget(b, L_LEN); i32c(b, WF_SHA_MAX);
  lget(b, L_LEN); i32c(b, WF_SHA_MAX); op(b, OP_I32_LE_U); sel(b);
  lset(b, L_LEN);

  /* Init SHA_ST from H0. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  i32c(b, (int32_t)st); lget(b, L_I); op(b, OP_I32_ADD);
  i32c(b, (int32_t)h0); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0);
  st32(b, 0);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Compress full 64-byte blocks in place. */
  i32c(b, 0); lset(b, L_I);
  blk(b); lp(b);
  lget(b, L_I); i32c(b, 64); op(b, OP_I32_ADD); lget(b, L_LEN); op(b, OP_I32_GT_U); brif(b, 1);
  i32c(b, (int32_t)st);
  lget(b, L_IN); lget(b, L_I); op(b, OP_I32_ADD);
  wcall(c, WF_FN_SHA256_BLOCK);
  lget(b, L_I); i32c(b, 64); op(b, OP_I32_ADD); lset(b, L_I);
  br(b, 0);
  end(b); end(b);

  /* rem = len - i (0..63). */
  lget(b, L_LEN); lget(b, L_I); op(b, OP_I32_SUB); lset(b, L_REM);

  /* Zero 128-byte pad buffer. */
  i32c(b, 0); lset(b, L_W);
  lp(b);
  i32c(b, (int32_t)pad); lget(b, L_W); op(b, OP_I32_ADD); i32c(b, 0); st32(b, 0);
  lget(b, L_W); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_W);
  i32c(b, 128); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Copy rem tail bytes from in + i to pad. */
  lget(b, L_IN); lget(b, L_I); op(b, OP_I32_ADD); lset(b, L_TMP);
  emit_copy_bytes_dyn(c, AM(WF_OFF_SHA_PAD), AL(L_TMP), L_REM, L_W);

  /* Append 0x80 at pad + rem. */
  i32c(b, (int32_t)pad); lget(b, L_REM); op(b, OP_I32_ADD); i32c(b, 0x80); st8(b, 0);

  /* pad_end = rem >= 56 ? 128 : 64. */
  i32c(b, 128); i32c(b, 64);
  lget(b, L_REM); i32c(b, 56); op(b, OP_I32_GE_U); sel(b);
  lset(b, L_W);

  /* Write big-endian bit length (len << 3) at pad + pad_end - 4 (upper 4 bytes are 0). */
  lget(b, L_LEN); i32c(b, 3); op(b, OP_I32_SHL); lset(b, L_I);
  i32c(b, (int32_t)(pad - 4u)); lget(b, L_W); op(b, OP_I32_ADD); lset(b, L_TMP);
  emit_be32_store(b, L_TMP, 0, L_I);

  /* Compress pad block 0, and block 1 when pad_end == 128. */
  call2(c, WF_FN_SHA256_BLOCK, AM(WF_OFF_SHA_ST), AM(WF_OFF_SHA_PAD));
  lget(b, L_W); i32c(b, 128); op(b, OP_I32_EQ);
  if_v(b);
  call2(c, WF_FN_SHA256_BLOCK, AM(WF_OFF_SHA_ST), AM(WF_OFF_SHA_PAD + 64u));
  end(b);

  /* Write 8 state words big-endian to out. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  i32c(b, (int32_t)st); lget(b, L_I); op(b, OP_I32_ADD); ld32(b, 0); lset(b, L_W);
  lget(b, L_OUT); lget(b, L_I); op(b, OP_I32_ADD); lset(b, L_TMP);
  emit_be32_store(b, L_TMP, 0, L_W);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  end(b);
}

/* --- Function 2: xmd48(out, in, len, dst, dlen) -> () --- */

static void emit_xmd48(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_IN = 1, L_LEN = 2, L_DST = 3, L_DLEN = 4, L_I = 5, L_POS = 6 };
  uint32_t b0 = WF_OFF_XMD_SCR;
  uint32_t b1 = WF_OFF_XMD_SCR + 32u;
  uint32_t b2 = WF_OFF_XMD_SCR + 64u;
  uint32_t pre = WF_OFF_XMD_PRE;
  uint32_t pbase = c->mbase + pre;
  put_locals(b, 2, 0);

  /* Clamp len <= WF_XMD_IN_MAX and dlen <= WF_DST_MAX. */
  lget(b, L_LEN); i32c(b, WF_XMD_IN_MAX);
  lget(b, L_LEN); i32c(b, WF_XMD_IN_MAX); op(b, OP_I32_LE_U); sel(b);
  lset(b, L_LEN);
  lget(b, L_DLEN); i32c(b, WF_DST_MAX);
  lget(b, L_DLEN); i32c(b, WF_DST_MAX); op(b, OP_I32_LE_U); sel(b);
  lset(b, L_DLEN);

  /* b0 preimage: Z_pad(64) || in(len) || 0x00 || 0x30 || 0x00 || dst(dlen) || dlen. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  i32c(b, (int32_t)pbase); lget(b, L_I); op(b, OP_I32_ADD); i32c(b, 0); st32(b, 0);
  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 64); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  emit_copy_bytes_dyn(c, AM(pre + 64u), AL(L_IN), L_LEN, L_I);
  i32c(b, (int32_t)(pbase + 64u)); lget(b, L_LEN); op(b, OP_I32_ADD); lset(b, L_POS);
  lget(b, L_POS); i32c(b, 0); st8(b, 0);
  lget(b, L_POS); i32c(b, 48); st8(b, 1);
  lget(b, L_POS); i32c(b, 0); st8(b, 2);
  lget(b, L_POS); i32c(b, 3); op(b, OP_I32_ADD); lset(b, L_POS);
  emit_copy_bytes_dyn(c, AL(L_POS), AL(L_DST), L_DLEN, L_I);
  lget(b, L_POS); lget(b, L_DLEN); op(b, OP_I32_ADD); lget(b, L_DLEN); st8(b, 0);

  /* sha256(b0, pre, 68 + len + dlen). */
  push_arg(c, AM(b0));
  push_arg(c, AM(pre));
  i32c(b, 68); lget(b, L_LEN); op(b, OP_I32_ADD); lget(b, L_DLEN); op(b, OP_I32_ADD);
  wcall(c, WF_FN_SHA256);

  /* b1 preimage: b0(32) || 0x01 || dst(dlen) || dlen. */
  emit_copy_bytes_fix(c, AM(pre), AM(b0), 32, L_I);
  i32c(b, (int32_t)(pbase + 32u)); i32c(b, 1); st8(b, 0);
  emit_copy_bytes_dyn(c, AM(pre + 33u), AL(L_DST), L_DLEN, L_I);
  i32c(b, (int32_t)(pbase + 33u)); lget(b, L_DLEN); op(b, OP_I32_ADD); lget(b, L_DLEN); st8(b, 0);

  push_arg(c, AM(b1));
  push_arg(c, AM(pre));
  i32c(b, 34); lget(b, L_DLEN); op(b, OP_I32_ADD);
  wcall(c, WF_FN_SHA256);

  /* b2 preimage: (b0 ^ b1)(32) || 0x02 || dst(dlen) || dlen. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  i32c(b, (int32_t)pbase); lget(b, L_I); op(b, OP_I32_ADD);
  i32c(b, (int32_t)(c->mbase + b0)); lget(b, L_I); op(b, OP_I32_ADD); ld8(b, 0);
  i32c(b, (int32_t)(c->mbase + b1)); lget(b, L_I); op(b, OP_I32_ADD); ld8(b, 0);
  op(b, OP_I32_XOR);
  st8(b, 0);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  i32c(b, (int32_t)(pbase + 32u)); i32c(b, 2); st8(b, 0);
  /* dst || dlen at pre + 33 is still intact from b1. */

  push_arg(c, AM(b2));
  push_arg(c, AM(pre));
  i32c(b, 34); lget(b, L_DLEN); op(b, OP_I32_ADD);
  wcall(c, WF_FN_SHA256);

  /* out = b1[0..31] || b2[0..15]. */
  emit_copy_bytes_fix(c, AL(L_OUT), AM(b1), 32, L_I);
  emit_copy_bytes_fix(c, ALO(L_OUT, 32u), AM(b2), 16, L_I);
  end(b);
}

/* --- Function 3: fe_mul(out, a, b, mod) -> () (CIOS Montgomery) --- */

static void emit_fe_mul(const WfCtx *c) {
  WfBuf *b = c->b;
  enum {
    L_OUT = 0, L_A = 1, L_B = 2, L_MOD = 3,
    L_I = 4, L_J = 5, L_SUB = 6,
    L_C = 7, L_AI = 8, L_U = 9, L_S = 10, L_MINV = 11
  };
  uint32_t tbase = c->mbase + WF_OFF_FE_CIOS_T;
  put_locals(b, 3, 5);

  /* Zero t[0..9]. */
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); i32c(b, 0); st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 40); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* minv = -m[0]^-1 mod 2^32. */
  lget(b, L_MOD); ld64u32(b, WF_MOD_OFF_MINV); lset(b, L_MINV);

  /* Outer loop i = 0..28 step 4. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  lget(b, L_A); lget(b, L_I); op(b, OP_I32_ADD); ld64u32(b, 0); lset(b, L_AI);
  i64c(b, 0); lset(b, L_C);

  /* t += ai * b. */
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_AI); lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_MUL);
  op(b, OP_I64_ADD);
  lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); lget(b, L_S); st64u32(b, 0);
  lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Propagate carry to t[8], t[9]. */
  i32c(b, (int32_t)(tbase + 32u)); ld64u32(b, 0); lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)(tbase + 32u)); lget(b, L_S); st64u32(b, 0);
  i32c(b, (int32_t)(tbase + 36u)); lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); st64u32(b, 0);

  /* u = (t[0] * minv) & 0xffffffff; c = (t[0] + u * m[0]) >> 32. */
  i32c(b, (int32_t)tbase); ld64u32(b, 0); lget(b, L_MINV); op(b, OP_I64_MUL);
  i64c(b, 0xFFFFFFFFLL); op(b, OP_I64_AND); lset(b, L_U);
  i32c(b, (int32_t)tbase); ld64u32(b, 0);
  lget(b, L_U); lget(b, L_MOD); ld64u32(b, 0); op(b, OP_I64_MUL); op(b, OP_I64_ADD);
  i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);

  /* t = (t + u * m) >> 32 for j = 1..7 (byte offset 4..28). */
  i32c(b, 4); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_U); lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_MUL);
  op(b, OP_I64_ADD);
  lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)tbase); lget(b, L_J); i32c(b, 4); op(b, OP_I32_SUB); op(b, OP_I32_ADD);
  lget(b, L_S); st64u32(b, 0);
  lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Shift t[8] -> t[7], t[9] -> t[8], t[9] = 0. */
  i32c(b, (int32_t)(tbase + 32u)); ld64u32(b, 0); lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)(tbase + 28u)); lget(b, L_S); st64u32(b, 0);
  lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);
  i32c(b, (int32_t)(tbase + 36u)); ld64u32(b, 0); lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)(tbase + 32u)); lget(b, L_S); st64u32(b, 0);
  i32c(b, (int32_t)(tbase + 36u)); i32c(b, 0); st32(b, 0);

  lget(b, L_I); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Pass 1: check borrow of t[0..8] - m[0..7]. */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  i32c(b, (int32_t)(tbase + 32u)); ld64u32(b, 0); lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); op(b, OP_I32_WRAP_I64); op(b, OP_I32_EQZ);
  lset(b, L_SUB);

  /* Pass 2: conditional subtract into out. */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); lset(b, L_AI);
  lget(b, L_AI); lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB); lset(b, L_S);
  lget(b, L_S); i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_S); lget(b, L_AI); lget(b, L_SUB); sel(b);
  st64u32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
}

/* --- Function 4: fe_add(out, a, b, mod) -> () --- */

static void emit_fe_add(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_MOD = 3, L_J = 4, L_SUB = 5, L_C = 6, L_TOP = 7, L_AI = 8, L_S = 9 };
  uint32_t tbase = c->mbase + WF_OFF_FE_AS_TMP;
  put_locals(b, 2, 4);

  /* t = a + b, top = final carry (0 or 1). */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_ADD);
  lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); lget(b, L_S); st64u32(b, 0);
  lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_C); lset(b, L_TOP);

  /* Pass 1: borrow of (top, t) - m. */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_TOP); lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); op(b, OP_I32_WRAP_I64); op(b, OP_I32_EQZ);
  lset(b, L_SUB);

  /* Pass 2: conditional subtract into out. */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); lset(b, L_AI);
  lget(b, L_AI); lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB); lset(b, L_S);
  lget(b, L_S); i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_S); lget(b, L_AI); lget(b, L_SUB); sel(b);
  st64u32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
}

/* --- Function 5: fe_sub(out, a, b, mod) -> () --- */

static void emit_fe_sub(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_MOD = 3, L_J = 4, L_ADD = 5, L_C = 6, L_AI = 7, L_S = 8 };
  uint32_t tbase = c->mbase + WF_OFF_FE_AS_TMP;
  put_locals(b, 2, 3);

  /* t = a - b, do_add = final borrow (0 or 1). */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB); lset(b, L_S);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); lget(b, L_S); st64u32(b, 0);
  lget(b, L_S); i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_C); op(b, OP_I32_WRAP_I64); lset(b, L_ADD);

  /* Conditional add of m into out. */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)tbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); lset(b, L_AI);
  lget(b, L_AI); lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_ADD);
  lget(b, L_C); op(b, OP_I64_ADD); lset(b, L_S);
  lget(b, L_S); i64c(b, 32); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_S); lget(b, L_AI); lget(b, L_ADD); sel(b);
  st64u32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
}

/* --- Function 6: fe_copy(out, a) -> () --- */

static void emit_fe_copy(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_J = 2 };
  put_locals(b, 1, 0);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
}

/* --- Function 7: fe_select(out, a, b, cond) -> () (cond ? a : b) --- */

static void emit_fe_select(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_COND = 3, L_J = 4 };
  put_locals(b, 1, 0);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  lget(b, L_COND); sel(b);
  st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
}

/* --- Function 8: fe_is_zero(a) -> i32 --- */

static void emit_fe_is_zero(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_A = 0, L_J = 1, L_ACC = 2 };
  put_locals(b, 2, 0);
  i32c(b, 0); lset(b, L_ACC);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_ACC);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  op(b, OP_I32_OR); lset(b, L_ACC);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_ACC); op(b, OP_I32_EQZ);
  end(b);
}

/* --- Function 9: fe_eq(a, b) -> i32 --- */

static void emit_fe_eq(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_A = 0, L_B = 1, L_J = 2, L_ACC = 3 };
  put_locals(b, 2, 0);
  i32c(b, 0); lset(b, L_ACC);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_ACC);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0);
  op(b, OP_I32_XOR);
  op(b, OP_I32_OR); lset(b, L_ACC);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_ACC); op(b, OP_I32_EQZ);
  end(b);
}

/* --- Function 10: fe_pow(out, a, e, mod) -> () --- */

static void emit_fe_pow(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_E = 2, L_MOD = 3, L_I = 4, L_BIT = 5 };
  uint32_t acc = WF_OFF_FE_POW;
  uint32_t tmp = WF_OFF_FE_POW + 32u;
  put_locals(b, 2, 0);

  call2(c, WF_FN_FE_COPY, AM(acc), ALO(L_MOD, WF_MOD_OFF_ONE));

  /* 256 fixed steps, bit i from 255 down to 0. */
  i32c(b, 256); lset(b, L_I);
  lp(b);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_SUB); lset(b, L_I);
  call4(c, WF_FN_FE_MUL, AM(acc), AM(acc), AM(acc), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(tmp), AM(acc), AL(L_A), AL(L_MOD));
  /* bit = (e[i >> 5] >> (i & 31)) & 1 */
  lget(b, L_E); lget(b, L_I); i32c(b, 5); op(b, OP_I32_SHR_U); i32c(b, 2); op(b, OP_I32_SHL);
  op(b, OP_I32_ADD); ld32(b, 0);
  lget(b, L_I); i32c(b, 31); op(b, OP_I32_AND); op(b, OP_I32_SHR_U);
  i32c(b, 1); op(b, OP_I32_AND); lset(b, L_BIT);
  call4(c, WF_FN_FE_SELECT, AM(acc), AM(tmp), AM(acc), AL(L_BIT));
  lget(b, L_I); brif(b, 0);
  end(b);

  call2(c, WF_FN_FE_COPY, AL(L_OUT), AM(acc));
  end(b);
}

/* --- Function 11: fe_from_bytes(out, in32, mod) -> i32 --- */

static void emit_fe_from_bytes(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_IN = 1, L_MOD = 2 };
  put_locals(b, 0, 0);
  call3(c, WF_FN_BYTES_TO_LIMBS, AM(WF_OFF_FE_FB_TMP), AL(L_IN), AL(L_MOD));
  op(b, OP_I32_EQZ);
  if_v(b);
  i32c(b, 0); ret(b);
  end(b);
  call4(c, WF_FN_FE_MUL, AL(L_OUT), AM(WF_OFF_FE_FB_TMP), ALO(L_MOD, WF_MOD_OFF_R2), AL(L_MOD));
  i32c(b, 1);
  end(b);
}

/* --- Function 12: fe_to_plain(out, a, mod) -> () --- */

static void emit_fe_to_plain(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_MOD = 2 };
  put_locals(b, 0, 0);
  call4(c, WF_FN_FE_MUL, AL(L_OUT), AL(L_A), AM(WF_OFF_PLAIN_ONE), AL(L_MOD));
  end(b);
}

/* --- Function 13: bytes_to_limbs(out, in32, mod) -> i32 --- */

static void emit_bytes_to_limbs(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_IN = 1, L_MOD = 2, L_J = 3, L_PTR = 4, L_C = 5 };
  put_locals(b, 2, 1);

  /* Limb j (byte offset j = 0..28 step 4) comes from in32 + (28 - j) big-endian. */
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_IN); i32c(b, 28); lget(b, L_J); op(b, OP_I32_SUB); op(b, OP_I32_ADD); lset(b, L_PTR);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD);
  emit_be32_load(b, L_PTR, 0);
  st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Return 1 iff out < mod (borrow out of out - mod is 1). */
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_C); op(b, OP_I32_WRAP_I64);
  end(b);
}

/* --- Function 14: sc_from_wide(out, in48, mod) -> () --- */

static void emit_sc_from_wide(const WfCtx *c) {
  WfBuf *b = c->b;
  enum {
    L_OUT = 0, L_IN = 1, L_MOD = 2,
    L_J = 3, L_K = 4, L_PTR = 5, L_SUB = 6,
    L_C = 7, L_AI = 8, L_S = 9
  };
  uint32_t hi = WF_OFF_SC_WIDE;
  uint32_t lo = WF_OFF_SC_WIDE + 32u;
  uint32_t t0 = WF_OFF_SC_WIDE + 64u;
  uint32_t t1 = WF_OFF_SC_WIDE + 96u;
  uint32_t hbase = c->mbase + hi;
  uint32_t lbase = c->mbase + lo;
  put_locals(b, 4, 3);

  /* hi[0..3] from in48[0..15] big-endian; hi[4..7] = 0. */
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_IN); i32c(b, 12); lget(b, L_J); op(b, OP_I32_SUB); op(b, OP_I32_ADD); lset(b, L_PTR);
  i32c(b, (int32_t)hbase); lget(b, L_J); op(b, OP_I32_ADD);
  emit_be32_load(b, L_PTR, 0);
  st32(b, 0);
  i32c(b, (int32_t)(hbase + 16u)); lget(b, L_J); op(b, OP_I32_ADD); i32c(b, 0); st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 16); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* lo[0..7] from in48[16..47] big-endian. */
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_IN); i32c(b, 44); lget(b, L_J); op(b, OP_I32_SUB); op(b, OP_I32_ADD); lset(b, L_PTR);
  i32c(b, (int32_t)lbase); lget(b, L_J); op(b, OP_I32_ADD);
  emit_be32_load(b, L_PTR, 0);
  st32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* 6 fixed conditional subtractions of mod so lo < m (works for secp256k1 & BN254). */
  i32c(b, 0); lset(b, L_K);
  lp(b);
  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)lbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB);
  i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  lget(b, L_C); op(b, OP_I32_WRAP_I64); op(b, OP_I32_EQZ); lset(b, L_SUB);

  i64c(b, 0); lset(b, L_C);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  i32c(b, (int32_t)lbase); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); lset(b, L_AI);
  lget(b, L_AI); lget(b, L_MOD); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0); op(b, OP_I64_SUB);
  lget(b, L_C); op(b, OP_I64_SUB); lset(b, L_S);
  lget(b, L_S); i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_C);
  i32c(b, (int32_t)lbase); lget(b, L_J); op(b, OP_I32_ADD);
  lget(b, L_S); lget(b, L_AI); lget(b, L_SUB); sel(b);
  st64u32(b, 0);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  lget(b, L_K); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_K);
  i32c(b, 6); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* out = fe_mul(hi, r3) + fe_mul(lo, r2) = (hi*2^256 + lo) * R mod m. */
  call4(c, WF_FN_FE_MUL, AM(t0), AM(hi), ALO(L_MOD, WF_MOD_OFF_R3), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(t1), AM(lo), ALO(L_MOD, WF_MOD_OFF_R2), AL(L_MOD));
  call4(c, WF_FN_FE_ADD, AL(L_OUT), AM(t0), AM(t1), AL(L_MOD));
  end(b);
}

/* --- Function 15: secp_decompress(out, in33, mod) -> i32 --- */

static void emit_secp_decompress(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_IN = 1, L_MOD = 2, L_PFX = 3, L_ODD = 4 };
  uint32_t s0 = WF_OFF_SECP_DEC;
  uint32_t s1 = WF_OFF_SECP_DEC + 32u;
  uint32_t s2 = WF_OFF_SECP_DEC + 64u;
  uint32_t s3 = WF_OFF_SECP_DEC + 96u;
  put_locals(b, 2, 0);

  /* Check prefix is 0x02 or 0x03. */
  lget(b, L_IN); ld8(b, 0); lset(b, L_PFX);
  lget(b, L_PFX); i32c(b, 2); op(b, OP_I32_NE);
  lget(b, L_PFX); i32c(b, 3); op(b, OP_I32_NE);
  op(b, OP_I32_AND);
  if_v(b);
  i32c(b, 0); ret(b);
  end(b);
  lget(b, L_PFX); i32c(b, 1); op(b, OP_I32_AND); lset(b, L_ODD);

  /* Decode x < p into s0 (Montgomery). */
  call3(c, WF_FN_FE_FROM_BYTES, AM(s0), ALO(L_IN, 1u), AL(L_MOD));
  op(b, OP_I32_EQZ);
  if_v(b);
  i32c(b, 0); ret(b);
  end(b);

  /* s1 = x^3 + b. */
  call4(c, WF_FN_FE_MUL, AM(s1), AM(s0), AM(s0), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(s1), AM(s1), AM(s0), AL(L_MOD));
  call4(c, WF_FN_FE_ADD, AM(s1), AM(s1), AM(WF_OFF_CURVE_B), AL(L_MOD));

  /* s2 = rhs^((p + 1) / 4); verify s2^2 == rhs. */
  call4(c, WF_FN_FE_POW, AM(s2), AM(s1), AM(WF_OFF_EXP_SQRT), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(s3), AM(s2), AM(s2), AL(L_MOD));
  call2(c, WF_FN_FE_EQ, AM(s3), AM(s1));
  op(b, OP_I32_EQZ);
  if_v(b);
  i32c(b, 0); ret(b);
  end(b);

  /* Match parity of plain y against prefix bit. */
  call3(c, WF_FN_FE_TO_PLAIN, AM(s3), AM(s2), AL(L_MOD));
  i32c(b, (int32_t)(c->mbase + s3)); ld32(b, 0); i32c(b, 1); op(b, OP_I32_AND);
  lget(b, L_ODD); op(b, OP_I32_NE);
  if_v(b);
  call4(c, WF_FN_FE_SUB, AM(s2), AM(WF_OFF_ZERO), AM(s2), AL(L_MOD));
  end(b);

  /* Jacobian (X = s0, Y = s2, Z = one). */
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), AM(s0));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), AM(s2));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), ALO(L_MOD, WF_MOD_OFF_ONE));
  i32c(b, 1);
  end(b);
}

/* --- Function 16: secp_double(out, a, mod) -> () (dbl-2009-l, a = 0) --- */

static void emit_secp_double(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_MOD = 2 };
  uint32_t d0 = WF_OFF_SECP_DBL;
  uint32_t d1 = WF_OFF_SECP_DBL + 32u;
  uint32_t d2 = WF_OFF_SECP_DBL + 64u;
  uint32_t d3 = WF_OFF_SECP_DBL + 96u;
  uint32_t d4 = WF_OFF_SECP_DBL + 128u;
  uint32_t d5 = WF_OFF_SECP_DBL + 160u;
  put_locals(b, 0, 0);

  call4(c, WF_FN_FE_MUL, AM(d0), ALO(L_A, 0u), ALO(L_A, 0u), AL(L_MOD));   /* A = X1^2 */
  call4(c, WF_FN_FE_MUL, AM(d1), ALO(L_A, 32u), ALO(L_A, 32u), AL(L_MOD)); /* B = Y1^2 */
  call4(c, WF_FN_FE_MUL, AM(d2), AM(d1), AM(d1), AL(L_MOD));               /* C = B^2 */
  call4(c, WF_FN_FE_ADD, AM(d3), ALO(L_A, 0u), AM(d1), AL(L_MOD));         /* X1 + B */
  call4(c, WF_FN_FE_MUL, AM(d3), AM(d3), AM(d3), AL(L_MOD));               /* (X1 + B)^2 */
  call4(c, WF_FN_FE_SUB, AM(d3), AM(d3), AM(d0), AL(L_MOD));               /* - A */
  call4(c, WF_FN_FE_SUB, AM(d3), AM(d3), AM(d2), AL(L_MOD));               /* - C */
  call4(c, WF_FN_FE_ADD, AM(d3), AM(d3), AM(d3), AL(L_MOD));               /* D = 4*X1*B */
  call4(c, WF_FN_FE_ADD, AM(d4), AM(d0), AM(d0), AL(L_MOD));               /* 2*A */
  call4(c, WF_FN_FE_ADD, AM(d4), AM(d4), AM(d0), AL(L_MOD));               /* E = 3*A */
  call4(c, WF_FN_FE_MUL, AM(d5), AM(d4), AM(d4), AL(L_MOD));               /* F = E^2 */
  call4(c, WF_FN_FE_ADD, AM(d0), AM(d3), AM(d3), AL(L_MOD));               /* 2*D */
  call4(c, WF_FN_FE_SUB, AM(d5), AM(d5), AM(d0), AL(L_MOD));               /* X3 = F - 2*D */
  call4(c, WF_FN_FE_SUB, AM(d3), AM(d3), AM(d5), AL(L_MOD));               /* D - X3 */
  call4(c, WF_FN_FE_MUL, AM(d3), AM(d4), AM(d3), AL(L_MOD));               /* E*(D - X3) */
  call4(c, WF_FN_FE_ADD, AM(d2), AM(d2), AM(d2), AL(L_MOD));               /* 2*C */
  call4(c, WF_FN_FE_ADD, AM(d2), AM(d2), AM(d2), AL(L_MOD));               /* 4*C */
  call4(c, WF_FN_FE_ADD, AM(d2), AM(d2), AM(d2), AL(L_MOD));               /* 8*C */
  call4(c, WF_FN_FE_SUB, AM(d3), AM(d3), AM(d2), AL(L_MOD));               /* Y3 = E*(D-X3) - 8*C */
  call4(c, WF_FN_FE_MUL, AM(d0), ALO(L_A, 32u), ALO(L_A, 64u), AL(L_MOD)); /* Y1*Z1 */
  call4(c, WF_FN_FE_ADD, AM(d0), AM(d0), AM(d0), AL(L_MOD));               /* Z3 = 2*Y1*Z1 */

  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), AM(d5));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), AM(d3));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), AM(d0));
  end(b);
}

/* --- Function 17: secp_add(out, a, b, mod) -> () (add-2007-bl) --- */

static void emit_secp_add(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_MOD = 3 };
  uint32_t a0 = WF_OFF_SECP_ADD;
  uint32_t a1 = WF_OFF_SECP_ADD + 32u;
  uint32_t a2 = WF_OFF_SECP_ADD + 64u;
  uint32_t a3 = WF_OFF_SECP_ADD + 96u;
  uint32_t a4 = WF_OFF_SECP_ADD + 128u;
  uint32_t a5 = WF_OFF_SECP_ADD + 160u;
  uint32_t a6 = WF_OFF_SECP_ADD + 192u;
  uint32_t a7 = WF_OFF_SECP_ADD + 224u;
  put_locals(b, 0, 0);

  /* If a is identity (Z1 == 0), return b. */
  call1(c, WF_FN_FE_IS_ZERO, ALO(L_A, 64u));
  if_v(b);
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), ALO(L_B, 0u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), ALO(L_B, 32u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), ALO(L_B, 64u));
  ret(b);
  end(b);

  /* If b is identity (Z2 == 0), return a. */
  call1(c, WF_FN_FE_IS_ZERO, ALO(L_B, 64u));
  if_v(b);
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), ALO(L_A, 0u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), ALO(L_A, 32u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), ALO(L_A, 64u));
  ret(b);
  end(b);

  call4(c, WF_FN_FE_MUL, AM(a0), ALO(L_A, 64u), ALO(L_A, 64u), AL(L_MOD)); /* Z1Z1 */
  call4(c, WF_FN_FE_MUL, AM(a1), ALO(L_B, 64u), ALO(L_B, 64u), AL(L_MOD)); /* Z2Z2 */
  call4(c, WF_FN_FE_MUL, AM(a2), ALO(L_A, 0u), AM(a1), AL(L_MOD));         /* U1 = X1*Z2Z2 */
  call4(c, WF_FN_FE_MUL, AM(a3), ALO(L_B, 0u), AM(a0), AL(L_MOD));         /* U2 = X2*Z1Z1 */
  call4(c, WF_FN_FE_MUL, AM(a4), ALO(L_A, 32u), ALO(L_B, 64u), AL(L_MOD)); /* Y1*Z2 */
  call4(c, WF_FN_FE_MUL, AM(a4), AM(a4), AM(a1), AL(L_MOD));               /* S1 = Y1*Z2^3 */
  call4(c, WF_FN_FE_MUL, AM(a5), ALO(L_B, 32u), ALO(L_A, 64u), AL(L_MOD)); /* Y2*Z1 */
  call4(c, WF_FN_FE_MUL, AM(a5), AM(a5), AM(a0), AL(L_MOD));               /* S2 = Y2*Z1^3 */
  call4(c, WF_FN_FE_SUB, AM(a6), AM(a3), AM(a2), AL(L_MOD));               /* H = U2 - U1 */
  call4(c, WF_FN_FE_SUB, AM(a7), AM(a5), AM(a4), AL(L_MOD));               /* S2 - S1 */

  /* H == 0: either a == b (double) or a == -b (identity). */
  call1(c, WF_FN_FE_IS_ZERO, AM(a6));
  if_v(b);
  call1(c, WF_FN_FE_IS_ZERO, AM(a7));
  if_v(b);
  call3(c, WF_FN_SECP_DOUBLE, AL(L_OUT), AL(L_A), AL(L_MOD));
  els(b);
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), AM(WF_OFF_ZERO));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), AM(WF_OFF_ZERO));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), AM(WF_OFF_ZERO));
  end(b);
  ret(b);
  end(b);

  /* Z3 = ((Z1 + Z2)^2 - Z1Z1 - Z2Z2) * H (stored in a3; a and b no longer needed after). */
  call4(c, WF_FN_FE_ADD, AM(a3), ALO(L_A, 64u), ALO(L_B, 64u), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(a3), AM(a3), AM(a3), AL(L_MOD));
  call4(c, WF_FN_FE_SUB, AM(a3), AM(a3), AM(a0), AL(L_MOD));
  call4(c, WF_FN_FE_SUB, AM(a3), AM(a3), AM(a1), AL(L_MOD));
  call4(c, WF_FN_FE_MUL, AM(a3), AM(a3), AM(a6), AL(L_MOD));               /* Z3 */

  call4(c, WF_FN_FE_ADD, AM(a0), AM(a6), AM(a6), AL(L_MOD));               /* 2*H */
  call4(c, WF_FN_FE_MUL, AM(a0), AM(a0), AM(a0), AL(L_MOD));               /* I = (2*H)^2 */
  call4(c, WF_FN_FE_MUL, AM(a1), AM(a6), AM(a0), AL(L_MOD));               /* J = H*I */
  call4(c, WF_FN_FE_ADD, AM(a7), AM(a7), AM(a7), AL(L_MOD));               /* r = 2*(S2 - S1) */
  call4(c, WF_FN_FE_MUL, AM(a2), AM(a2), AM(a0), AL(L_MOD));               /* V = U1*I */
  call4(c, WF_FN_FE_MUL, AM(a5), AM(a7), AM(a7), AL(L_MOD));               /* r^2 */
  call4(c, WF_FN_FE_SUB, AM(a5), AM(a5), AM(a1), AL(L_MOD));               /* r^2 - J */
  call4(c, WF_FN_FE_ADD, AM(a0), AM(a2), AM(a2), AL(L_MOD));               /* 2*V */
  call4(c, WF_FN_FE_SUB, AM(a5), AM(a5), AM(a0), AL(L_MOD));               /* X3 = r^2 - J - 2*V */
  call4(c, WF_FN_FE_SUB, AM(a6), AM(a2), AM(a5), AL(L_MOD));               /* V - X3 */
  call4(c, WF_FN_FE_MUL, AM(a6), AM(a7), AM(a6), AL(L_MOD));               /* r*(V - X3) */
  call4(c, WF_FN_FE_MUL, AM(a0), AM(a4), AM(a1), AL(L_MOD));               /* S1*J */
  call4(c, WF_FN_FE_ADD, AM(a0), AM(a0), AM(a0), AL(L_MOD));               /* 2*S1*J */
  call4(c, WF_FN_FE_SUB, AM(a6), AM(a6), AM(a0), AL(L_MOD));               /* Y3 */

  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), AM(a5));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), AM(a6));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), AM(a3));
  end(b);
}

/* --- Function 18: secp_mul(out, p, k, mod) -> () --- */

static void emit_secp_mul(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_P = 1, L_K = 2, L_MOD = 3, L_I = 4, L_BIT = 5 };
  uint32_t acc = WF_OFF_SECP_MUL;
  uint32_t tmp = WF_OFF_SECP_MUL + 96u;
  put_locals(b, 2, 0);

  /* acc = identity (0, 0, 0). */
  call2(c, WF_FN_FE_COPY, AM(acc + 0u), AM(WF_OFF_ZERO));
  call2(c, WF_FN_FE_COPY, AM(acc + 32u), AM(WF_OFF_ZERO));
  call2(c, WF_FN_FE_COPY, AM(acc + 64u), AM(WF_OFF_ZERO));

  /* 256 fixed double-and-add steps, bit i from 255 down to 0. */
  i32c(b, 256); lset(b, L_I);
  lp(b);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_SUB); lset(b, L_I);
  call3(c, WF_FN_SECP_DOUBLE, AM(acc), AM(acc), AL(L_MOD));
  call4(c, WF_FN_SECP_ADD, AM(tmp), AM(acc), AL(L_P), AL(L_MOD));
  lget(b, L_K); lget(b, L_I); i32c(b, 5); op(b, OP_I32_SHR_U); i32c(b, 2); op(b, OP_I32_SHL);
  op(b, OP_I32_ADD); ld32(b, 0);
  lget(b, L_I); i32c(b, 31); op(b, OP_I32_AND); op(b, OP_I32_SHR_U);
  i32c(b, 1); op(b, OP_I32_AND); lset(b, L_BIT);
  call4(c, WF_FN_FE_SELECT, AM(acc + 0u), AM(tmp + 0u), AM(acc + 0u), AL(L_BIT));
  call4(c, WF_FN_FE_SELECT, AM(acc + 32u), AM(tmp + 32u), AM(acc + 32u), AL(L_BIT));
  call4(c, WF_FN_FE_SELECT, AM(acc + 64u), AM(tmp + 64u), AM(acc + 64u), AL(L_BIT));
  lget(b, L_I); brif(b, 0);
  end(b);

  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 0u), AM(acc + 0u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 32u), AM(acc + 32u));
  call2(c, WF_FN_FE_COPY, ALO(L_OUT, 64u), AM(acc + 64u));
  end(b);
}

/* --- Function 19: secp_eq(a, b, mod) -> i32 --- */

static void emit_secp_eq(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_A = 0, L_B = 1, L_MOD = 2, L_ZA = 3, L_ZB = 4, L_EQX = 5 };
  uint32_t e0 = WF_OFF_SECP_EQ;
  uint32_t e1 = WF_OFF_SECP_EQ + 32u;
  uint32_t e2 = WF_OFF_SECP_EQ + 64u;
  uint32_t e3 = WF_OFF_SECP_EQ + 96u;
  put_locals(b, 3, 0);

  call1(c, WF_FN_FE_IS_ZERO, ALO(L_A, 64u)); lset(b, L_ZA);
  call1(c, WF_FN_FE_IS_ZERO, ALO(L_B, 64u)); lset(b, L_ZB);
  lget(b, L_ZA); lget(b, L_ZB); op(b, OP_I32_OR);
  if_v(b);
  lget(b, L_ZA); lget(b, L_ZB); op(b, OP_I32_EQ); ret(b);
  end(b);

  call4(c, WF_FN_FE_MUL, AM(e0), ALO(L_B, 64u), ALO(L_B, 64u), AL(L_MOD)); /* Z2^2 */
  call4(c, WF_FN_FE_MUL, AM(e1), ALO(L_A, 64u), ALO(L_A, 64u), AL(L_MOD)); /* Z1^2 */
  call4(c, WF_FN_FE_MUL, AM(e2), ALO(L_A, 0u), AM(e0), AL(L_MOD));         /* X1*Z2^2 */
  call4(c, WF_FN_FE_MUL, AM(e3), ALO(L_B, 0u), AM(e1), AL(L_MOD));         /* X2*Z1^2 */
  call2(c, WF_FN_FE_EQ, AM(e2), AM(e3)); lset(b, L_EQX);

  call4(c, WF_FN_FE_MUL, AM(e0), AM(e0), ALO(L_B, 64u), AL(L_MOD));        /* Z2^3 */
  call4(c, WF_FN_FE_MUL, AM(e1), AM(e1), ALO(L_A, 64u), AL(L_MOD));        /* Z1^3 */
  call4(c, WF_FN_FE_MUL, AM(e2), ALO(L_A, 32u), AM(e0), AL(L_MOD));        /* Y1*Z2^3 */
  call4(c, WF_FN_FE_MUL, AM(e3), ALO(L_B, 32u), AM(e1), AL(L_MOD));        /* Y2*Z1^3 */
  call2(c, WF_FN_FE_EQ, AM(e2), AM(e3));
  lget(b, L_EQX); op(b, OP_I32_AND);
  end(b);
}

/* --- Function 20: frost_verify(pk, msg, len, sig) -> i32 --- */

static void emit_frost_verify(const WfCtx *c) {
  WfBuf *b = c->b;
  enum { L_PK = 0, L_MSG = 1, L_LEN = 2, L_SIG = 3, L_I = 4 };
  uint32_t pt_pk = WF_OFF_FV_PTS;
  uint32_t pt_r = WF_OFF_FV_PTS + 96u;
  uint32_t pt_lhs = WF_OFF_FV_PTS + 192u;
  uint32_t pt_cpk = WF_OFF_FV_PTS + 288u;
  uint32_t pt_rhs = WF_OFF_FV_PTS + 384u;
  uint32_t sc_z = WF_OFF_FV_SCAL;
  uint32_t sc_c = WF_OFF_FV_SCAL + 32u;
  uint32_t sc_cp = WF_OFF_FV_SCAL + 64u;
  uint32_t out48 = WF_OFF_FV_SCAL + 96u;
  uint32_t xin = WF_OFF_FV_XMD_IN;
  put_locals(b, 1, 0);

  /* 1. Refuse len > WF_MSG_MAX (return 0, no truncation). 66 + WF_MSG_MAX
     <= WF_XMD_IN_MAX, so the xmd48 and sha256 clamps never fire here. */
  lget(b, L_LEN); i32c(b, WF_MSG_MAX); op(b, OP_I32_GT_U);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 2. PK = secp_decompress(pk). */
  call3(c, WF_FN_SECP_DECOMPRESS, AM(pt_pk), AL(L_PK), AM(WF_OFF_MOD_FP));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 3. R = secp_decompress(sig). */
  call3(c, WF_FN_SECP_DECOMPRESS, AM(pt_r), AL(L_SIG), AM(WF_OFF_MOD_FP));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 4. z = bytes_to_limbs(sig + 33, MOD_FR). */
  call3(c, WF_FN_BYTES_TO_LIMBS, AM(sc_z), ALO(L_SIG, 33u), AM(WF_OFF_MOD_FR));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 5. FV_XMD_IN = R(33) || PK(33) || msg(len); challenge c via xmd48 + sc_from_wide. */
  emit_copy_bytes_fix(c, AM(xin), AL(L_SIG), 33, L_I);
  emit_copy_bytes_fix(c, AM(xin + 33u), AL(L_PK), 33, L_I);
  emit_copy_bytes_dyn(c, AM(xin + 66u), AL(L_MSG), L_LEN, L_I);

  push_arg(c, AM(out48));
  push_arg(c, AM(xin));
  i32c(b, 66); lget(b, L_LEN); op(b, OP_I32_ADD);
  push_arg(c, AM(WF_OFF_DST_CHAL));
  i32c(b, WF_DST_CHAL_LEN);
  wcall(c, WF_FN_XMD48);

  call3(c, WF_FN_SC_FROM_WIDE, AM(sc_c), AM(out48), AM(WF_OFF_MOD_FR));
  call3(c, WF_FN_FE_TO_PLAIN, AM(sc_cp), AM(sc_c), AM(WF_OFF_MOD_FR));

  /* 6. LHS = z * G; CPK = c * PK; RHS = R + CPK. */
  call4(c, WF_FN_SECP_MUL, AM(pt_lhs), AM(WF_OFF_G), AM(sc_z), AM(WF_OFF_MOD_FP));
  call4(c, WF_FN_SECP_MUL, AM(pt_cpk), AM(pt_pk), AM(sc_cp), AM(WF_OFF_MOD_FP));
  call4(c, WF_FN_SECP_ADD, AM(pt_rhs), AM(pt_r), AM(pt_cpk), AM(WF_OFF_MOD_FP));

  /* 7. Return secp_eq(LHS, RHS). */
  call3(c, WF_FN_SECP_EQ, AM(pt_lhs), AM(pt_rhs), AM(WF_OFF_MOD_FP));
  end(b);
}

/* --- Function table, types, code, data blob, standalone module --- */

typedef struct {
  unsigned nparams;
  unsigned nresults;
  void (*emit)(const WfCtx *c);
} WfSpec;

static const WfSpec WF_SPECS[WF_FUNC_COUNT] = {
  {2, 0, emit_sha256_block},    /* 0: sha256_block */
  {3, 0, emit_sha256},          /* 1: sha256 */
  {5, 0, emit_xmd48},           /* 2: xmd48 */
  {4, 0, emit_fe_mul},          /* 3: fe_mul */
  {4, 0, emit_fe_add},          /* 4: fe_add */
  {4, 0, emit_fe_sub},          /* 5: fe_sub */
  {2, 0, emit_fe_copy},         /* 6: fe_copy */
  {4, 0, emit_fe_select},       /* 7: fe_select */
  {1, 1, emit_fe_is_zero},      /* 8: fe_is_zero */
  {2, 1, emit_fe_eq},           /* 9: fe_eq */
  {4, 0, emit_fe_pow},          /* 10: fe_pow */
  {3, 1, emit_fe_from_bytes},   /* 11: fe_from_bytes */
  {3, 0, emit_fe_to_plain},     /* 12: fe_to_plain */
  {3, 1, emit_bytes_to_limbs},  /* 13: bytes_to_limbs */
  {3, 0, emit_sc_from_wide},    /* 14: sc_from_wide */
  {3, 1, emit_secp_decompress}, /* 15: secp_decompress */
  {3, 0, emit_secp_double},     /* 16: secp_double */
  {4, 0, emit_secp_add},        /* 17: secp_add */
  {4, 0, emit_secp_mul},        /* 18: secp_mul */
  {3, 1, emit_secp_eq},         /* 19: secp_eq */
  {4, 1, emit_frost_verify},    /* 20: frost_verify */
};

int wf_types(WfBuf *b) {
  for (unsigned k = 0; k < WF_FUNC_COUNT; k++) {
    put_b(b, WT_FUNC);
    put_uleb(b, WF_SPECS[k].nparams);
    for (unsigned j = 0; j < WF_SPECS[k].nparams; j++) put_b(b, WT_I32);
    put_uleb(b, WF_SPECS[k].nresults);
    for (unsigned j = 0; j < WF_SPECS[k].nresults; j++) put_b(b, WT_I32);
  }
  return b->ok;
}

unsigned wf_func_type(unsigned k, unsigned type_base) {
  return type_base + k;
}

int wf_code(WfBuf *b, uint32_t func_base, uint32_t type_base, uint32_t mem_base) {
  unsigned char tmp[8192];
  (void)type_base;
  if ((mem_base & 7u) != 0) {
    b->ok = 0;
    return 0;
  }
  for (unsigned k = 0; k < WF_FUNC_COUNT; k++) {
    WfBuf body = {tmp, 0, sizeof tmp, 1};
    WfCtx ctx = {&body, func_base, mem_base};
    WF_SPECS[k].emit(&ctx);
    if (!body.ok) {
      b->ok = 0;
      return 0;
    }
    put_uleb(b, (uint32_t)body.len);
    put_bytes(b, body.p, body.len);
  }
  return b->ok;
}

/* --- Constant data blob --- */

static void put_u32_le(unsigned char *dst, uint32_t v) {
  dst[0] = (unsigned char)(v & 0xFFu);
  dst[1] = (unsigned char)((v >> 8) & 0xFFu);
  dst[2] = (unsigned char)((v >> 16) & 0xFFu);
  dst[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static void put_fe_le(unsigned char *dst, const Fe *x) {
  for (unsigned i = 0; i < BN_LIMBS; i++) put_u32_le(dst + i * 4u, x->w[i]);
}

static void fill_mod_record(unsigned char *dst, const Modulus *m, Fe *one_out) {
  Fe m_fe;
  Fe one;
  Fe r2;
  Fe r3;
  uint32_t inv = 1u;
  uint32_t minv = 0u;
  for (unsigned i = 0; i < BN_LIMBS; i++) m_fe.w[i] = m->w[i];
  fe_from_u64(&one, 1);
  for (unsigned i = 0; i < 256u; i++) fe_add(&one, &one, &one, m);
  r2 = one;
  for (unsigned i = 0; i < 256u; i++) fe_add(&r2, &r2, &r2, m);
  r3 = r2;
  for (unsigned i = 0; i < 256u; i++) fe_add(&r3, &r3, &r3, m);
  for (unsigned i = 0; i < 5u; i++) inv = inv * (2u - m->w[0] * inv);
  minv = 0u - inv;

  put_fe_le(dst + WF_MOD_OFF_M, &m_fe);
  put_fe_le(dst + WF_MOD_OFF_R2, &r2);
  put_fe_le(dst + WF_MOD_OFF_R3, &r3);
  put_fe_le(dst + WF_MOD_OFF_ONE, &one);
  put_u32_le(dst + WF_MOD_OFF_MINV, minv);
  put_u32_le(dst + WF_MOD_OFF_MINV + 4u, 0u);
  if (one_out != NULL) *one_out = one;
}

static const uint32_t WF_SHA_K[64] = {
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static const uint32_t WF_SHA_H0[8] = {
  0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
};

int wf_data(unsigned char out[WF_DATA_BYTES]) {
  static const char DST_CHAL[] = "FROST-secp256k1-SHA256-v1chal";
  Fe fp_one;
  Fe gx_m;
  Fe gy_m;
  Fe b_plain;
  Fe b_m;
  Fe exp_sqrt;
  Fe exp_inv;
  Fe plain_one;
  uint64_t carry = 1u;

  memset(out, 0, WF_DATA_BYTES);

  fill_mod_record(out + WF_OFF_MOD_FP, &SECP256K1_FP, &fp_one);
  fill_mod_record(out + WF_OFF_MOD_FR, &SECP256K1_FR, NULL);

  for (unsigned i = 0; i < 64u; i++) put_u32_le(out + WF_OFF_SHA_K + i * 4u, WF_SHA_K[i]);
  for (unsigned i = 0; i < 8u; i++) put_u32_le(out + WF_OFF_SHA_H0 + i * 4u, WF_SHA_H0[i]);

  /* G in Montgomery form mod p: (X*R, Y*R, R). */
  fe_mul(&gx_m, &SECP256K1_G.x, &fp_one, &SECP256K1_FP);
  fe_mul(&gy_m, &SECP256K1_G.y, &fp_one, &SECP256K1_FP);
  put_fe_le(out + WF_OFF_G + 0u, &gx_m);
  put_fe_le(out + WF_OFF_G + 32u, &gy_m);
  put_fe_le(out + WF_OFF_G + 64u, &fp_one);

  /* Curve b = 7 in Montgomery form mod p. */
  fe_from_u64(&b_plain, 7);
  fe_mul(&b_m, &b_plain, &fp_one, &SECP256K1_FP);
  put_fe_le(out + WF_OFF_CURVE_B, &b_m);

  /* EXP_SQRT = (p + 1) / 4 in plain limbs. */
  for (unsigned i = 0; i < BN_LIMBS; i++) {
    uint64_t s = (uint64_t)SECP256K1_FP.w[i] + carry;
    exp_sqrt.w[i] = (uint32_t)s;
    carry = s >> 32;
  }
  for (unsigned i = 0; i < BN_LIMBS; i++) {
    uint32_t next_lo = (i + 1u < BN_LIMBS) ? exp_sqrt.w[i + 1u] : (uint32_t)carry;
    exp_sqrt.w[i] = (exp_sqrt.w[i] >> 2) | (next_lo << 30);
  }
  put_fe_le(out + WF_OFF_EXP_SQRT, &exp_sqrt);

  /* EXP_INV = p - 2 in plain limbs (w[0] = 0xfffffc2f >= 2). */
  for (unsigned i = 0; i < BN_LIMBS; i++) exp_inv.w[i] = SECP256K1_FP.w[i];
  exp_inv.w[0] -= 2u;
  put_fe_le(out + WF_OFF_EXP_INV, &exp_inv);

  memcpy(out + WF_OFF_DST_CHAL, DST_CHAL, WF_DST_CHAL_LEN);

  fe_from_u64(&plain_one, 1);
  put_fe_le(out + WF_OFF_PLAIN_ONE, &plain_one);
  /* WF_OFF_ZERO is already zeroed. */
  return 1;
}

/* --- Standalone test module writer --- */

static void put_section(WfBuf *mod, unsigned id, const WfBuf *sec) {
  put_b(mod, (unsigned char)id);
  put_uleb(mod, (uint32_t)sec->len);
  put_bytes(mod, sec->p, sec->len);
}

int wf_test_module(FILE *out, FILE *err) {
  static const unsigned char HDR[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
  unsigned char data[WF_DATA_BYTES];
  unsigned char *mbuf = malloc(65536u);
  unsigned char *sbuf = malloc(32768u);
  if (mbuf == NULL || sbuf == NULL) {
    free(mbuf);
    free(sbuf);
    if (err != NULL) fputs("wasm_frost: out of memory\n", err);
    return 0;
  }

  WfBuf mod = {mbuf, 0, 65536u, 1};
  put_bytes(&mod, HDR, sizeof HDR);

  /* Section 1: Type. */
  {
    WfBuf sec = {sbuf, 0, 32768u, 1};
    put_uleb(&sec, WF_FUNC_COUNT);
    wf_types(&sec);
    if (sec.ok) put_section(&mod, WSEC_TYPE, &sec);
    else mod.ok = 0;
  }

  /* Section 3: Function (no import section). */
  {
    WfBuf sec = {sbuf, 0, 32768u, 1};
    put_uleb(&sec, WF_FUNC_COUNT);
    for (unsigned k = 0; k < WF_FUNC_COUNT; k++) put_uleb(&sec, wf_func_type(k, 0));
    if (sec.ok) put_section(&mod, WSEC_FUNC, &sec);
    else mod.ok = 0;
  }

  /* Section 5: Memory (fixed min == max pages). */
  {
    uint32_t pages = (WF_MEM_BYTES + 65535u) >> 16;
    WfBuf sec = {sbuf, 0, 32768u, 1};
    put_uleb(&sec, 1u);
    put_b(&sec, 0x01u);
    put_uleb(&sec, pages);
    put_uleb(&sec, pages);
    if (sec.ok) put_section(&mod, WSEC_MEM, &sec);
    else mod.ok = 0;
  }

  /* Section 7: Export (memory, sha256, frost_verify). */
  {
    WfBuf sec = {sbuf, 0, 32768u, 1};
    put_uleb(&sec, 3u);
    put_str(&sec, "memory");
    put_b(&sec, 0x02u);
    put_uleb(&sec, 0u);
    put_str(&sec, "sha256");
    put_b(&sec, 0x00u);
    put_uleb(&sec, WF_FN_SHA256);
    put_str(&sec, "frost_verify");
    put_b(&sec, 0x00u);
    put_uleb(&sec, WF_FN_FROST_VERIFY);
    if (sec.ok) put_section(&mod, WSEC_EXPORT, &sec);
    else mod.ok = 0;
  }

  /* Section 10: Code. */
  {
    WfBuf sec = {sbuf, 0, 32768u, 1};
    put_uleb(&sec, WF_FUNC_COUNT);
    wf_code(&sec, 0, 0, 0);
    if (sec.ok) put_section(&mod, WSEC_CODE, &sec);
    else mod.ok = 0;
  }

  /* Section 11: Data (one active segment at 0, no DataCount id 12). */
  {
    WfBuf sec = {sbuf, 0, 32768u, 1};
    wf_data(data);
    put_uleb(&sec, 1u);
    put_b(&sec, 0x00u);
    i32c(&sec, 0);
    end(&sec);
    put_uleb(&sec, WF_DATA_BYTES);
    put_bytes(&sec, data, WF_DATA_BYTES);
    if (sec.ok) put_section(&mod, WSEC_DATA, &sec);
    else mod.ok = 0;
  }

  int ok = mod.ok && fwrite(mod.p, 1, mod.len, out) == mod.len;
  if (!ok && err != NULL) fputs("wasm_frost: failed to write test module\n", err);
  free(mbuf);
  free(sbuf);
  return ok;
}
