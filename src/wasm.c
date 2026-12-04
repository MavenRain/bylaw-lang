/* The Wasm back end. It writes a Wasm 1.0 (MVP) binary module directly.

   Module layout (function I has the type I):
   - S4 U3a: function 0 is the import `env.budget_left`, type () -> i64: the
     steps that the host permits for the call.
   - Function 1 is the internal allocator `alloc (bytes : i32) -> i64`. It
     bumps the mutable i64 global 0 (the heap pointer) over memory 0. Each
     block fits: the memory holds the largest heap bound of the entries (the
     allocation bound pass, src/bound.c). The memory does not grow.
   - Function 2 + K is IR entry K, exported as its name. Each entry calls
     budget_left: when the result is less than B, the steps of the entry in
     `langc cost`, the call returns status 2 and the value B (`Underfunded B`,
     Q-S3-13). Else it resets the heap pointer to 0 and returns a status and
     value. Invalid Flag and Addr arguments receive a typed refusal.
   - S4 U2: a module built with `--meter` (the part TARGET_PART_METER) has
     the mutable i64 global 1, exported as `$steps`. Each entry sets it to
     1 + P (P parameters) before the heap reset and adds 1 before each IR
     statement, so after a call it holds the steps of that call, at most the
     steps of `langc cost` (Q-S4-U2-1 (a)). Without `--meter` the module has
     neither global 1 nor the meter code.
   - S4 U4 (Q-S4-2 (a)): global 1 + meter + K is an immutable i64 global with
     the value B (the steps of entry K in `langc cost`), exported as
     `NAME$cost`. A source name cannot contain `$`.
   - A word is 8 bytes. Word K of the block at address A is at A + 8K.

   Each entry has three i64 scratch locals after the IR locals: S and S + 1
   hold the operands of SUB, ADD_CARRY and MUL_CARRY, and S + 2 holds the
   address of an ALLOC. An operator reads its operands into S and S + 1 only
   after both operand expressions are done, so a nested operator cannot
   overwrite them.

   Each sized part (a section, a function body) is written in two passes: the
   first pass counts the bytes, the second pass writes them after the size.
   So the back end needs no buffer. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "front/blsag.h"
#include "front/gov.h"
#include "target.h"
#include "wasm_bn254.h"
#include "wasm_frost.h"

#define WASM_DEPTH_MAX 2000u

enum {
  OP_BLOCK = 0x02,
  OP_LOOP = 0x03,
  OP_IF = 0x04,
  OP_ELSE = 0x05,
  OP_END = 0x0B,
  OP_BR = 0x0C,
  OP_BR_IF = 0x0D,
  OP_BR_TABLE = 0x0E,
  OP_RETURN = 0x0F,
  OP_CALL = 0x10,
  OP_DROP = 0x1A,
  OP_SELECT = 0x1B,
  OP_LOCAL_GET = 0x20,
  OP_LOCAL_SET = 0x21,
  OP_LOCAL_TEE = 0x22,
  OP_GLOBAL_GET = 0x23,
  OP_GLOBAL_SET = 0x24,
  OP_I32_LOAD = 0x28,
  OP_I64_LOAD = 0x29,
  OP_I32_LOAD8_U = 0x2D,
  OP_I64_LOAD32_U = 0x35,
  OP_I32_STORE = 0x36,
  OP_I64_STORE = 0x37,
  OP_I32_STORE8 = 0x3A,
  OP_I64_STORE8 = 0x3C,
  OP_I32_CONST = 0x41,
  OP_I64_CONST = 0x42,
  OP_I32_EQZ = 0x45,
  OP_I32_EQ = 0x46,
  OP_I32_LT_U = 0x49,
  OP_I32_GT_U = 0x4B,
  OP_I32_GE_U = 0x4F,
  OP_I64_EQZ = 0x50,
  OP_I64_EQ = 0x51,
  OP_I64_NE = 0x52,
  OP_I64_LT_U = 0x54,
  OP_I64_GT_U = 0x56,
  OP_I64_LE_U = 0x58,
  OP_I64_GE_U = 0x5A,
  OP_I32_ADD = 0x6A,
  OP_I32_SUB = 0x6B,
  OP_I32_OR = 0x72,
  OP_I32_SHL = 0x74,
  OP_I32_SHR_U = 0x76,
  OP_I64_ADD = 0x7C,
  OP_I64_SUB = 0x7D,
  OP_I64_MUL = 0x7E,
  OP_I64_DIV_U = 0x80,
  OP_I64_AND = 0x83,
  OP_I64_SHR_U = 0x88,
  OP_I32_WRAP_I64 = 0xA7,
  OP_I64_EXTEND_I32_U = 0xAD,
  TYPE_I32 = 0x7F,
  TYPE_I64 = 0x7E,
  TYPE_FUNC = 0x60,
  TYPE_EMPTY = 0x40,
  ALIGN_WORD = 3
};

enum {
  SECTION_TYPE = 1,
  SECTION_IMPORT = 2,
  SECTION_FUNCTION = 3,
  SECTION_MEMORY = 5,
  SECTION_GLOBAL = 6,
  SECTION_EXPORT = 7,
  SECTION_CODE = 10,
  SECTION_DATA = 11
};

/* S4 U3a: the function indices (the import first). */
enum { FUNC_BUDGET = 0, FUNC_ALLOC = 1, FUNC_ENTRY = 2 };

/* A byte sink. With out == NULL it only counts. */
typedef struct {
  FILE *out;
  size_t count;
  FILE *err;
  uint32_t base; /* S3 U6a part c (D6): the Wasm local of IR local 0 */
  uint32_t meter; /* S4 U2 (D2): 1 for the part TARGET_PART_METER, else 0 */
  uint64_t heap_base; /* S5 U4a (D6), S6 U3: per-call heap start from heap_start() */
  uint32_t bn_fbase; /* S6 U3: BN function base when uses_bn254 != 0 */
  uint32_t bn_mbase; /* S6 U3: BN linear-memory base when uses_bn254 != 0 */
  int uses_bn254; /* S6 U3: 1 when prog->uses_bn254 != 0 */
} Sink;

typedef int (*Part)(Sink *s, const void *arg);

/* The first result of each entry is the status (Q-S3-13). The second result
   is the value of the entry (WASM_OK), the refusal code (WASM_REFUSED) or
   the steps that the call needs (WASM_UNDERFUNDED, S4 U3a). */
enum { WASM_OK = 0, WASM_REFUSED = 1, WASM_UNDERFUNDED = 2 };

const char target_name[] = "wasm";

static int put_byte(Sink *s, unsigned v) {
  s->count++;
  return s->out == NULL || fputc((int)(v & 0xFFu), s->out) != EOF;
}

static int put_uleb(Sink *s, uint64_t v) {
  int ok = 1;
  for (; ok && v >= 0x80u; v >>= 7) ok = put_byte(s, (unsigned)(v & 0x7Fu) | 0x80u);
  return ok && put_byte(s, (unsigned)v);
}

/* Signed LEB128 of the two's complement value of V. */
static int put_sleb(Sink *s, uint64_t v) {
  uint64_t fill = (v >> 63) != 0 ? ~(~(uint64_t)0 >> 7) : 0;
  unsigned low = (unsigned)(v & 0x7Fu);
  uint64_t rest = (v >> 7) | fill;
  int last = (rest == 0 && (low & 0x40u) == 0) || (rest == ~(uint64_t)0 && (low & 0x40u) != 0);
  int ok = put_byte(s, last ? low : low | 0x80u);
  return ok && (last || put_sleb(s, rest));
}

static int put_name(Sink *s, const char *name) {
  size_t i;
  size_t len = strlen(name);
  int ok = put_uleb(s, len);
  for (i = 0; i < len && ok; i++) ok = put_byte(s, (unsigned char)name[i]);
  return ok;
}

/* S4 U4 (Q-S4-2 (a)): writes `NAME$cost` without a temporary buffer. */
static int put_cost_name(Sink *s, const char *name) {
  static const char suffix[] = "$cost";
  size_t i;
  size_t len = strlen(name);
  size_t slen = sizeof suffix - 1u;
  int ok = put_uleb(s, len + slen);
  for (i = 0; i < len && ok; i++) ok = put_byte(s, (unsigned char)name[i]);
  for (i = 0; i < slen && ok; i++) ok = put_byte(s, (unsigned char)suffix[i]);
  return ok;
}

/* Writes the byte size of PART, then PART. */
static int sized(Sink *s, Part part, const void *arg) {
  /* S4 U2 (D2), S6 U3: the counting sink inherits all flags and bases. */
  Sink count = *s;
  count.out = NULL;
  count.count = 0;
  count.base = 0;
  return part(&count, arg) && put_uleb(s, count.count) && part(s, arg);
}

static int section(Sink *s, unsigned id, Part part, const void *arg) {
  return put_byte(s, id) && sized(s, part, arg);
}

/* S3 U6a part c (D6): the index of a local instruction is relative to the
   base of the sink (0 except in the body of an entry with a word parameter). */
static int op2(Sink *s, unsigned op, uint64_t imm) {
  int local = op == OP_LOCAL_GET || op == OP_LOCAL_SET || op == OP_LOCAL_TEE;
  return put_byte(s, op) && put_uleb(s, local ? imm + s->base : imm);
}

static int i64_const(Sink *s, uint64_t v) {
  return put_byte(s, OP_I64_CONST) && put_sleb(s, v);
}

static int i32_const(Sink *s, uint64_t v) {
  return put_byte(s, OP_I32_CONST) && put_sleb(s, v);
}

static int memarg(Sink *s, unsigned op, uint32_t word) {
  return put_byte(s, op) && put_uleb(s, ALIGN_WORD) && put_uleb(s, 8u * (uint64_t)word);
}

static int deep(Sink *s) {
  fprintf(s->err, "langc: WASM_DEPTH: -: the IR nests deeper than %u levels\n", WASM_DEPTH_MAX);
  return 0;
}

static int emit_expr(Sink *s, const IrExpr *e, uint32_t t, unsigned depth);

/* The operands are on the stack. Moves them to the scratch locals T, T + 1. */
static int operands(Sink *s, uint32_t t) {
  return op2(s, OP_LOCAL_SET, t + 1u) && op2(s, OP_LOCAL_SET, t);
}

/* IR_OP_MUL_HIGH (S3 U6b) from 32-bit halves of the scratch locals T (a) and
   T + 1 (b), with i64.shr_u, i64.mul, i64.sub and i64.add only: no trap
   opcode. The high half of local X: x >> 32. */
static int half_hi(Sink *s, uint32_t x) {
  return op2(s, OP_LOCAL_GET, x) && i64_const(s, 32) && put_byte(s, OP_I64_SHR_U);
}

/* The low half of local X: x - (x >> 32) * 2^32. */
static int half_lo(Sink *s, uint32_t x) {
  return op2(s, OP_LOCAL_GET, x) && half_hi(s, x) && i64_const(s, 4294967296u) && put_byte(s, OP_I64_MUL) &&
         put_byte(s, OP_I64_SUB);
}

/* Half I of a times half J of b (1 the high half, 0 the low half); below 2^64. */
static int half_mul(Sink *s, uint32_t t, int i, int j) {
  return (i ? half_hi(s, t) : half_lo(s, t)) && (j ? half_hi(s, t + 1u) : half_lo(s, t + 1u)) &&
         put_byte(s, OP_I64_MUL);
}

/* The high 32 bits of half_mul (I, J). */
static int prod_hi(Sink *s, uint32_t t, int i, int j) {
  return half_mul(s, t, i, j) && i64_const(s, 32) && put_byte(s, OP_I64_SHR_U);
}

/* The low 32 bits of half_mul (I, J): p - (p >> 32) * 2^32, p computed two times. */
static int prod_lo(Sink *s, uint32_t t, int i, int j) {
  return half_mul(s, t, i, j) && prod_hi(s, t, i, j) && i64_const(s, 4294967296u) && put_byte(s, OP_I64_MUL) &&
         put_byte(s, OP_I64_SUB);
}

static int emit_op(Sink *s, IrOp op, uint32_t t) {
  switch (op) {
    case IR_OP_ADD:
      return put_byte(s, OP_I64_ADD);
    case IR_OP_SUB: /* select(a - b, 0, a >= b) */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_SUB) &&
             i64_const(s, 0) && op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_GE_U) &&
             put_byte(s, OP_SELECT);
    case IR_OP_MUL:
      return put_byte(s, OP_I64_MUL);
    case IR_OP_EQ:
      return put_byte(s, OP_I64_EQ) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_LE:
      return put_byte(s, OP_I64_LE_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_ADD_CARRY: /* a + b < a, modulo 2^64 */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_ADD) &&
             op2(s, OP_LOCAL_GET, t) && put_byte(s, OP_I64_LT_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_MUL_CARRY:
      /* Exact: a * b > 2^64 - 1 if and only if b > floor((2^64 - 1) / a), for
         a > 0. For a = 0 the divisor is 1, and no b is larger than 2^64 - 1. */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t + 1u) && i64_const(s, ~(uint64_t)0) && i64_const(s, 1) &&
             op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t) && put_byte(s, OP_I64_EQZ) && put_byte(s, OP_SELECT) &&
             put_byte(s, OP_I64_DIV_U) && put_byte(s, OP_I64_GT_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_MUL_HIGH:
      /* With a = a1 2^32 + a0 and b = b1 2^32 + b0: a1 b1 + (a0 b1 >> 32) +
         (a1 b0 >> 32) + (((a0 b0 >> 32) + lo(a0 b1) + lo(a1 b0)) >> 32). Each
         step is below 2^64, so no step wraps. */
      return operands(s, t) && half_mul(s, t, 1, 1) && prod_hi(s, t, 0, 1) && put_byte(s, OP_I64_ADD) &&
             prod_hi(s, t, 1, 0) && put_byte(s, OP_I64_ADD) && prod_hi(s, t, 0, 0) && prod_lo(s, t, 0, 1) &&
             put_byte(s, OP_I64_ADD) && prod_lo(s, t, 1, 0) && put_byte(s, OP_I64_ADD) && i64_const(s, 32) &&
             put_byte(s, OP_I64_SHR_U) && put_byte(s, OP_I64_ADD);
    case IR_OP_AND:
      return put_byte(s, OP_I64_AND);
  }
  return 0;
}

static int emit_expr(Sink *s, const IrExpr *e, uint32_t t, unsigned depth) {
  if (depth > WASM_DEPTH_MAX) return deep(s);
  switch (e->kind) {
    case IR_EXPR_CONST:
      return i64_const(s, e->value);
    case IR_EXPR_LOCAL:
      return op2(s, OP_LOCAL_GET, e->local);
    case IR_EXPR_BINARY:
      return emit_expr(s, e->left, t, depth + 1u) && emit_expr(s, e->right, t, depth + 1u) && emit_op(s, e->op, t);
    case IR_EXPR_LOAD:
      return emit_expr(s, e->left, t, depth + 1u) && put_byte(s, OP_I32_WRAP_I64) && memarg(s, OP_I64_LOAD, e->field);
    case IR_EXPR_CELLS: /* bytes >> 3 = words; words * 2863311531 >> 33 = words / 3 (words < 2^32) */
      return op2(s, OP_GLOBAL_GET, 0) &&
             (s->heap_base == 0u || (i64_const(s, s->heap_base) && put_byte(s, OP_I64_SUB))) &&
             i64_const(s, 3) && put_byte(s, OP_I64_SHR_U) && i64_const(s, 2863311531u) &&
             put_byte(s, OP_I64_MUL) && i64_const(s, 33) && put_byte(s, OP_I64_SHR_U);
  }
  return 0;
}

static int emit_block(Sink *s, const IrBlock *b, uint32_t t, unsigned depth);

/* local := alloc(8 * n); word k := fields[k]. The address waits in T + 2. */
static int emit_alloc(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  size_t k;
  int ok = i32_const(s, 8u * (uint64_t)st->field_count) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u);
  for (k = 0; k < st->field_count && ok; k++) {
    ok = op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) && emit_expr(s, st->fields[k], t, depth + 1u) &&
         memarg(s, OP_I64_STORE, (uint32_t)k);
  }
  return ok && op2(s, OP_LOCAL_GET, t + 2u) && op2(s, OP_LOCAL_SET, st->local);
}

/* Blocks: exit, then arm n - 1 down to arm 0 (the innermost). br_table
   label k ends the block of arm k, so the code of arm k follows. A value of
   n - 1 or more takes the default label n - 1, the last arm, so no value
   traps. After arm k, label n - 1 - k is the exit block. A switch with no
   arm has no code. */
static int emit_switch(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  size_t k;
  size_t n = st->arm_count;
  int ok = n > 0 && put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY);
  if (n == 0) return 1;
  for (k = 0; k < n && ok; k++) ok = put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY);
  ok = ok && emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_TEE, t) && put_byte(s, OP_I32_WRAP_I64) &&
       i32_const(s, n - 1u) && op2(s, OP_LOCAL_GET, t) && i64_const(s, n - 1u) && put_byte(s, OP_I64_LT_U) &&
       put_byte(s, OP_SELECT) && op2(s, OP_BR_TABLE, n - 1u);
  for (k = 0; k < n && ok; k++) ok = put_uleb(s, k);
  for (k = 0; k < n && ok; k++) {
    ok = put_byte(s, OP_END) && emit_block(s, &st->arms[k], t, depth + 1u) && op2(s, OP_BR, n - 1u - k);
  }
  return ok && put_byte(s, OP_END);
}

/* counter := expr; then, at the top of each run, leave when counter = 0 or
   (for WHILE) local = 0. counter decreases by 1 after each run. */
static int emit_loop(Sink *s, const IrStmt *st, int is_while, uint32_t t, unsigned depth) {
  return emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_SET, st->counter) && put_byte(s, OP_BLOCK) &&
         put_byte(s, TYPE_EMPTY) && put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         op2(s, OP_LOCAL_GET, st->counter) && put_byte(s, OP_I64_EQZ) && op2(s, OP_BR_IF, 1) &&
         (!is_while || (op2(s, OP_LOCAL_GET, st->local) && put_byte(s, OP_I64_EQZ) && op2(s, OP_BR_IF, 1))) &&
         emit_block(s, &st->body, t, depth + 1u) && op2(s, OP_LOCAL_GET, st->counter) && i64_const(s, 1) &&
         put_byte(s, OP_I64_SUB) && op2(s, OP_LOCAL_SET, st->counter) && op2(s, OP_BR, 0) && put_byte(s, OP_END) &&
         put_byte(s, OP_END);
}

/* S4 U2 (D5): $steps := $steps + N (global 1). i64.add wraps: no trap (R1). */
static int meter_add(Sink *s, uint64_t n) {
  return op2(s, OP_GLOBAL_GET, 1) && i64_const(s, n) && put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 1);
}

static int mem_op(Sink *s, unsigned op, unsigned align, uint32_t off);

/* S6 U3: copy 32-byte U256 from IR i64 pointer SRC to constant DST. */
static int cr_copy_u256_const(Sink *s, uint32_t src_i64, uint32_t dst_const) {
  uint32_t k;
  int ok = 1;
  for (k = 0; k < 4u && ok; k++) {
    ok = i32_const(s, dst_const + 8u * k) &&
         op2(s, OP_LOCAL_GET, src_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, k) && memarg(s, OP_I64_STORE, 0);
  }
  return ok;
}

/* S6 U3: copy 32-byte U256 from IR i64 pointer SRC to i32 pointer DST + OFF. */
static int cr_copy_u256_dyn(Sink *s, uint32_t src_i64, uint32_t dst_i32, uint32_t off) {
  uint32_t k;
  int ok = 1;
  for (k = 0; k < 4u && ok; k++) {
    ok = op2(s, OP_LOCAL_GET, dst_i32) &&
         op2(s, OP_LOCAL_GET, src_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, k) && mem_op(s, OP_I64_STORE, ALIGN_WORD, off + 8u * k);
  }
  return ok;
}

/* S6 U3: copy 32-byte U256 from i32 pointer SRC to IR i64 pointer DST. */
static int cr_copy_u256_from_i32(Sink *s, uint32_t src_i32, uint32_t dst_i64) {
  uint32_t k;
  int ok = 1;
  for (k = 0; k < 4u && ok; k++) {
    ok = op2(s, OP_LOCAL_GET, dst_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         op2(s, OP_LOCAL_GET, src_i32) && memarg(s, OP_I64_LOAD, k) &&
         memarg(s, OP_I64_STORE, k);
  }
  return ok;
}

/* S6 U3: copy G1 pair [0, ptr_x, ptr_y] from G1_I64 to constant 64-byte DST. */
static int cr_copy_g1_const(Sink *s, uint32_t g1_i64, uint32_t dst_const, uint32_t tmp_i64) {
  return op2(s, OP_LOCAL_GET, g1_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 1) && op2(s, OP_LOCAL_SET, tmp_i64) &&
         cr_copy_u256_const(s, tmp_i64, dst_const) &&
         op2(s, OP_LOCAL_GET, g1_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 2) && op2(s, OP_LOCAL_SET, tmp_i64) &&
         cr_copy_u256_const(s, tmp_i64, dst_const + 32u);
}

/* S6 U3: allocate G1 pair [0, XY, XY + 32] into OUT_I64. */
static int cr_alloc_g1_pair(Sink *s, uint32_t xy_i64, uint32_t out_i64) {
  return i32_const(s, 24) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_TEE, out_i64) &&
         put_byte(s, OP_I32_WRAP_I64) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 0) &&
         op2(s, OP_LOCAL_GET, out_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         op2(s, OP_LOCAL_GET, xy_i64) && memarg(s, OP_I64_STORE, 1) &&
         op2(s, OP_LOCAL_GET, out_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         op2(s, OP_LOCAL_GET, xy_i64) && i64_const(s, 32) && put_byte(s, OP_I64_ADD) &&
         memarg(s, OP_I64_STORE, 2);
}

/* S6 U3: allocate 1-word tag-0 block [0] (none / nil) into OUT_I64. */
static int cr_alloc_none(Sink *s, uint32_t out_i64) {
  return i32_const(s, 8) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_TEE, out_i64) &&
         put_byte(s, OP_I32_WRAP_I64) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 0);
}

/* S6 U3: allocate 2-word tag-1 block [1, PAYLOAD] (some) into OUT_I64. */
static int cr_alloc_some(Sink *s, uint32_t payload_i64, uint32_t out_i64) {
  return i32_const(s, 16) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_TEE, out_i64) &&
         put_byte(s, OP_I32_WRAP_I64) && i64_const(s, 1) && memarg(s, OP_I64_STORE, 0) &&
         op2(s, OP_LOCAL_GET, out_i64) && put_byte(s, OP_I32_WRAP_I64) &&
         op2(s, OP_LOCAL_GET, payload_i64) && memarg(s, OP_I64_STORE, 1);
}

/* S6 U3: unpack List G1 at RING_LOC into bn_mbase + WB_OFF_IO_RING.
   Sets i32 local T+7 to count (0..28, or 29 if list has > 28 items). */
static int cr_unpack_ring(Sink *s, uint32_t ring_loc, uint32_t t) {
  uint32_t cur = t + 4u;
  uint32_t elem = t + 5u;
  uint32_t coord = t + 6u;
  uint32_t loc_n = t + 7u;
  uint32_t loc_dst = t + 9u;
  return op2(s, OP_LOCAL_GET, ring_loc) && op2(s, OP_LOCAL_SET, cur) &&
         i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_n) &&
         i32_const(s, s->bn_mbase + WB_OFF_IO_RING) && op2(s, OP_LOCAL_SET, loc_dst) &&
         put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY) &&
         put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         op2(s, OP_LOCAL_GET, cur) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 0) && put_byte(s, OP_I64_EQZ) && op2(s, OP_BR_IF, 1) &&
         op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, BLSAG_RING_MAX) && put_byte(s, OP_I32_EQ) &&
         put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
         i32_const(s, BLSAG_RING_MAX + 1u) && op2(s, OP_LOCAL_SET, loc_n) && op2(s, OP_BR, 2) &&
         put_byte(s, OP_END) &&
         op2(s, OP_LOCAL_GET, cur) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 1) && op2(s, OP_LOCAL_SET, elem) &&
         op2(s, OP_LOCAL_GET, elem) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 1) && op2(s, OP_LOCAL_SET, coord) &&
         cr_copy_u256_dyn(s, coord, loc_dst, 0u) &&
         op2(s, OP_LOCAL_GET, elem) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 2) && op2(s, OP_LOCAL_SET, coord) &&
         cr_copy_u256_dyn(s, coord, loc_dst, 32u) &&
         op2(s, OP_LOCAL_GET, loc_dst) && i32_const(s, 64) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_SET, loc_dst) &&
         op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, 1) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_SET, loc_n) &&
         op2(s, OP_LOCAL_GET, cur) && put_byte(s, OP_I32_WRAP_I64) &&
         memarg(s, OP_I64_LOAD, 2) && op2(s, OP_LOCAL_SET, cur) &&
         op2(s, OP_BR, 0) &&
         put_byte(s, OP_END) && put_byte(s, OP_END);
}

/* S6 U3: emit IR_STMT_CRYPTO (zero trap opcodes, optional --meter ticks).
   Scratch locals (relative to s->base): i64 T..T+6, i32 T+7..T+10. */
static int emit_crypto(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  size_t k;
  uint32_t fb = s->bn_fbase;
  uint32_t mb = s->bn_mbase;
  uint32_t loc_cur = t + 4u;
  uint32_t loc_elem = t + 5u;
  uint32_t loc_cell = t + 6u;
  uint32_t loc_n = t + 7u;
  uint32_t loc_idx = t + 8u;
  uint32_t loc_dst = t + 9u;
  uint32_t loc_ok = t + 10u;
  int ok = 1;
  /* Evaluate all arguments onto the Wasm operand stack first so nested
     binary expressions (using T, T+1) cannot clobber earlier arguments. */
  for (k = 0; k < st->field_count && ok; k++)
    ok = emit_expr(s, st->fields[k], t, depth + 1u);
  for (k = st->field_count; k > 0u && ok; k--)
    ok = op2(s, OP_LOCAL_SET, t + (uint32_t)(k - 1u));
  if (!ok) return 0;

  switch (st->crypto_op) {
    case IR_CRYPTO_HASH:
      return (s->meter == 0u || meter_add(s, WB_COST_HASH)) &&
             i32_const(s, 32) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_LOCAL_GET, t) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_CALL, fb + WB_FN_KECCAK_HASH2) &&
             op2(s, OP_LOCAL_GET, t + 2u) && op2(s, OP_LOCAL_SET, st->local);

    case IR_CRYPTO_G1_OF:
      return (s->meter == 0u || meter_add(s, WB_COST_G1_OF)) &&
             op2(s, OP_LOCAL_GET, t) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_CALL, fb + WB_FN_BN254_ON_CURVE) &&
             put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
             i32_const(s, 24) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_TEE, t + 2u) &&
             put_byte(s, OP_I32_WRAP_I64) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 0) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_LOCAL_GET, t) && memarg(s, OP_I64_STORE, 1) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_LOCAL_GET, t + 1u) && memarg(s, OP_I64_STORE, 2) &&
             cr_alloc_some(s, t + 2u, st->local) &&
             put_byte(s, OP_ELSE) &&
             cr_alloc_none(s, st->local) &&
             put_byte(s, OP_END);

    case IR_CRYPTO_EC_ADD:
      return cr_copy_g1_const(s, t, mb + WB_OFF_IO_A, t + 2u) &&
             cr_copy_g1_const(s, t + 1u, mb + WB_OFF_IO_B, t + 2u) &&
             (s->meter == 0u || meter_add(s, WB_COST_EC_ADD)) &&
             i32_const(s, 64) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             i32_const(s, mb + WB_OFF_IO_A) && i32_const(s, mb + WB_OFF_IO_B) &&
             op2(s, OP_CALL, fb + WB_FN_BN254_ADD) &&
             cr_alloc_g1_pair(s, t + 2u, st->local);

    case IR_CRYPTO_EC_MUL:
      return cr_copy_g1_const(s, t, mb + WB_OFF_IO_A, t + 2u) &&
             (s->meter == 0u || meter_add(s, WB_COST_EC_MUL)) &&
             i32_const(s, 64) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             i32_const(s, mb + WB_OFF_IO_A) &&
             op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_CALL, fb + WB_FN_BN254_MUL) &&
             cr_alloc_g1_pair(s, t + 2u, st->local);

    case IR_CRYPTO_ZK_KEY:
      return i32_const(s, mb + WB_OFF_IO_K) && op2(s, OP_LOCAL_GET, t) && memarg(s, OP_I64_STORE, 0) &&
             i32_const(s, mb + WB_OFF_IO_K) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 1) &&
             i32_const(s, mb + WB_OFF_IO_K) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 2) &&
             i32_const(s, mb + WB_OFF_IO_K) && i64_const(s, 0) && memarg(s, OP_I64_STORE, 3) &&
             (s->meter == 0u || meter_add(s, WB_COST_ZK_KEY)) &&
             i32_const(s, 32) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             i32_const(s, mb + WB_OFF_IO_K) &&
             op2(s, OP_CALL, fb + WB_FN_BLSAG_KEY) &&
             op2(s, OP_LOCAL_GET, t + 2u) && op2(s, OP_LOCAL_SET, st->local);

    case IR_CRYPTO_ZK_HP_AT:
      return cr_copy_g1_const(s, t, mb + WB_OFF_IO_A, t + 2u) &&
             (s->meter == 0u || meter_add(s, WB_COST_ZK_HP_AT)) &&
             i32_const(s, 64) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, t + 2u) &&
             op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
             i32_const(s, mb + WB_OFF_IO_A) &&
             op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
             op2(s, OP_CALL, fb + WB_FN_BN254_HP_AT) && put_byte(s, OP_DROP) &&
             cr_alloc_g1_pair(s, t + 2u, st->local);

    case IR_CRYPTO_ZK_SIGN_AT:
      return cr_unpack_ring(s, t, t) &&
             op2(s, OP_LOCAL_GET, loc_n) && put_byte(s, OP_I32_EQZ) &&
             op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, BLSAG_RING_MAX) && put_byte(s, OP_I32_GT_U) &&
             put_byte(s, OP_I32_OR) &&
             put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
               cr_alloc_none(s, st->local) &&
             put_byte(s, OP_ELSE) &&
               (s->meter == 0u ||
                (op2(s, OP_GLOBAL_GET, 1) && i64_const(s, WB_COST_SIGN_N1) && put_byte(s, OP_I64_ADD) &&
                 op2(s, OP_LOCAL_GET, loc_n) && put_byte(s, OP_I64_EXTEND_I32_U) &&
                 i64_const(s, 1) && put_byte(s, OP_I64_SUB) &&
                 i64_const(s, WB_COST_SIGN_STEP) && put_byte(s, OP_I64_MUL) &&
                 put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 1))) &&
               i32_const(s, mb + WB_OFF_IO_SIG) &&
               i32_const(s, mb + WB_OFF_IO_RING) &&
               op2(s, OP_LOCAL_GET, loc_n) &&
               op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
               op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
               op2(s, OP_LOCAL_GET, t + 3u) && put_byte(s, OP_I32_WRAP_I64) &&
               op2(s, OP_CALL, fb + WB_FN_BLSAG_SIGN_AT) &&
               put_byte(s, OP_I32_EQZ) &&
               put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
                 cr_alloc_none(s, st->local) &&
               put_byte(s, OP_ELSE) &&
                 cr_alloc_none(s, loc_cur) &&
                 op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, 3) && put_byte(s, OP_I32_ADD) &&
                 op2(s, OP_LOCAL_SET, loc_idx) &&
                 put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
                   op2(s, OP_LOCAL_GET, loc_idx) && i32_const(s, 1) && put_byte(s, OP_I32_SUB) &&
                   op2(s, OP_LOCAL_TEE, loc_idx) && i32_const(s, 5) && put_byte(s, OP_I32_SHL) &&
                   i32_const(s, mb + WB_OFF_IO_SIG) && put_byte(s, OP_I32_ADD) &&
                   op2(s, OP_LOCAL_SET, loc_dst) &&
                   i32_const(s, 32) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_SET, loc_elem) &&
                   cr_copy_u256_from_i32(s, loc_dst, loc_elem) &&
                   i32_const(s, 24) && op2(s, OP_CALL, FUNC_ALLOC) && op2(s, OP_LOCAL_TEE, loc_cell) &&
                   put_byte(s, OP_I32_WRAP_I64) && i64_const(s, 1) && memarg(s, OP_I64_STORE, 0) &&
                   op2(s, OP_LOCAL_GET, loc_cell) && put_byte(s, OP_I32_WRAP_I64) &&
                   op2(s, OP_LOCAL_GET, loc_elem) && memarg(s, OP_I64_STORE, 1) &&
                   op2(s, OP_LOCAL_GET, loc_cell) && put_byte(s, OP_I32_WRAP_I64) &&
                   op2(s, OP_LOCAL_GET, loc_cur) && memarg(s, OP_I64_STORE, 2) &&
                   op2(s, OP_LOCAL_GET, loc_cell) && op2(s, OP_LOCAL_SET, loc_cur) &&
                   op2(s, OP_LOCAL_GET, loc_idx) && op2(s, OP_BR_IF, 0) &&
                 put_byte(s, OP_END) &&
                 cr_alloc_some(s, loc_cur, st->local) &&
               put_byte(s, OP_END) &&
             put_byte(s, OP_END);

    case IR_CRYPTO_ZK_VERIFY_AT:
      return i64_const(s, 0) && op2(s, OP_LOCAL_SET, st->local) &&
             cr_unpack_ring(s, t, t) &&
             op2(s, OP_LOCAL_GET, loc_n) && put_byte(s, OP_I32_EQZ) &&
             op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, BLSAG_RING_MAX) && put_byte(s, OP_I32_GT_U) &&
             put_byte(s, OP_I32_OR) && put_byte(s, OP_I32_EQZ) &&
             put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
               op2(s, OP_LOCAL_GET, t + 3u) && op2(s, OP_LOCAL_SET, loc_cur) &&
               i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_idx) &&
               i32_const(s, mb + WB_OFF_IO_SIG) && op2(s, OP_LOCAL_SET, loc_dst) &&
               i32_const(s, 1) && op2(s, OP_LOCAL_SET, loc_ok) &&
               put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY) &&
               put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
                 op2(s, OP_LOCAL_GET, loc_idx) && op2(s, OP_LOCAL_GET, loc_n) && i32_const(s, 3) &&
                 put_byte(s, OP_I32_ADD) && put_byte(s, OP_I32_EQ) &&
                 put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
                   op2(s, OP_LOCAL_GET, loc_cur) && put_byte(s, OP_I32_WRAP_I64) &&
                   memarg(s, OP_I64_LOAD, 0) && i64_const(s, 0) && put_byte(s, OP_I64_NE) &&
                   put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
                     i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_ok) &&
                   put_byte(s, OP_END) &&
                   op2(s, OP_BR, 2) &&
                 put_byte(s, OP_END) &&
                 op2(s, OP_LOCAL_GET, loc_cur) && put_byte(s, OP_I32_WRAP_I64) &&
                 memarg(s, OP_I64_LOAD, 0) && put_byte(s, OP_I64_EQZ) &&
                 put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
                   i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_ok) &&
                   op2(s, OP_BR, 2) &&
                 put_byte(s, OP_END) &&
                 op2(s, OP_LOCAL_GET, loc_cur) && put_byte(s, OP_I32_WRAP_I64) &&
                 memarg(s, OP_I64_LOAD, 1) && op2(s, OP_LOCAL_SET, loc_elem) &&
                 cr_copy_u256_dyn(s, loc_elem, loc_dst, 0u) &&
                 op2(s, OP_LOCAL_GET, loc_dst) && i32_const(s, 32) && put_byte(s, OP_I32_ADD) &&
                 op2(s, OP_LOCAL_SET, loc_dst) &&
                 op2(s, OP_LOCAL_GET, loc_idx) && i32_const(s, 1) && put_byte(s, OP_I32_ADD) &&
                 op2(s, OP_LOCAL_SET, loc_idx) &&
                 op2(s, OP_LOCAL_GET, loc_cur) && put_byte(s, OP_I32_WRAP_I64) &&
                 memarg(s, OP_I64_LOAD, 2) && op2(s, OP_LOCAL_SET, loc_cur) &&
                 op2(s, OP_BR, 0) &&
               put_byte(s, OP_END) && put_byte(s, OP_END) &&
               op2(s, OP_LOCAL_GET, loc_ok) &&
               put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) &&
                 (s->meter == 0u ||
                  (op2(s, OP_GLOBAL_GET, 1) && i64_const(s, WB_COST_VERIFY_BASE) && put_byte(s, OP_I64_ADD) &&
                   op2(s, OP_LOCAL_GET, loc_n) && put_byte(s, OP_I64_EXTEND_I32_U) &&
                   i64_const(s, WB_COST_VERIFY_STEP) && put_byte(s, OP_I64_MUL) &&
                   put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 1))) &&
                 i32_const(s, mb + WB_OFF_IO_RING) &&
                 op2(s, OP_LOCAL_GET, loc_n) &&
                 op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
                 op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) &&
                 i32_const(s, mb + WB_OFF_IO_SIG) &&
                 op2(s, OP_CALL, fb + WB_FN_BLSAG_VERIFY_AT) &&
                 i32_const(s, 1) && put_byte(s, OP_I32_EQ) &&
                 put_byte(s, OP_I64_EXTEND_I32_U) && op2(s, OP_LOCAL_SET, st->local) &&
               put_byte(s, OP_END) &&
             put_byte(s, OP_END);
  }
  return 0;
}

static int emit_stmt(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  if (depth > WASM_DEPTH_MAX) return deep(s);
  switch (st->kind) {
    case IR_STMT_SET:
      return emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_SET, st->local);
    case IR_STMT_ALLOC:
      return emit_alloc(s, st, t, depth);
    case IR_STMT_IF: /* expr = 0: otherwise, else: body */
      return emit_expr(s, st->expr, t, depth + 1u) && put_byte(s, OP_I64_EQZ) && put_byte(s, OP_IF) &&
             put_byte(s, TYPE_EMPTY) && emit_block(s, &st->otherwise, t, depth + 1u) && put_byte(s, OP_ELSE) &&
             emit_block(s, &st->body, t, depth + 1u) && put_byte(s, OP_END);
    case IR_STMT_SWITCH:
      return emit_switch(s, st, t, depth);
    case IR_STMT_REPEAT:
      return emit_loop(s, st, 0, t, depth);
    case IR_STMT_WHILE:
      return emit_loop(s, st, 1, t, depth);
    case IR_STMT_RETURN:
      /* the two results: the status, then the value; S4 U3b: an Entry
         result gives the status as fields[0] */
      return (st->field_count == 0u ? i64_const(s, WASM_OK) : emit_expr(s, st->fields[0], t, depth)) &&
             emit_expr(s, st->expr, t, depth + 1u) && put_byte(s, OP_RETURN);
    case IR_STMT_CRYPTO:
      return emit_crypto(s, st, t, depth);
    case IR_STMT_STORE:
      return emit_expr(s, st->expr, t, depth + 1u) && put_byte(s, OP_I32_WRAP_I64) &&
             emit_expr(s, st->fields[0], t, depth + 1u) && memarg(s, OP_I64_STORE, st->local);
  }
  return 0;
}

/* S4 U2 (D5): with the meter, 1 before each statement (the unit of U1 D2). */
static int emit_block(Sink *s, const IrBlock *b, uint32_t t, unsigned depth) {
  size_t i;
  int ok = depth <= WASM_DEPTH_MAX || deep(s);
  for (i = 0; i < b->count && ok; i++)
    ok = (s->meter == 0u || meter_add(s, 1)) && emit_stmt(s, b->items[i], t, depth + 1u);
  return ok;
}

/* alloc (bytes : i32) -> i64: old := heap; heap := old + bytes; return old.
   The block fits: the memory holds the largest heap bound of the entries (the
   allocation bound pass, src/bound.c). No test, no growth and no trap. */
static int part_alloc(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 0) && op2(s, OP_GLOBAL_GET, 0) && op2(s, OP_GLOBAL_GET, 0) && op2(s, OP_LOCAL_GET, 0) &&
         put_byte(s, OP_I64_EXTEND_I32_U) && put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 0) && put_byte(s, OP_END);
}

/* S3 U6a part c (Q-S3-14): the Wasm parameters of one entry parameter: 1 for
   a Nat or Flag, 4 limbs (limb 0 first) for a U256 or Addr. */
static uint32_t scalar_width(IrScalar kind) {
  switch (kind) {
    case IR_SCALAR_NAT:
    case IR_SCALAR_FLAG:
      return 1;
    case IR_SCALAR_U256:
    case IR_SCALAR_ADDR:
      return 4;
  }
  return 1;
}

static uint32_t wasm_width(const IrFunc *fn) {
  uint32_t w = 0;
  size_t k;
  for (k = 0; k < fn->param_count; k++) w += scalar_width(fn->params[k]);
  return w;
}

/* T-5 (Q-S3-13): when the Wasm local W is above MAX, the call returns the
   typed refusal (1, K + 1). */
static int guard_above(Sink *s, uint32_t w, uint64_t max, size_t k) {
  return op2(s, OP_LOCAL_GET, w) && i64_const(s, max) && put_byte(s, OP_I64_GT_U) && put_byte(s, OP_IF) &&
         put_byte(s, TYPE_EMPTY) && i64_const(s, WASM_REFUSED) && i64_const(s, (uint64_t)k + 1u) &&
         put_byte(s, OP_RETURN) && put_byte(s, OP_END);
}

/* The decode of parameter K at the Wasm local W: a Flag is at most 1; an Addr
   has limb 3 = 0 and limb 2 at most 2^32 - 1 (160 bits). */
static int param_guard(Sink *s, IrScalar kind, uint32_t w, size_t k) {
  switch (kind) {
    case IR_SCALAR_NAT:
    case IR_SCALAR_U256:
      return 1;
    case IR_SCALAR_FLAG:
      return guard_above(s, w, 1, k);
    case IR_SCALAR_ADDR:
      return guard_above(s, w + 3u, 0, k) && guard_above(s, w + 2u, 0xffffffffu, k);
  }
  return 0;
}

/* S3 U6a part c (D6): copies a parameter from the Wasm local W to the Wasm
   local DST: a Nat or Flag as is, a word as the pointer to a new block of its
   four limbs (the steps of emit_alloc). */
static int param_copy(Sink *s, IrScalar kind, uint32_t w, uint32_t dst) {
  uint32_t n = scalar_width(kind);
  uint32_t j;
  int ok = (n == 1u ? op2(s, OP_LOCAL_GET, w) : (i32_const(s, 32) && op2(s, OP_CALL, FUNC_ALLOC))) && op2(s, OP_LOCAL_SET, dst);
  for (j = 0; n == 4u && j < 4u && ok; j++)
    ok = op2(s, OP_LOCAL_GET, dst) && put_byte(s, OP_I32_WRAP_I64) && op2(s, OP_LOCAL_GET, w + j) &&
         memarg(s, OP_I64_STORE, j);
  return ok;
}

/* S4 U3a (Q-S3-13): when env.budget_left gives less than NEED (the steps
   bound B of the entry), the call returns (2, B), `Underfunded B`. The
   compare is unsigned: the default budget 2^64 - 1 is the i64 value -1. */
static int budget_test(Sink *s, uint64_t need) {
  return op2(s, OP_CALL, FUNC_BUDGET) && i64_const(s, need) && put_byte(s, OP_I64_LT_U) && put_byte(s, OP_IF) &&
         put_byte(s, TYPE_EMPTY) && i64_const(s, WASM_UNDERFUNDED) && i64_const(s, need) && put_byte(s, OP_RETURN) &&
         put_byte(s, OP_END);
}

/* lower_entry ends each body with RETURN at the top level, and the stack is
   polymorphic after `return`, so the function end needs no filler. */
static int part_entry(Sink *s, const void *arg) {
  const IrFunc *fn = arg;
  uint32_t t = fn->local_count;
  uint32_t width = wasm_width(fn);
  uint32_t base = width == fn->param_count ? 0u : width;
  uint64_t locals = (uint64_t)(base == 0u ? fn->local_count - fn->param_count : fn->local_count) +
                    (s->uses_bn254 ? 7u : 3u);
  uint32_t w = 0;
  size_t k;
  int ok;
  s->base = 0;
  /* S4 U2 (D4, Q-S4-U2-1 (a)): with the meter, the first code sets $steps to
     1 + P, before the heap reset and the parameter guards. S4 U3a (D4): then
     the budget test, before the heap reset. S6 U3: when uses_bn254, add +4 i64
     and 4 i32 scratch locals (plain/gov-only modules stay byte-identical). */
  ok = put_uleb(s, s->uses_bn254 ? 2u : 1u) && put_uleb(s, locals) && put_byte(s, TYPE_I64) &&
       (!s->uses_bn254 || (put_uleb(s, 4) && put_byte(s, TYPE_I32))) &&
       (s->meter == 0u || (i64_const(s, 1u + (uint64_t)fn->param_count) && op2(s, OP_GLOBAL_SET, 1))) &&
       budget_test(s, fn->steps) && i64_const(s, s->heap_base) && op2(s, OP_GLOBAL_SET, 0);
  for (k = 0; k < fn->param_count && ok; k++) {
    ok = param_guard(s, fn->params[k], w, k);
    w += scalar_width(fn->params[k]);
  }
  /* S3 U6a part c (D6): with a word parameter, IR local I is the Wasm local
     BASE + I, and the prologue copies each parameter to its IR local. */
  for (k = 0, w = 0; base != 0u && k < fn->param_count && ok; k++) {
    ok = param_copy(s, fn->params[k], w, base + (uint32_t)k);
    w += scalar_width(fn->params[k]);
  }
  s->base = base;
  ok = ok && emit_block(s, &fn->body, t, 0) && put_byte(s, OP_END);
  s->base = 0;
  return ok;
}

/* S5 U4c (D3), S6 U3: unified linear-memory bases for plain / gov / bn254 / gov+bn254. */
static uint32_t wf_mem_base(const IrProgram *prog) {
  return prog->heap_base != 0u ? (uint32_t)WF_AM_MEM_BASE : 0u;
}

static uint32_t bn_mem_base(const IrProgram *prog) {
  return prog->heap_base != 0u ? (uint32_t)WF_AM_HEAP : (uint32_t)WF_MEM_BYTES;
}

static uint64_t heap_start(const IrProgram *prog) {
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  if (prog->stateful) return prog->state_base + prog->state_bytes;
  if (gov && bn) return (uint64_t)WF_AM_HEAP + (uint64_t)WB_MEM_BYTES;
  if (gov) return (uint64_t)WF_AM_HEAP;
  if (bn) return (uint64_t)WF_MEM_BYTES + (uint64_t)WB_MEM_BYTES;
  return 0u;
}

static int name_clashes(const IrProgram *prog, const char *name) {
  size_t i;
  for (i = 0; i < prog->func_count; i++) {
    if (strcmp(prog->funcs[i].name, name) == 0)
      return 1;
  }
  return 0;
}

static int amend_clashes(const IrProgram *prog) {
  size_t i;
  for (i = 0; i < prog->func_count; i++) {
    if (strcmp(prog->funcs[i].name, "amend") == 0 ||
        strcmp(prog->funcs[i].name, "amend_buf") == 0)
      return 1;
  }
  return 0;
}

static int put_bytes_raw(Sink *s, const unsigned char *buf, size_t n) {
  size_t i;
  int ok = 1;
  for (i = 0; i < n && ok; i++) ok = put_byte(s, buf[i]);
  return ok;
}

static int mem_op(Sink *s, unsigned op, unsigned align, uint32_t off) {
  return put_byte(s, op) && put_uleb(s, align) && put_uleb(s, off);
}

/* S5 U4c (D7): if top-of-stack i32 is non-zero, return (WASM_REFUSED, code). */
static int am_refuse_if(Sink *s, uint64_t code) {
  return put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) && i64_const(s, WASM_REFUSED) &&
         i64_const(s, code) && put_byte(s, OP_RETURN) && put_byte(s, OP_END);
}

/* Zero NBYTES (positive multiple of 8) at constant ADDR using i32 local LOC_I. */
static int am_zero_u64(Sink *s, uint32_t addr, uint32_t nbytes, uint32_t loc_i) {
  return i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_i) &&
         put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         i32_const(s, addr) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         i64_const(s, 0) && mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
         op2(s, OP_LOCAL_GET, loc_i) && i32_const(s, 8) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_TEE, loc_i) && i32_const(s, nbytes) && put_byte(s, OP_I32_LT_U) &&
         op2(s, OP_BR_IF, 0) && put_byte(s, OP_END);
}

/* Copy NBYTES (> 0) from constant SRC to constant DST using i32 local LOC_I. */
static int am_copy_bytes(Sink *s, uint32_t dst, uint32_t src, uint32_t nbytes, uint32_t loc_i) {
  return i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_i) &&
         put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         i32_const(s, dst) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         i32_const(s, src) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         mem_op(s, OP_I32_LOAD8_U, 0, 0) && mem_op(s, OP_I32_STORE8, 0, 0) &&
         op2(s, OP_LOCAL_GET, loc_i) && i32_const(s, 1) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_TEE, loc_i) && i32_const(s, nbytes) && put_byte(s, OP_I32_LT_U) &&
         op2(s, OP_BR_IF, 0) && put_byte(s, OP_END);
}

/* Write constant byte string STR[0..LEN-1] to DST. */
static int am_store_str(Sink *s, uint32_t dst, const char *str, size_t len) {
  size_t k;
  int ok = 1;
  for (k = 0; k < len && ok; k++) {
    ok = i32_const(s, dst + (uint32_t)k) && i32_const(s, (unsigned char)str[k]) &&
         mem_op(s, OP_I32_STORE8, 0, 0);
  }
  return ok;
}

/* Write i64 local LOC64 as 8 big-endian bytes to constant DST. */
static int am_store_be64(Sink *s, uint32_t dst, uint32_t loc64) {
  unsigned k;
  int ok = 1;
  for (k = 0; k < 8u && ok; k++) {
    unsigned sh = 56u - 8u * k;
    ok = i32_const(s, dst + k) && op2(s, OP_LOCAL_GET, loc64) &&
         (sh == 0u || (i64_const(s, sh) && put_byte(s, OP_I64_SHR_U))) &&
         mem_op(s, OP_I64_STORE8, 0, 0);
  }
  return ok;
}

/* Write low 32 bits of i64 local LOC64 as 4 big-endian bytes to constant DST. */
static int am_store_be32_from64(Sink *s, uint32_t dst, uint32_t loc64) {
  unsigned k;
  int ok = 1;
  for (k = 0; k < 4u && ok; k++) {
    unsigned sh = 24u - 8u * k;
    ok = i32_const(s, dst + k) && op2(s, OP_LOCAL_GET, loc64) &&
         (sh == 0u || (i64_const(s, sh) && put_byte(s, OP_I64_SHR_U))) &&
         mem_op(s, OP_I64_STORE8, 0, 0);
  }
  return ok;
}

/* Copy 32-byte SHA-256 H0 from wf blob into WF_AM_ST (both 8-aligned). */
static int am_sha_init(Sink *s) {
  uint32_t k;
  int ok = 1;
  for (k = 0; k < 32u && ok; k += 8u) {
    ok = i32_const(s, WF_AM_ST + k) &&
         i32_const(s, WF_AM_MEM_BASE + WF_OFF_SHA_H0 + k) &&
         mem_op(s, OP_I64_LOAD, ALIGN_WORD, 0) &&
         mem_op(s, OP_I64_STORE, ALIGN_WORD, 0);
  }
  return ok;
}

/* Write 8 u32-LE state words from WF_AM_ST as 32 big-endian bytes to DST. */
static int am_sha_final(Sink *s, uint32_t dst, uint32_t loc_i, uint32_t loc_w) {
  return i32_const(s, 0) && op2(s, OP_LOCAL_SET, loc_i) &&
         put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         i32_const(s, WF_AM_ST) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         mem_op(s, OP_I32_LOAD, 2, 0) && op2(s, OP_LOCAL_SET, loc_w) &&
         i32_const(s, dst) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_GET, loc_w) && i32_const(s, 24) && put_byte(s, OP_I32_SHR_U) &&
         mem_op(s, OP_I32_STORE8, 0, 0) &&
         i32_const(s, dst + 1u) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_GET, loc_w) && i32_const(s, 16) && put_byte(s, OP_I32_SHR_U) &&
         mem_op(s, OP_I32_STORE8, 0, 0) &&
         i32_const(s, dst + 2u) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_GET, loc_w) && i32_const(s, 8) && put_byte(s, OP_I32_SHR_U) &&
         mem_op(s, OP_I32_STORE8, 0, 0) &&
         i32_const(s, dst + 3u) && op2(s, OP_LOCAL_GET, loc_i) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_GET, loc_w) &&
         mem_op(s, OP_I32_STORE8, 0, 0) &&
         op2(s, OP_LOCAL_GET, loc_i) && i32_const(s, 4) && put_byte(s, OP_I32_ADD) &&
         op2(s, OP_LOCAL_TEE, loc_i) && i32_const(s, 32) && put_byte(s, OP_I32_LT_U) &&
         op2(s, OP_BR_IF, 0) && put_byte(s, OP_END);
}

/* S5 U4c (D7, D8): zero-trap live self-amendment entry () -> (i64, i64). */
static int part_amend(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  uint64_t fb = FUNC_ENTRY + prog->func_count;
  enum {
    L_EPOCH = 0,
    L_RULESET = 1,
    L_T = 2,
    L_N = 3,
    L_PC = 4,
    L_CUR = 5,
    L_I = 6,
    L_J = 7,
    L_NB = 8,
    L_LEN = 9,
    L_W = 10
  };
  int ok;
  s->base = 0;
  /* 2 local groups: 6 i64 (0..5) and 5 i32 (6..10). */
  ok = put_uleb(s, 2) &&
       put_uleb(s, 6) && put_byte(s, TYPE_I64) &&
       put_uleb(s, 5) && put_byte(s, TYPE_I32);

  /* 1. Meter prologue ($steps := 1) and budget test -> (2, WF_AMEND_COST). */
  ok = ok && (s->meter == 0u || (i64_const(s, 1) && op2(s, OP_GLOBAL_SET, 1))) &&
       budget_test(s, WF_AMEND_COST);

  /* Load packet header fields from WF_AM_BUF. */
  ok = ok &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_EPOCH) && mem_op(s, OP_I64_LOAD, ALIGN_WORD, 0) &&
       op2(s, OP_LOCAL_SET, L_EPOCH) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_RULESET) && mem_op(s, OP_I64_LOAD, ALIGN_WORD, 0) &&
       op2(s, OP_LOCAL_SET, L_RULESET) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_T) && mem_op(s, OP_I64_LOAD32_U, 2, 0) &&
       op2(s, OP_LOCAL_SET, L_T) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_N) && mem_op(s, OP_I64_LOAD32_U, 2, 0) &&
       op2(s, OP_LOCAL_SET, L_N) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_PC) && mem_op(s, OP_I64_LOAD32_U, 2, 0) &&
       op2(s, OP_LOCAL_SET, L_PC);

  /* 2. c1: next_epoch != slot.epoch + 1 || slot.epoch == -1 -> (1, 1). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       i32_const(s, 8u * (uint32_t)GOV_W_EPOCH) && mem_op(s, OP_I64_LOAD, ALIGN_WORD, 0) &&
       op2(s, OP_LOCAL_TEE, L_CUR) && i64_const(s, ~(uint64_t)0) && put_byte(s, OP_I64_EQ) &&
       op2(s, OP_LOCAL_GET, L_EPOCH) && op2(s, OP_LOCAL_GET, L_CUR) && i64_const(s, 1) &&
       put_byte(s, OP_I64_ADD) && put_byte(s, OP_I64_NE) && put_byte(s, OP_I32_OR) &&
       am_refuse_if(s, 1);

  /* 3. c2: t < 2 -> (1, 2). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       op2(s, OP_LOCAL_GET, L_T) && i64_const(s, 2) && put_byte(s, OP_I64_LT_U) &&
       am_refuse_if(s, 2);

  /* 4. c3: n > 64 || t > n -> (1, 3). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       op2(s, OP_LOCAL_GET, L_N) && i64_const(s, GOV_MAX_MEMBERS) && put_byte(s, OP_I64_GT_U) &&
       op2(s, OP_LOCAL_GET, L_T) && op2(s, OP_LOCAL_GET, L_N) && put_byte(s, OP_I64_GT_U) &&
       put_byte(s, OP_I32_OR) && am_refuse_if(s, 3);

  /* 5. c4: 2 * t <= n -> (1, 4). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       op2(s, OP_LOCAL_GET, L_T) && op2(s, OP_LOCAL_GET, L_T) && put_byte(s, OP_I64_ADD) &&
       op2(s, OP_LOCAL_GET, L_N) && put_byte(s, OP_I64_LE_U) && am_refuse_if(s, 4);

  /* 6. c5: ruleset >= slot.rulesets -> (1, 5). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       op2(s, OP_LOCAL_GET, L_RULESET) &&
       i32_const(s, 8u * (uint32_t)GOV_W_RULESETS) && mem_op(s, OP_I64_LOAD, ALIGN_WORD, 0) &&
       put_byte(s, OP_I64_GE_U) && am_refuse_if(s, 5);

  /* 7. c6: param_count > 64 -> (1, 6). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       op2(s, OP_LOCAL_GET, L_PC) && i64_const(s, GOV_MAX_PARAMS) && put_byte(s, OP_I64_GT_U) &&
       am_refuse_if(s, 6);

  /* 8. c7: secp_decompress new group key -> (1, 7). */
  ok = ok && (s->meter == 0u || meter_add(s, WF_DEC_STEPS)) &&
       i32_const(s, WF_AM_PT) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_GROUP) &&
       i32_const(s, WF_AM_MEM_BASE + WF_OFF_MOD_FP) &&
       op2(s, OP_CALL, fb + WF_FN_SECP_DECOMPRESS) &&
       put_byte(s, OP_I32_EQZ) && am_refuse_if(s, 7);

  /* 9. Canonical constitution_hash -> WF_AM_CHASH. */
  ok = ok && am_zero_u64(s, WF_AM_PRE, 2176u, L_I) &&
       am_store_str(s, WF_AM_PRE + 0u, "bylaw-const-v1", 14u) &&
       am_store_be64(s, WF_AM_PRE + 14u, L_EPOCH) &&
       am_store_be32_from64(s, WF_AM_PRE + 22u, L_T) &&
       am_store_be32_from64(s, WF_AM_PRE + 26u, L_N) &&
       am_copy_bytes(s, WF_AM_PRE + 30u, WF_AM_BUF + WF_AM_OFF_GROUP, 33u, L_I) &&
       am_copy_bytes(s, WF_AM_PRE + 63u, WF_AM_BUF + WF_AM_OFF_MHASH, 32u, L_I) &&
       am_store_be64(s, WF_AM_PRE + 95u, L_RULESET) &&
       am_store_be32_from64(s, WF_AM_PRE + 103u, L_PC);

  /* Copy 32 * pc param bytes from WF_AM_BUF + WF_AM_OFF_PARAMS to WF_AM_PRE + 107. */
  ok = ok && op2(s, OP_LOCAL_GET, L_PC) && put_byte(s, OP_I32_WRAP_I64) &&
       i32_const(s, 5) && put_byte(s, OP_I32_SHL) && op2(s, OP_LOCAL_SET, L_W) &&
       i32_const(s, 0) && op2(s, OP_LOCAL_SET, L_I) &&
       put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY) &&
       put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
       op2(s, OP_LOCAL_GET, L_I) && op2(s, OP_LOCAL_GET, L_W) && put_byte(s, OP_I32_GE_U) &&
       op2(s, OP_BR_IF, 1) &&
       i32_const(s, WF_AM_PRE + 107u) && op2(s, OP_LOCAL_GET, L_I) && put_byte(s, OP_I32_ADD) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_PARAMS) && op2(s, OP_LOCAL_GET, L_I) &&
       put_byte(s, OP_I32_ADD) &&
       mem_op(s, OP_I64_LOAD, 0, 0) && mem_op(s, OP_I64_STORE, 0, 0) &&
       op2(s, OP_LOCAL_GET, L_I) && i32_const(s, 8) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_SET, L_I) && op2(s, OP_BR, 0) &&
       put_byte(s, OP_END) && put_byte(s, OP_END);

  /* Pad constitution preimage: 0x80 at L_LEN = 107 + 32*pc; nb = (L_LEN + 72) >> 6. */
  ok = ok && i32_const(s, 107) && op2(s, OP_LOCAL_GET, L_W) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_SET, L_LEN) &&
       i32_const(s, WF_AM_PRE) && op2(s, OP_LOCAL_GET, L_LEN) && put_byte(s, OP_I32_ADD) &&
       i32_const(s, 0x80) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       op2(s, OP_LOCAL_GET, L_LEN) && i32_const(s, 72) && put_byte(s, OP_I32_ADD) &&
       i32_const(s, 6) && put_byte(s, OP_I32_SHR_U) && op2(s, OP_LOCAL_SET, L_NB) &&
       op2(s, OP_LOCAL_GET, L_LEN) && i32_const(s, 3) && put_byte(s, OP_I32_SHL) &&
       op2(s, OP_LOCAL_SET, L_W) &&
       i32_const(s, WF_AM_PRE - 4u) &&
       op2(s, OP_LOCAL_GET, L_NB) && i32_const(s, 6) && put_byte(s, OP_I32_SHL) &&
       put_byte(s, OP_I32_ADD) && op2(s, OP_LOCAL_SET, L_J) &&
       op2(s, OP_LOCAL_GET, L_J) && op2(s, OP_LOCAL_GET, L_W) && i32_const(s, 24) &&
       put_byte(s, OP_I32_SHR_U) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       op2(s, OP_LOCAL_GET, L_J) && op2(s, OP_LOCAL_GET, L_W) && i32_const(s, 16) &&
       put_byte(s, OP_I32_SHR_U) && mem_op(s, OP_I32_STORE8, 0, 1) &&
       op2(s, OP_LOCAL_GET, L_J) && op2(s, OP_LOCAL_GET, L_W) && i32_const(s, 8) &&
       put_byte(s, OP_I32_SHR_U) && mem_op(s, OP_I32_STORE8, 0, 2) &&
       op2(s, OP_LOCAL_GET, L_J) && op2(s, OP_LOCAL_GET, L_W) &&
       mem_op(s, OP_I32_STORE8, 0, 3);

  /* Dynamic meter +L_NB, then stream L_NB SHA-256 blocks -> WF_AM_CHASH. */
  ok = ok && (s->meter == 0u ||
              (op2(s, OP_GLOBAL_GET, 1) && op2(s, OP_LOCAL_GET, L_NB) &&
               put_byte(s, OP_I64_EXTEND_I32_U) && put_byte(s, OP_I64_ADD) &&
               op2(s, OP_GLOBAL_SET, 1))) &&
       am_sha_init(s) &&
       i32_const(s, 0) && op2(s, OP_LOCAL_SET, L_I) &&
       put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
       i32_const(s, WF_AM_ST) &&
       i32_const(s, WF_AM_PRE) && op2(s, OP_LOCAL_GET, L_I) && i32_const(s, 6) &&
       put_byte(s, OP_I32_SHL) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_CALL, fb + WF_FN_SHA256_BLOCK) &&
       op2(s, OP_LOCAL_GET, L_I) && i32_const(s, 1) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_TEE, L_I) && op2(s, OP_LOCAL_GET, L_NB) && put_byte(s, OP_I32_LT_U) &&
       op2(s, OP_BR_IF, 0) && put_byte(s, OP_END) &&
       am_sha_final(s, WF_AM_CHASH, L_I, L_W);

  /* 10. Canonical amend_msg -> WF_AM_MSG (86 bytes, 2 blocks, bitlen 688 = 0x02B0). */
  ok = ok && am_zero_u64(s, WF_AM_MPRE, 128u, L_I) &&
       am_store_str(s, WF_AM_MPRE + 0u, "bylaw-amend-v1", 14u) &&
       am_copy_bytes(s, WF_AM_MPRE + 14u, GOV_AT_HASH, 32u, L_I) &&
       am_store_be64(s, WF_AM_MPRE + 46u, L_EPOCH) &&
       am_copy_bytes(s, WF_AM_MPRE + 54u, WF_AM_CHASH, 32u, L_I) &&
       i32_const(s, WF_AM_MPRE + 86u) && i32_const(s, 0x80) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       i32_const(s, WF_AM_MPRE + 126u) && i32_const(s, 0x02) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       i32_const(s, WF_AM_MPRE + 127u) && i32_const(s, 0xB0) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       (s->meter == 0u || meter_add(s, 2)) &&
       am_sha_init(s) &&
       i32_const(s, WF_AM_ST) && i32_const(s, WF_AM_MPRE) &&
       op2(s, OP_CALL, fb + WF_FN_SHA256_BLOCK) &&
       i32_const(s, WF_AM_ST) && i32_const(s, WF_AM_MPRE + 64u) &&
       op2(s, OP_CALL, fb + WF_FN_SHA256_BLOCK) &&
       am_sha_final(s, WF_AM_MSG, L_I, L_W);

  /* 11. c8: frost_verify against CURRENT slot group key -> (1, 8). */
  ok = ok && (s->meter == 0u || meter_add(s, WF_VERIFY_STEPS)) &&
       i32_const(s, GOV_AT_GROUP) &&
       i32_const(s, WF_AM_MSG) &&
       i32_const(s, 32) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_SIG) &&
       op2(s, OP_CALL, fb + WF_FN_FROST_VERIFY) &&
       put_byte(s, OP_I32_EQZ) && am_refuse_if(s, 8);

  /* 12. Commit slot (only after all 8 checks pass; GOV_W_RULESETS unchanged). */
  ok = ok && (s->meter == 0u || meter_add(s, 1)) &&
       i32_const(s, 8u * (uint32_t)GOV_W_EPOCH) && op2(s, OP_LOCAL_GET, L_EPOCH) &&
       mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
       i32_const(s, 8u * (uint32_t)GOV_W_RULESET) && op2(s, OP_LOCAL_GET, L_RULESET) &&
       mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
       i32_const(s, 8u * (uint32_t)GOV_W_PARAM_COUNT) && op2(s, OP_LOCAL_GET, L_PC) &&
       mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
       i32_const(s, 8u * (uint32_t)GOV_W_T) && op2(s, OP_LOCAL_GET, L_T) &&
       mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
       i32_const(s, 8u * (uint32_t)GOV_W_N) && op2(s, OP_LOCAL_GET, L_N) &&
       mem_op(s, OP_I64_STORE, ALIGN_WORD, 0) &&
       am_copy_bytes(s, GOV_AT_GROUP, WF_AM_BUF + WF_AM_OFF_GROUP, 33u, L_I) &&
       am_copy_bytes(s, GOV_AT_MEMBERS_HASH, WF_AM_BUF + WF_AM_OFF_MHASH, 32u, L_I) &&
       am_copy_bytes(s, GOV_AT_HASH, WF_AM_CHASH, 32u, L_I) &&
       am_zero_u64(s, GOV_AT_PARAMS, 2048u, L_I);

  /* Byte-reverse each active param (BE -> limb-LE) into GOV_AT_PARAMS. */
  ok = ok && op2(s, OP_LOCAL_GET, L_PC) && put_byte(s, OP_I32_WRAP_I64) &&
       i32_const(s, 5) && put_byte(s, OP_I32_SHL) && op2(s, OP_LOCAL_SET, L_W) &&
       i32_const(s, 0) && op2(s, OP_LOCAL_SET, L_I) &&
       put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY) &&
       put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
       op2(s, OP_LOCAL_GET, L_I) && op2(s, OP_LOCAL_GET, L_W) && put_byte(s, OP_I32_GE_U) &&
       op2(s, OP_BR_IF, 1) &&
       i32_const(s, 0) && op2(s, OP_LOCAL_SET, L_J) &&
       put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
       i32_const(s, GOV_AT_PARAMS) && op2(s, OP_LOCAL_GET, L_I) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_GET, L_J) && put_byte(s, OP_I32_ADD) &&
       i32_const(s, WF_AM_BUF + WF_AM_OFF_PARAMS + 31u) && op2(s, OP_LOCAL_GET, L_I) &&
       put_byte(s, OP_I32_ADD) && op2(s, OP_LOCAL_GET, L_J) && put_byte(s, OP_I32_SUB) &&
       mem_op(s, OP_I32_LOAD8_U, 0, 0) && mem_op(s, OP_I32_STORE8, 0, 0) &&
       op2(s, OP_LOCAL_GET, L_J) && i32_const(s, 1) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_TEE, L_J) && i32_const(s, 32) && put_byte(s, OP_I32_LT_U) &&
       op2(s, OP_BR_IF, 0) && put_byte(s, OP_END) &&
       op2(s, OP_LOCAL_GET, L_I) && i32_const(s, 32) && put_byte(s, OP_I32_ADD) &&
       op2(s, OP_LOCAL_SET, L_I) && op2(s, OP_BR, 0) &&
       put_byte(s, OP_END) && put_byte(s, OP_END);

  /* Return (0, next_epoch). */
  return ok && i64_const(s, WASM_OK) && op2(s, OP_LOCAL_GET, L_EPOCH) && put_byte(s, OP_END);
}

static int part_types(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  int need_wf = gov || bn;
  uint64_t extra = (need_wf ? (uint64_t)WF_FUNC_COUNT : 0u) +
                   (gov ? 1u : 0u) +
                   (bn ? (uint64_t)WB_FUNC_COUNT : 0u);
  size_t i;
  size_t k;
  /* S4 U3a (D1): type 0 is the import () -> i64, type 1 the allocator. */
  int ok = put_uleb(s, 2u + prog->func_count + extra) &&
           put_byte(s, TYPE_FUNC) && put_uleb(s, 0) && put_uleb(s, 1) && put_byte(s, TYPE_I64) &&
           put_byte(s, TYPE_FUNC) && put_uleb(s, 1) && put_byte(s, TYPE_I32) && put_uleb(s, 1) &&
           put_byte(s, TYPE_I64);
  for (i = 0; i < prog->func_count && ok; i++) {
    ok = put_byte(s, TYPE_FUNC) && put_uleb(s, wasm_width(&prog->funcs[i]));
    for (k = 0; k < wasm_width(&prog->funcs[i]) && ok; k++) ok = put_byte(s, TYPE_I64);
    ok = ok && put_uleb(s, 2) && put_byte(s, TYPE_I64) && put_byte(s, TYPE_I64);
  }
  if (need_wf && ok) {
    unsigned char tbuf[512];
    WfBuf wb = {tbuf, 0, sizeof tbuf, 1};
    ok = wf_types(&wb) && put_bytes_raw(s, wb.p, wb.len);
  }
  if (gov && ok) {
    ok = put_byte(s, TYPE_FUNC) && put_uleb(s, 0) && put_uleb(s, 2) &&
         put_byte(s, TYPE_I64) && put_byte(s, TYPE_I64);
  }
  if (bn && ok) {
    unsigned char tbuf[512];
    WfBuf wb = {tbuf, 0, sizeof tbuf, 1};
    ok = wb_types(&wb) && put_bytes_raw(s, wb.p, wb.len);
  }
  return ok;
}

/* S4 U3a (D2): the one import, function 0: env.budget_left, type 0. */
static int part_imports(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 1) && put_name(s, "env") && put_name(s, "budget_left") && put_byte(s, 0) && put_uleb(s, 0);
}

static int part_functions(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  int need_wf = gov || bn;
  uint64_t extra = (need_wf ? (uint64_t)WF_FUNC_COUNT : 0u) +
                   (gov ? 1u : 0u) +
                   (bn ? (uint64_t)WB_FUNC_COUNT : 0u);
  unsigned t0 = 2u + (unsigned)prog->func_count;
  unsigned k;
  size_t i;
  int ok = put_uleb(s, 1u + prog->func_count + extra);
  for (i = 0; i <= prog->func_count && ok; i++) ok = put_uleb(s, FUNC_ALLOC + i); /* S4 U3a: function I, type I */
  if (need_wf && ok) {
    for (k = 0; k < WF_FUNC_COUNT && ok; k++) ok = put_uleb(s, wf_func_type(k, t0));
  }
  if (gov && ok) {
    ok = put_uleb(s, t0 + (unsigned)WF_FUNC_COUNT);
  }
  if (bn && ok) {
    unsigned bt0 = t0 + (unsigned)WF_FUNC_COUNT + (gov ? 1u : 0u);
    for (k = 0; k < WB_FUNC_COUNT && ok; k++) ok = put_uleb(s, wb_func_type(k, bt0));
  }
  return ok;
}

/* The memory: minimum = maximum = the pages that hold the largest heap bound
   of the entries (the allocation bound pass, src/bound.c). It does not grow. */
static int part_memory(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  uint64_t bytes = 0;
  uint64_t pages;
  size_t k;
  for (k = 0; k < prog->func_count; k++)
    bytes = prog->funcs[k].heap_bytes > bytes ? prog->funcs[k].heap_bytes : bytes;
  pages = (bytes + heap_start(prog) + 65535u) >> 16;
  return put_uleb(s, 1) && put_byte(s, 1) && put_uleb(s, pages) && put_uleb(s, pages);
}

static int put_global(Sink *s, unsigned mut, uint64_t value) {
  return put_byte(s, TYPE_I64) && put_byte(s, mut) && i64_const(s, value) && put_byte(s, OP_END);
}

/* Global 0: the heap pointer. S4 U2 (D3): with the meter, global 1 ($steps),
   a mutable i64 with the start value 0. S4 U4 (Q-S4-2 (a)): global
   1 + meter + K is the immutable i64 bound of entry K (`NAME$cost`).
   S5 U4c (D5): when governed, +2 immutable globals: amend$cost (i64) and amend_buf (i32). */
static int part_global(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  int gov = prog->heap_base != 0u;
  int st = prog->stateful != 0;
  size_t i;
  int ok = put_uleb(s, 1u + s->meter + prog->func_count + (gov ? 2u : 0u) + (st ? 2u : 0u)) &&
           put_global(s, 1, 0) && (s->meter == 0u || put_global(s, 1, 0));
  for (i = 0; i < prog->func_count && ok; i++) ok = put_global(s, 0, prog->funcs[i].steps);
  if (gov && ok) {
    ok = put_global(s, 0, WF_AMEND_COST) &&
         put_byte(s, TYPE_I32) && put_byte(s, 0) && i32_const(s, WF_AM_BUF) && put_byte(s, OP_END);
  }
  if (st && ok) {
    ok = put_byte(s, TYPE_I32) && put_byte(s, 0) && i32_const(s, (uint32_t)prog->state_base) &&
         put_byte(s, OP_END) &&
         put_byte(s, TYPE_I32) && put_byte(s, 0) &&
         i32_const(s, (uint32_t)(prog->state_base + CONTRACT_ENV_BYTES)) && put_byte(s, OP_END);
  }
  return ok;
}

static int part_exports(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  const char *memory_name = "memory";
  int gov = prog->heap_base != 0u;
  int st = prog->stateful != 0;
  size_t i;
  /* S4 U2 (D3): + `$steps`. S4 U4 (Q-S4-2 (a)): + `NAME$cost` per entry.
     S5 U4c (D5): + `amend`, `amend_buf`, `amend$cost` when governed.
     S6 U5 (D4): + `env_buf`, `out_buf` when stateful. */
  int ok = put_uleb(s, 2u * prog->func_count + 1u + s->meter + (gov ? 3u : 0u) + (st ? 2u : 0u));
  for (i = 0; i < prog->func_count && ok; i++) {
    const char *name = prog->funcs[i].name;
    /* '$' cannot occur in a source identifier. */
    if (strcmp(name, "memory") == 0) memory_name = "$memory";
    ok = put_name(s, name) && put_byte(s, 0) && put_uleb(s, FUNC_ENTRY + i);
  }
  /* S3 U6a part c (D7): the memory, where a word result is (Q-S3-14). S4 U2
     (D3): with the meter, then `$steps`, kind 3 (global), index 1. */
  ok = ok && put_name(s, memory_name) && put_byte(s, 2) && put_uleb(s, 0) &&
       (s->meter == 0u || (put_name(s, "$steps") && put_byte(s, 3) && put_uleb(s, 1)));
  /* S4 U4 (Q-S4-2 (a)): `NAME$cost`, kind 3 (global), index 1 + meter + K. */
  for (i = 0; i < prog->func_count && ok; i++)
    ok = put_cost_name(s, prog->funcs[i].name) && put_byte(s, 3) && put_uleb(s, 1u + s->meter + i);
  if (gov && ok) {
    int clash = amend_clashes(prog);
    uint64_t g_ac = 1u + (uint64_t)s->meter + (uint64_t)prog->func_count;
    ok = put_name(s, clash ? "$amend" : "amend") && put_byte(s, 0) &&
         put_uleb(s, FUNC_ENTRY + prog->func_count + WF_FUNC_COUNT) &&
         put_name(s, clash ? "$amend_buf" : "amend_buf") && put_byte(s, 3) &&
         put_uleb(s, g_ac + 1u) &&
         put_name(s, clash ? "$amend$cost" : "amend$cost") && put_byte(s, 3) &&
         put_uleb(s, g_ac);
  }
  if (st && ok) {
    uint64_t g_env = 1u + (uint64_t)s->meter + (uint64_t)prog->func_count + (gov ? 2u : 0u);
    const char *env_name = name_clashes(prog, "env_buf") ? "$env_buf" : "env_buf";
    const char *out_name = name_clashes(prog, "out_buf") ? "$out_buf" : "out_buf";
    ok = put_name(s, env_name) && put_byte(s, 3) && put_uleb(s, g_env) &&
         put_name(s, out_name) && put_byte(s, 3) && put_uleb(s, g_env + 1u);
  }
  return ok;
}

static int part_code(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  int need_wf = gov || bn;
  uint64_t extra = (need_wf ? (uint64_t)WF_FUNC_COUNT : 0u) +
                   (gov ? 1u : 0u) +
                   (bn ? (uint64_t)WB_FUNC_COUNT : 0u);
  size_t i;
  int ok = put_uleb(s, 1u + prog->func_count + extra) && sized(s, part_alloc, NULL);
  for (i = 0; i < prog->func_count && ok; i++) ok = sized(s, part_entry, &prog->funcs[i]);
  if (need_wf && ok) {
    unsigned char *cbuf = malloc(65536u);
    if (cbuf == NULL) {
      fputs("langc: OOM: cannot allocate the crypto code buffer\n", s->err);
      return 0;
    }
    {
      WfBuf wb = {cbuf, 0, 65536u, 1};
      uint32_t fb = (uint32_t)(FUNC_ENTRY + prog->func_count);
      uint32_t tb = (uint32_t)(2u + prog->func_count);
      int built = wf_code(&wb, fb, tb, wf_mem_base(prog));
      if (!built)
        fputs("langc: INTERNAL: the FROST verifier code does not fit in 65536 bytes\n", s->err);
      ok = built && put_bytes_raw(s, wb.p, wb.len);
    }
    if (gov && ok) ok = sized(s, part_amend, prog);
    if (bn && ok) {
      WfBuf bb = {cbuf, 0, 65536u, 1};
      uint32_t wf_fb = (uint32_t)(FUNC_ENTRY + prog->func_count);
      uint32_t bn_fb = wf_fb + (uint32_t)WF_FUNC_COUNT + (gov ? 1u : 0u);
      int built = wb_code(&bb, bn_fb, wf_fb, wf_mem_base(prog), bn_mem_base(prog));
      if (!built)
        fputs("langc: INTERNAL: the BN254 crypto code does not fit in 65536 bytes\n", s->err);
      ok = built && put_bytes_raw(s, bb.p, bb.len);
    }
    free(cbuf);
  }
  return ok;
}

/* S5 U4a (D6), U4c (D4), S6 U3: Section 11 active data segments (no DataCount id 12).
   Segment 0 at offset 0 holds optional gov slot followed by wf_data; when
   uses_bn254, segment 1 at bn_mem_base holds wb_data. */
static int part_data(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  int st = prog->stateful != 0;
  int need_wf = gov || bn;
  unsigned char wf_blob[WF_DATA_BYTES];
  unsigned char bn_blob[WB_DATA_BYTES];
  uint64_t segs = (need_wf ? (bn ? 2u : 1u) : 0u) + (st ? 1u : 0u);
  uint64_t i;
  int ok = put_uleb(s, segs);
  if (need_wf && ok) {
    ok = wf_data(wf_blob) && put_byte(s, 0) && i32_const(s, 0) && put_byte(s, OP_END) &&
         put_uleb(s, prog->heap_base + (uint64_t)WF_DATA_BYTES);
    for (i = 0; i < prog->heap_base && ok; i++) ok = put_byte(s, prog->data[i]);
    ok = ok && put_bytes_raw(s, wf_blob, sizeof wf_blob);
  }
  if (bn && ok) {
    ok = wb_data(bn_blob) && put_byte(s, 0) && i32_const(s, bn_mem_base(prog)) &&
         put_byte(s, OP_END) && put_uleb(s, WB_DATA_BYTES) &&
         put_bytes_raw(s, bn_blob, sizeof bn_blob);
  }
  if (st && ok) {
    ok = put_byte(s, 0) && i32_const(s, (uint32_t)prog->state_data_base) &&
         put_byte(s, OP_END) && put_uleb(s, prog->state_data_bytes) &&
         put_bytes_raw(s, prog->state_data, (size_t)prog->state_data_bytes);
  }
  return ok;
}

int target_abi_line(const IrFunc *fn, FILE *out, FILE *err) {
  (void)err;
  fprintf(out, "%s\n", fn->name);
  return 1;
}

/* The main and the runtime part are the module bytes. S4 U2 (D2): the meter
   part is the module bytes with the meter (global 1, `$steps`, the meter code). */
int target_write(const IrProgram *prog, TargetPart part, FILE *out, FILE *err) {
  static const unsigned char header[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
  int gov = prog->heap_base != 0u;
  int bn = prog->uses_bn254 != 0;
  uint32_t bn_fb = (uint32_t)(FUNC_ENTRY + prog->func_count + WF_FUNC_COUNT + (gov ? 1u : 0u));
  Sink s = {out, 0, err, 0, part == TARGET_PART_METER ? 1u : 0u, heap_start(prog),
            bn ? bn_fb : 0u, bn ? bn_mem_base(prog) : 0u, bn};
  size_t i;
  int ok = 1;
  for (i = 0; i < sizeof header && ok; i++) ok = put_byte(&s, header[i]);
  ok = ok && section(&s, SECTION_TYPE, part_types, prog) && section(&s, SECTION_IMPORT, part_imports, NULL) &&
       section(&s, SECTION_FUNCTION, part_functions, prog) &&
       section(&s, SECTION_MEMORY, part_memory, prog) && section(&s, SECTION_GLOBAL, part_global, prog) &&
       section(&s, SECTION_EXPORT, part_exports, prog) && section(&s, SECTION_CODE, part_code, prog) &&
       ((!gov && !bn && !prog->stateful) || section(&s, SECTION_DATA, part_data, prog));
  if (!ok && ferror(out)) fputs("langc: IO: -: cannot write the wasm module\n", err);
  return ok;
}
