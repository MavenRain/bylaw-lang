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
#include <string.h>

#include "target.h"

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
  OP_SELECT = 0x1B,
  OP_LOCAL_GET = 0x20,
  OP_LOCAL_SET = 0x21,
  OP_LOCAL_TEE = 0x22,
  OP_GLOBAL_GET = 0x23,
  OP_GLOBAL_SET = 0x24,
  OP_I64_LOAD = 0x29,
  OP_I64_STORE = 0x37,
  OP_I32_CONST = 0x41,
  OP_I64_CONST = 0x42,
  OP_I64_EQZ = 0x50,
  OP_I64_EQ = 0x51,
  OP_I64_LT_U = 0x54,
  OP_I64_GT_U = 0x56,
  OP_I64_LE_U = 0x58,
  OP_I64_GE_U = 0x5A,
  OP_I64_ADD = 0x7C,
  OP_I64_SUB = 0x7D,
  OP_I64_MUL = 0x7E,
  OP_I64_DIV_U = 0x80,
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
  SECTION_CODE = 10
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
  /* S4 U2 (D2): the counting sink copies the meter flag, so the size pass and
     the write pass give the same bytes. */
  Sink count = {NULL, 0, s->err, 0, s->meter};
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
      return op2(s, OP_GLOBAL_GET, 0) && i64_const(s, 3) && put_byte(s, OP_I64_SHR_U) && i64_const(s, 2863311531u) &&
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
  }
  return 0;
}

/* S4 U2 (D5): $steps := $steps + N (global 1). i64.add wraps: no trap (R1). */
static int meter_add(Sink *s, uint64_t n) {
  return op2(s, OP_GLOBAL_GET, 1) && i64_const(s, n) && put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 1);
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
  uint64_t locals = (uint64_t)(base == 0u ? fn->local_count - fn->param_count : fn->local_count) + 3u;
  uint32_t w = 0;
  size_t k;
  int ok;
  s->base = 0;
  /* S4 U2 (D4, Q-S4-U2-1 (a)): with the meter, the first code sets $steps to
     1 + P, before the heap reset and the parameter guards. S4 U3a (D4): then
     the budget test, before the heap reset. */
  ok = put_uleb(s, 1) && put_uleb(s, locals) && put_byte(s, TYPE_I64) &&
       (s->meter == 0u || (i64_const(s, 1u + (uint64_t)fn->param_count) && op2(s, OP_GLOBAL_SET, 1))) &&
       budget_test(s, fn->steps) && i64_const(s, 0) && op2(s, OP_GLOBAL_SET, 0);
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

static int part_types(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  size_t k;
  /* S4 U3a (D1): type 0 is the import () -> i64, type 1 the allocator. */
  int ok = put_uleb(s, 2u + prog->func_count) && put_byte(s, TYPE_FUNC) && put_uleb(s, 0) && put_uleb(s, 1) &&
           put_byte(s, TYPE_I64) && put_byte(s, TYPE_FUNC) && put_uleb(s, 1) && put_byte(s, TYPE_I32) &&
           put_uleb(s, 1) && put_byte(s, TYPE_I64);
  for (i = 0; i < prog->func_count && ok; i++) {
    ok = put_byte(s, TYPE_FUNC) && put_uleb(s, wasm_width(&prog->funcs[i]));
    for (k = 0; k < wasm_width(&prog->funcs[i]) && ok; k++) ok = put_byte(s, TYPE_I64);
    ok = ok && put_uleb(s, 2) && put_byte(s, TYPE_I64) && put_byte(s, TYPE_I64);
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
  size_t i;
  int ok = put_uleb(s, 1u + prog->func_count);
  for (i = 0; i <= prog->func_count && ok; i++) ok = put_uleb(s, FUNC_ALLOC + i); /* S4 U3a: function I, type I */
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
  pages = (bytes + 65535u) >> 16;
  return put_uleb(s, 1) && put_byte(s, 1) && put_uleb(s, pages) && put_uleb(s, pages);
}

static int put_global(Sink *s, unsigned mut, uint64_t value) {
  return put_byte(s, TYPE_I64) && put_byte(s, mut) && i64_const(s, value) && put_byte(s, OP_END);
}

/* Global 0: the heap pointer. S4 U2 (D3): with the meter, global 1 ($steps),
   a mutable i64 with the start value 0. S4 U4 (Q-S4-2 (a)): global
   1 + meter + K is the immutable i64 bound of entry K (`NAME$cost`). */
static int part_global(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  int ok = put_uleb(s, 1u + s->meter + prog->func_count) && put_global(s, 1, 0) &&
           (s->meter == 0u || put_global(s, 1, 0));
  for (i = 0; i < prog->func_count && ok; i++) ok = put_global(s, 0, prog->funcs[i].steps);
  return ok;
}

static int part_exports(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  const char *memory_name = "memory";
  size_t i;
  /* S4 U2 (D3): + `$steps`. S4 U4 (Q-S4-2 (a)): + `NAME$cost` per entry. */
  int ok = put_uleb(s, 2u * prog->func_count + 1u + s->meter);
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
  return ok;
}

static int part_code(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  int ok = put_uleb(s, 1u + prog->func_count) && sized(s, part_alloc, NULL);
  for (i = 0; i < prog->func_count && ok; i++) ok = sized(s, part_entry, &prog->funcs[i]);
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
  Sink s = {out, 0, err, 0, part == TARGET_PART_METER ? 1u : 0u};
  size_t i;
  int ok = 1;
  for (i = 0; i < sizeof header && ok; i++) ok = put_byte(&s, header[i]);
  ok = ok && section(&s, SECTION_TYPE, part_types, prog) && section(&s, SECTION_IMPORT, part_imports, NULL) &&
       section(&s, SECTION_FUNCTION, part_functions, prog) &&
       section(&s, SECTION_MEMORY, part_memory, prog) && section(&s, SECTION_GLOBAL, part_global, prog) &&
       section(&s, SECTION_EXPORT, part_exports, prog) && section(&s, SECTION_CODE, part_code, prog);
  if (!ok && ferror(out)) fputs("langc: IO: -: cannot write the wasm module\n", err);
  return ok;
}
