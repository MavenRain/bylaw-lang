/* Shared Wasm 1.0 (MVP) instruction and LEB128 emitter helpers for zero-trap
   crypto cores (`src/wasm_frost.c` and `src/wasm_bn254.c`; S6 U1, Q-S6-1 (a)).

   Private to the crypto emitters: do not include from `src/wasm_frost.h`,
   because `src/wasm.c` defines its own opcode enum. */
#ifndef LANG_WASM_EMIT_H
#define LANG_WASM_EMIT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "wasm_frost.h"

/* Wasm 1.0 opcodes used by the crypto cores. None is in src/scan.c TRAPS. */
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
  OP_I64_LOAD = 0x29,
  OP_I32_LOAD8_U = 0x2D,
  OP_I64_LOAD32_U = 0x35,
  OP_I32_STORE = 0x36,
  OP_I64_STORE = 0x37,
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
  OP_I64_OR = 0x84,
  OP_I64_XOR = 0x85,
  OP_I64_SHL = 0x86,
  OP_I64_SHR_U = 0x88,
  OP_I64_ROTL = 0x89,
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

static inline void put_b(WfBuf *b, unsigned char v) {
  if (!b->ok || b->len >= b->cap) {
    b->ok = 0;
    return;
  }
  b->p[b->len++] = v;
}

static inline void put_bytes(WfBuf *b, const unsigned char *src, size_t n) {
  if (!b->ok || n > b->cap - b->len) {
    b->ok = 0;
    return;
  }
  if (n > 0) memcpy(b->p + b->len, src, n);
  b->len += n;
}

static inline void put_uleb(WfBuf *b, uint32_t v) {
  do {
    unsigned char byte = (unsigned char)(v & 0x7Fu);
    v >>= 7;
    if (v != 0) byte |= 0x80u;
    put_b(b, byte);
  } while (v != 0);
}

static inline void put_sleb(WfBuf *b, int32_t v) {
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

static inline void put_sleb64(WfBuf *b, int64_t v) {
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

static inline void put_str(WfBuf *b, const char *s) {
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

static inline WfArg AL(uint32_t loc) {
  WfArg a = {1, loc, 0};
  return a;
}

static inline WfArg ALO(uint32_t loc, uint32_t off) {
  WfArg a = {1, loc, off};
  return a;
}

static inline WfArg AM(uint32_t off) {
  WfArg a = {0, 0, off};
  return a;
}

static inline void op(WfBuf *b, unsigned opc) { put_b(b, (unsigned char)opc); }
static inline void op_u(WfBuf *b, unsigned opc, uint32_t u) { op(b, opc); put_uleb(b, u); }
static inline void op_mem(WfBuf *b, unsigned opc, uint32_t align, uint32_t off) {
  op(b, opc);
  put_uleb(b, align);
  put_uleb(b, off);
}

static inline void i32c(WfBuf *b, int32_t v) { op(b, OP_I32_CONST); put_sleb(b, v); }
static inline void i64c(WfBuf *b, int64_t v) { op(b, OP_I64_CONST); put_sleb64(b, v); }
static inline void lget(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_GET, n); }
static inline void lset(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_SET, n); }
static inline void ltee(WfBuf *b, uint32_t n) { op_u(b, OP_LOCAL_TEE, n); }
static inline void blk(WfBuf *b) { op(b, OP_BLOCK); put_b(b, WT_VOID); }
static inline void lp(WfBuf *b) { op(b, OP_LOOP); put_b(b, WT_VOID); }
static inline void if_v(WfBuf *b) { op(b, OP_IF); put_b(b, WT_VOID); }
static inline void els(WfBuf *b) { op(b, OP_ELSE); }
static inline void end(WfBuf *b) { op(b, OP_END); }
static inline void br(WfBuf *b, uint32_t d) { op_u(b, OP_BR, d); }
static inline void brif(WfBuf *b, uint32_t d) { op_u(b, OP_BR_IF, d); }
static inline void ret(WfBuf *b) { op(b, OP_RETURN); }
static inline void sel(WfBuf *b) { op(b, OP_SELECT); }
static inline void ld32(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_LOAD, 2, off); }
static inline void st32(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_STORE, 2, off); }
static inline void ld64(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_LOAD, 3, off); }
static inline void st64(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_STORE, 3, off); }
static inline void ld8(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_LOAD8_U, 0, off); }
static inline void st8(WfBuf *b, uint32_t off) { op_mem(b, OP_I32_STORE8, 0, off); }
static inline void ld64u32(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_LOAD32_U, 2, off); }
static inline void st64u32(WfBuf *b, uint32_t off) { op_mem(b, OP_I64_STORE32, 2, off); }

static inline void wcall(const WfCtx *c, uint32_t fn) { op_u(c->b, OP_CALL, c->fbase + fn); }

static inline void push_arg(const WfCtx *c, WfArg x) {
  if (x.is_loc) {
    lget(c->b, x.v);
    if (x.off != 0) {
      i32c(c->b, (int32_t)x.off);
      op(c->b, OP_I32_ADD);
    }
  } else {
    i32c(c->b, (int32_t)(c->mbase + x.off));
  }
}

static inline void call1(const WfCtx *c, uint32_t fn, WfArg a0) {
  push_arg(c, a0);
  wcall(c, fn);
}

static inline void call2(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1) {
  push_arg(c, a0);
  push_arg(c, a1);
  wcall(c, fn);
}

static inline void call3(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1, WfArg a2) {
  push_arg(c, a0);
  push_arg(c, a1);
  push_arg(c, a2);
  wcall(c, fn);
}

static inline void call4(const WfCtx *c, uint32_t fn, WfArg a0, WfArg a1, WfArg a2, WfArg a3) {
  push_arg(c, a0);
  push_arg(c, a1);
  push_arg(c, a2);
  push_arg(c, a3);
  wcall(c, fn);
}

static inline void put_locals(WfBuf *b, uint32_t ni32, uint32_t ni64) {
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

#endif
