/* The allocation bound pass (S3 U4, PLAN row T-4; rulings Q-S3-8 (a) and
   Q-S3-12 (a)). `ir_heap_bound` gives a constant upper bound of the heap
   bytes of one call of an entry. With this bound a target gives its memory
   a fixed size, and its allocator has no test and no trap. The pass has no
   target code. It counts a word as 8 bytes (Wasm, the only target of S3).

   The pass walks the IR one time in statement sequence. Its state is an
   upper bound of each local and of the heap bytes in use. A Nat parameter
   has no bound. A `le` test gives a bound: in the true block of
   `if le(lX, e)`, and of `if lT` after `lT := le(lX, e)`, local X is not
   larger than the bound of e. An IF and a SWITCH take the larger state of
   their arms. A loop adds the bound of its count times the heap bytes of
   one walk of its body. `cells` (the fuel of a list walk) is the heap bytes
   in use divided by 24.

   S4 U5 (Q-S4-3 (a), Q-S4-U5-2 (a)): a loop whose body holds `cells` and
   whose count is at most `IR_UNROLL_CAP` (within `IR_UNROLL_WORK` total
   iterations per pass) is unrolled K times so each run gets its own `cells`
   bound. The pass refuses an entry when a loop that allocates has no
   constant count, when a list walk is in a loop whose count is open or
   above the unroll cap, and when the bound is larger than the limit. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "bound.h"
#include "front/blsag.h"
#include "wasm_bn254.h"

#define TOP UINT64_MAX /* no bound */
#define WORD_BYTES 8u
#define CELL_BYTES 24u /* a cons block: the tag and 2 fields */
#define IR_UNROLL_WORK ((uint64_t)1024) /* S4 U5: total unrolled iterations per pass */

/* In rank sequence: `refuse` keeps the reason of the highest rank. */
typedef enum {
  WHY_NONE,
  WHY_LIMIT,
  WHY_COUNT,
  WHY_WALK
} Why;

typedef struct {
  uint64_t *bound; /* an upper bound of each local */
  uint64_t *limit; /* limit[t]: see fact */
  uint32_t *fact;  /* fact[t] = x + 1: when local t is not 0, local x <= limit[t]; 0 = no record */
  uint64_t heap;   /* an upper bound of the heap bytes in use */
  uint64_t steps;  /* S4 U1: an upper bound of the IR statements run */
} State;

typedef struct {
  uint32_t locals;
  int oom;
  Why why;
  int open_steps;   /* S4 U1: a loop with steps has no constant count */
  uint64_t unrolls; /* S4 U5: total unrolled iterations in this pass */
} Pass;

/* The write sites of a loop body. */
typedef struct {
  uint8_t *sites; /* for each local: 0, 1, or 2 = more than 1 */
  uint8_t *adds;  /* 1: the last site is `x := add(x, CONST)` outside each inner loop */
  uint64_t *step; /* the CONST of that site */
} Writes;

static uint64_t sat_add(uint64_t a, uint64_t b) { return (a > TOP - b) ? TOP : a + b; }

static uint64_t sat_mul(uint64_t a, uint64_t b) { return (a != 0 && b > TOP / a) ? TOP : a * b; }

static uint64_t larger(uint64_t a, uint64_t b) { return a > b ? a : b; }

static uint64_t smaller(uint64_t a, uint64_t b) { return a < b ? a : b; }

static const char *why_text(Why why) {
  switch (why) {
    case WHY_NONE:
      return "";
    case WHY_LIMIT:
      return "the bound is larger than the heap limit of the host; make the natLe bound smaller";
    case WHY_COUNT:
      return "a loop that allocates has no constant count; add a natLe bound";
    case WHY_WALK:
      return "a list walk is in a loop whose count is open or above the unroll cap; add a smaller natLe bound";
  }
  return "";
}

static uint64_t refuse(Pass *p, Why why) {
  if (why > p->why) p->why = why;
  return TOP;
}

static int state_new(Pass *p, State *s) {
  size_t n = (size_t)p->locals + 1;
  s->bound = calloc(n, sizeof *s->bound);
  s->limit = calloc(n, sizeof *s->limit);
  s->fact = calloc(n, sizeof *s->fact);
  s->heap = 0;
  s->steps = 0;
  if (s->bound == NULL || s->limit == NULL || s->fact == NULL) p->oom = 1;
  return !p->oom;
}

static void state_free(State *s) {
  free(s->bound);
  free(s->limit);
  free(s->fact);
}

static void state_set(const Pass *p, State *to, const State *from) {
  size_t n = p->locals;
  memcpy(to->bound, from->bound, n * sizeof *to->bound);
  memcpy(to->limit, from->limit, n * sizeof *to->limit);
  memcpy(to->fact, from->fact, n * sizeof *to->fact);
  to->heap = from->heap;
  to->steps = from->steps;
}

static int state_copy(Pass *p, State *to, const State *from) {
  if (!state_new(p, to)) return 0;
  state_set(p, to, from);
  return 1;
}

static int writes_new(Pass *p, Writes *w) {
  size_t n = (size_t)p->locals + 1;
  w->sites = calloc(n, sizeof *w->sites);
  w->adds = calloc(n, sizeof *w->adds);
  w->step = calloc(n, sizeof *w->step);
  if (w->sites == NULL || w->adds == NULL || w->step == NULL) p->oom = 1;
  return !p->oom;
}

static void writes_free(Writes *w) {
  free(w->sites);
  free(w->adds);
  free(w->step);
}

/* A write of local x: each record with x is not true after it. */
static void forget(const Pass *p, State *s, uint32_t x) {
  uint32_t t;
  s->fact[x] = 0;
  for (t = 0; t < p->locals; t++) {
    if (s->fact[t] == x + 1) s->fact[t] = 0;
  }
}

static uint64_t op_bound(IrOp op, uint64_t a, uint64_t b) {
  switch (op) {
    case IR_OP_ADD:
      return sat_add(a, b);
    case IR_OP_SUB:
      return a;
    case IR_OP_MUL:
      return sat_mul(a, b);
    case IR_OP_EQ:
    case IR_OP_LE:
    case IR_OP_ADD_CARRY:
    case IR_OP_MUL_CARRY:
      return 1;
    case IR_OP_MUL_HIGH: /* S3 U6b: no bound from the operand bounds */
      return TOP;
    case IR_OP_AND: /* S6 U5: bitwise AND is at most either operand */
      return smaller(a, b);
  }
  return TOP;
}

/* `loops` is the count of the loops around the expression. */
static uint64_t expr_bound(Pass *p, const State *s, const IrExpr *e, unsigned loops) {
  switch (e->kind) {
    case IR_EXPR_CONST:
      return e->value;
    case IR_EXPR_LOCAL:
      return s->bound[e->local];
    case IR_EXPR_BINARY: {
      uint64_t a = expr_bound(p, s, e->left, loops);
      return op_bound(e->op, a, expr_bound(p, s, e->right, loops));
    }
    case IR_EXPR_LOAD:
      (void)expr_bound(p, s, e->left, loops);
      return TOP;
    case IR_EXPR_CELLS:
      return loops > 0 ? refuse(p, WHY_WALK) : s->heap / CELL_BYTES;
  }
  return TOP;
}

/* local := e. `lT := le(lX, e2)` makes the record (T, X, the bound of e2). */
static void set_local(Pass *p, State *s, uint32_t local, const IrExpr *e, unsigned loops) {
  uint64_t value = expr_bound(p, s, e, loops);
  int test = e->kind == IR_EXPR_BINARY && e->op == IR_OP_LE && e->left->kind == IR_EXPR_LOCAL && e->left->local != local;
  uint64_t limit = test ? expr_bound(p, s, e->right, loops) : 0;
  forget(p, s, local);
  s->bound[local] = value;
  if (test) {
    s->fact[local] = e->left->local + 1;
    s->limit[local] = limit;
  }
}

static void alloc_block(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  size_t k;
  for (k = 0; k < st->field_count; k++) (void)expr_bound(p, s, st->fields[k], loops);
  forget(p, s, st->local);
  s->bound[st->local] = TOP;
  s->heap = sat_add(s->heap, sat_mul((uint64_t)st->field_count, WORD_BYTES));
}

/* The true block of `if e`: a `le` test, and a local with a record, give a
   bound to the left local of the test. */
static void narrow(Pass *p, State *s, const IrExpr *e, unsigned loops) {
  int direct = e->kind == IR_EXPR_BINARY && e->op == IR_OP_LE && e->left->kind == IR_EXPR_LOCAL;
  int record = e->kind == IR_EXPR_LOCAL && s->fact[e->local] != 0;
  if (direct) {
    uint32_t x = e->left->local;
    s->bound[x] = smaller(s->bound[x], expr_bound(p, s, e->right, loops));
  }
  if (record) {
    uint32_t x = s->fact[e->local] - 1;
    s->bound[x] = smaller(s->bound[x], s->limit[e->local]);
  }
}

/* The state after two arms: the larger bound of each local, the larger
   heap, and each record that is in the two arms. */
static void join(const Pass *p, State *s, const State *other) {
  uint32_t t;
  for (t = 0; t < p->locals; t++) {
    s->bound[t] = larger(s->bound[t], other->bound[t]);
    s->limit[t] = larger(s->limit[t], other->limit[t]);
    if (s->fact[t] != other->fact[t]) s->fact[t] = 0;
  }
  s->heap = larger(s->heap, other->heap);
  s->steps = larger(s->steps, other->steps);
}

static int is_step(const IrStmt *st) {
  const IrExpr *e = st->expr;
  return e->kind == IR_EXPR_BINARY && e->op == IR_OP_ADD && e->left->kind == IR_EXPR_LOCAL &&
         e->left->local == st->local && e->right->kind == IR_EXPR_CONST;
}

static void note(Writes *w, uint32_t x, int add, uint64_t step) {
  w->sites[x] = (uint8_t)(w->sites[x] < 2 ? w->sites[x] + 1 : 2);
  w->adds[x] = (uint8_t)add;
  w->step[x] = step;
}

static void collect(Writes *w, const IrBlock *b, int inner);

static void collect_stmt(Writes *w, const IrStmt *st, int inner) {
  size_t k;
  switch (st->kind) {
    case IR_STMT_SET: {
      int add = !inner && is_step(st);
      note(w, st->local, add, add ? st->expr->right->value : 0);
      return;
    }
    case IR_STMT_ALLOC:
      note(w, st->local, 0, 0);
      return;
    case IR_STMT_IF:
      collect(w, &st->body, inner);
      collect(w, &st->otherwise, inner);
      return;
    case IR_STMT_SWITCH:
      for (k = 0; k < st->arm_count; k++) collect(w, &st->arms[k], inner);
      return;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      note(w, st->counter, 0, 0);
      collect(w, &st->body, 1);
      return;
    case IR_STMT_RETURN:
      return;
    case IR_STMT_CRYPTO:
      note(w, st->local, 0, 0);
      return;
    case IR_STMT_STORE:
      return;
  }
}

/* Each write site of a loop body: a SET, an ALLOC, the counter of an inner
   loop. `inner` is 1 in an inner loop. */
static void collect(Writes *w, const IrBlock *b, int inner) {
  size_t i;
  for (i = 0; i < b->count; i++) collect_stmt(w, b->items[i], inner);
}

static int grows(const Writes *w, uint32_t x) { return w->sites[x] == 1 && w->adds[x] != 0; }

/* The bound in each run of a local that the body writes: a local with one
   site `x := add(x, CONST)` grows by CONST for each run at most. Each other
   local has no bound at the body start. */
static uint64_t grown(const Writes *w, const State *s, uint32_t x, uint64_t runs) {
  return grows(w, x) ? sat_add(s->bound[x], sat_mul(w->step[x], runs)) : TOP;
}

static void walk_block(Pass *p, State *s, const IrBlock *b, unsigned loops);

static void walk_if(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  State other;
  (void)expr_bound(p, s, st->expr, loops);
  if (state_copy(p, &other, s)) {
    narrow(p, s, st->expr, loops);
    walk_block(p, s, &st->body, loops);
    walk_block(p, &other, &st->otherwise, loops);
    join(p, s, &other);
  }
  state_free(&other);
}

/* One more arm of a SWITCH: from the start state, then the join. */
static void walk_arm(Pass *p, State *s, const State *start, const IrBlock *arm, unsigned loops) {
  State other;
  if (state_copy(p, &other, start)) {
    walk_block(p, &other, arm, loops);
    join(p, s, &other);
  }
  state_free(&other);
}

static void walk_switch(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  State start;
  size_t k;
  (void)expr_bound(p, s, st->expr, loops);
  if (st->arm_count == 0) return;
  if (state_copy(p, &start, s)) {
    walk_block(p, s, &st->arms[0], loops);
    for (k = 1; k < st->arm_count; k++) walk_arm(p, s, &start, &st->arms[k], loops);
  }
  state_free(&start);
}

/* The loop after its allocations. One walk of the body gives the heap bytes
   of one run. A record of a local that the body writes is not true in the
   body and after the loop. */
static void run_loop(Pass *p, State *s, const IrStmt *st, unsigned loops, uint64_t runs, Writes *w, State *body) {
  uint64_t base = s->heap;
  uint64_t base_steps = s->steps;
  uint32_t x;
  collect(w, &st->body, 0);
  for (x = 0; x < p->locals; x++) {
    if (w->sites[x] != 0) forget(p, s, x);
  }
  state_set(p, body, s);
  for (x = 0; x < p->locals; x++) {
    if (w->sites[x] != 0) body->bound[x] = grown(w, s, x, runs);
  }
  walk_block(p, body, &st->body, loops + 1);
  for (x = 0; x < p->locals; x++) {
    if (w->sites[x] != 0) s->bound[x] = grows(w, x) ? grown(w, s, x, runs) : larger(s->bound[x], body->bound[x]);
  }
  if (runs == TOP && body->heap > base) (void)refuse(p, WHY_COUNT);
  s->heap = sat_add(base, sat_mul(runs, body->heap - base));
  if (runs == TOP && body->steps > base_steps) p->open_steps = 1;
  s->steps = sat_add(base_steps, sat_mul(runs, body->steps - base_steps));
}

static int expr_has_cells(const IrExpr *e) {
  switch (e->kind) {
    case IR_EXPR_CONST:
    case IR_EXPR_LOCAL:
      return 0;
    case IR_EXPR_BINARY:
      return expr_has_cells(e->left) || expr_has_cells(e->right);
    case IR_EXPR_LOAD:
      return expr_has_cells(e->left);
    case IR_EXPR_CELLS:
      return 1;
  }
  return 0;
}

static int block_has_cells(const IrBlock *b);

static int stmt_has_cells(const IrStmt *st) {
  size_t k;
  switch (st->kind) {
    case IR_STMT_SET:
      return expr_has_cells(st->expr);
    case IR_STMT_ALLOC:
      for (k = 0; k < st->field_count; k++) {
        if (expr_has_cells(st->fields[k])) return 1;
      }
      return 0;
    case IR_STMT_IF:
      return expr_has_cells(st->expr) || block_has_cells(&st->body) || block_has_cells(&st->otherwise);
    case IR_STMT_SWITCH:
      if (expr_has_cells(st->expr)) return 1;
      for (k = 0; k < st->arm_count; k++) {
        if (block_has_cells(&st->arms[k])) return 1;
      }
      return 0;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      return expr_has_cells(st->expr) || block_has_cells(&st->body);
    case IR_STMT_RETURN:
      for (k = 0; k < st->field_count; k++) {
        if (expr_has_cells(st->fields[k])) return 1;
      }
      return expr_has_cells(st->expr);
    case IR_STMT_CRYPTO:
      for (k = 0; k < st->field_count; k++) {
        if (expr_has_cells(st->fields[k])) return 1;
      }
      return 0;
    case IR_STMT_STORE:
      return expr_has_cells(st->expr) || (st->field_count > 0u && expr_has_cells(st->fields[0]));
  }
  return 0;
}

static int block_has_cells(const IrBlock *b) {
  size_t i;
  for (i = 0; i < b->count; i++) {
    if (stmt_has_cells(b->items[i])) return 1;
  }
  return 0;
}

/* S4 U5 (Q-S4-3 (a)): walk a loop that holds `cells` K times (`runs <= cap`)
   so each run gets the `cells` bound of the heap at that run. After each run,
   join with the prior state because the loop can stop after 0 .. K runs. */
static void unroll_loop(Pass *p, State *s, const IrStmt *st, unsigned loops, uint64_t runs, State *iter) {
  uint64_t i;
  for (i = 0; i < runs && !p->oom; i++) {
    state_set(p, iter, s);
    walk_block(p, iter, &st->body, loops);
    join(p, s, iter);
  }
}

/* REPEAT and WHILE: `runs` is the bound of the count at the loop start. */
static void walk_loop(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  uint64_t runs = expr_bound(p, s, st->expr, loops);
  int unroll = loops == 0 && runs <= IR_UNROLL_CAP && block_has_cells(&st->body) && p->unrolls <= IR_UNROLL_WORK - runs;
  State body;
  int ready = state_new(p, &body);
  forget(p, s, st->counter);
  s->bound[st->counter] = runs;
  if (unroll) {
    p->unrolls += runs;
    if (ready) unroll_loop(p, s, st, loops, runs, &body);
  } else {
    Writes w;
    int wready = writes_new(p, &w);
    if (ready && wready) run_loop(p, s, st, loops, runs, &w, &body);
    writes_free(&w);
  }
  state_free(&body);
}

static uint64_t crypto_ring_n(uint32_t ring_bound) {
  return (ring_bound >= 1u && ring_bound <= BLSAG_RING_MAX)
             ? (uint64_t)ring_bound
             : (uint64_t)BLSAG_RING_MAX;
}

static uint64_t crypto_heap_bytes(IrCryptoOp op, uint32_t ring_bound) {
  uint64_t n = crypto_ring_n(ring_bound);
  switch (op) {
    case IR_CRYPTO_HASH:
    case IR_CRYPTO_ZK_KEY:
      return 32u;
    case IR_CRYPTO_G1_OF:
      return 40u;
    case IR_CRYPTO_EC_ADD:
    case IR_CRYPTO_EC_MUL:
    case IR_CRYPTO_ZK_HP_AT:
      return 88u;
    case IR_CRYPTO_ZK_SIGN_AT:
      return 24u + 56u * (n + 3u);
    case IR_CRYPTO_ZK_VERIFY_AT:
      return 0u;
  }
  return 0u;
}

static uint64_t crypto_step_ticks(IrCryptoOp op, uint32_t ring_bound) {
  uint64_t n = crypto_ring_n(ring_bound);
  switch (op) {
    case IR_CRYPTO_HASH:
      return WB_COST_HASH;
    case IR_CRYPTO_G1_OF:
      return WB_COST_G1_OF;
    case IR_CRYPTO_EC_ADD:
      return WB_COST_EC_ADD;
    case IR_CRYPTO_EC_MUL:
      return WB_COST_EC_MUL;
    case IR_CRYPTO_ZK_KEY:
      return WB_COST_ZK_KEY;
    case IR_CRYPTO_ZK_HP_AT:
      return WB_COST_ZK_HP_AT;
    case IR_CRYPTO_ZK_SIGN_AT:
      return (uint64_t)WB_COST_SIGN_N1 + (n - 1u) * (uint64_t)WB_COST_SIGN_STEP;
    case IR_CRYPTO_ZK_VERIFY_AT:
      return (uint64_t)WB_COST_VERIFY_BASE + n * (uint64_t)WB_COST_VERIFY_STEP;
  }
  return 0u;
}

static void walk_crypto(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  size_t k;
  for (k = 0; k < st->field_count; k++) (void)expr_bound(p, s, st->fields[k], loops);
  forget(p, s, st->local);
  s->bound[st->local] = st->crypto_op == IR_CRYPTO_ZK_VERIFY_AT ? 1u : TOP;
  s->heap = sat_add(s->heap, crypto_heap_bytes(st->crypto_op, st->ring_bound));
  s->steps = sat_add(s->steps, crypto_step_ticks(st->crypto_op, st->ring_bound));
}

static void walk_stmt(Pass *p, State *s, const IrStmt *st, unsigned loops) {
  s->steps = sat_add(s->steps, 1); /* S4 U1: each statement costs 1 */
  switch (st->kind) {
    case IR_STMT_SET:
      set_local(p, s, st->local, st->expr, loops);
      return;
    case IR_STMT_ALLOC:
      alloc_block(p, s, st, loops);
      return;
    case IR_STMT_IF:
      walk_if(p, s, st, loops);
      return;
    case IR_STMT_SWITCH:
      walk_switch(p, s, st, loops);
      return;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      walk_loop(p, s, st, loops);
      return;
    case IR_STMT_RETURN:
      (void)expr_bound(p, s, st->expr, loops);
      return;
    case IR_STMT_CRYPTO:
      walk_crypto(p, s, st, loops);
      return;
    case IR_STMT_STORE:
      (void)expr_bound(p, s, st->expr, loops);
      if (st->field_count > 0u) (void)expr_bound(p, s, st->fields[0], loops);
      return;
  }
}

static void walk_block(Pass *p, State *s, const IrBlock *b, unsigned loops) {
  size_t i;
  for (i = 0; i < b->count && !p->oom; i++) walk_stmt(p, s, b->items[i], loops);
}

static uint64_t param_bound(IrScalar kind) {
  switch (kind) {
    case IR_SCALAR_NAT:
      return TOP;
    case IR_SCALAR_FLAG:
      return 1;
    case IR_SCALAR_U256:
    case IR_SCALAR_ADDR:
      return TOP;
  }
  return TOP;
}

/* S3 U6a part c (D6): the prologue copies each word parameter to a new block
   of four words. */
static uint64_t param_bytes(IrScalar kind) {
  switch (kind) {
    case IR_SCALAR_NAT:
    case IR_SCALAR_FLAG:
      return 0;
    case IR_SCALAR_U256:
    case IR_SCALAR_ADDR:
      return 32;
  }
  return 32;
}

IrHeapBound ir_heap_bound(const IrFunc *fn, uint64_t limit, uint64_t *bytes, const char **why) {
  Pass p = {fn->local_count, 0, WHY_NONE, 0, 0};
  State s;
  size_t k;
  if (state_new(&p, &s)) {
    for (k = 0; k < fn->param_count; k++) s.bound[k] = param_bound(fn->params[k]);
    walk_block(&p, &s, &fn->body, 0);
    for (k = 0; k < fn->param_count; k++) s.heap += s.heap > UINT64_MAX - 32u ? 0u : param_bytes(fn->params[k]);
  }
  if (s.heap > limit) (void)refuse(&p, WHY_LIMIT);
  *bytes = s.heap;
  *why = why_text(p.why);
  state_free(&s);
  if (p.oom) return IR_HEAP_BOUND_OOM;
  return p.why == WHY_NONE ? IR_HEAP_BOUND_OK : IR_HEAP_BOUND_NONE;
}

static const char *steps_why(int open, int over) {
  if (open) return "a loop has no constant count; add a natLe bound";
  return over ? "the bound is larger than the steps limit of the host; make the natLe bound smaller" : "";
}

/* S4 U1 (Q-S4-1 (a)): a constant upper bound of the IR steps of one call,
   from the walk of the heap bound. The prologue costs 1, plus 1 for each
   parameter. A statement costs 1; an IF or a SWITCH adds its larger arm; a
   loop adds the bound of its count times the steps of one walk of its body.
   This is the unit of the meter (PLAN row U2): 1 before each statement that
   `emit_block` of src/wasm.c walks. */
IrHeapBound ir_cost_bound(const IrFunc *fn, uint64_t limit, uint64_t *steps, const char **why) {
  Pass p = {fn->local_count, 0, WHY_NONE, 0, 0};
  State s;
  size_t k;
  int over;
  if (state_new(&p, &s)) {
    s.steps = sat_add(1u, (uint64_t)fn->param_count);
    for (k = 0; k < fn->param_count; k++) s.bound[k] = param_bound(fn->params[k]);
    walk_block(&p, &s, &fn->body, 0);
  }
  over = s.steps > limit;
  *steps = s.steps;
  *why = steps_why(p.open_steps, over);
  state_free(&s);
  if (p.oom) return IR_HEAP_BOUND_OOM;
  return (p.open_steps || over) ? IR_HEAP_BOUND_NONE : IR_HEAP_BOUND_OK;
}

static uint32_t crypto_call_depth(IrCryptoOp op) {
  switch (op) {
    case IR_CRYPTO_HASH:
      return WB_DEPTH_HASH;
    case IR_CRYPTO_G1_OF:
      return WB_DEPTH_G1_OF;
    case IR_CRYPTO_EC_ADD:
      return WB_DEPTH_EC_ADD;
    case IR_CRYPTO_EC_MUL:
      return WB_DEPTH_EC_MUL;
    case IR_CRYPTO_ZK_KEY:
      return WB_DEPTH_ZK_KEY;
    case IR_CRYPTO_ZK_HP_AT:
      return WB_DEPTH_ZK_HP_AT;
    case IR_CRYPTO_ZK_SIGN_AT:
      return WB_DEPTH_ZK_SIGN_AT;
    case IR_CRYPTO_ZK_VERIFY_AT:
      return WB_DEPTH_ZK_VERIFY_AT;
  }
  return 1u;
}

static uint32_t block_depth(const IrBlock *b);

static uint32_t stmt_depth(const IrStmt *st) {
  uint32_t d = 1u;
  size_t k;
  switch (st->kind) {
    case IR_STMT_SET:
    case IR_STMT_ALLOC:
    case IR_STMT_RETURN:
    case IR_STMT_STORE:
      return 1u;
    case IR_STMT_IF: {
      uint32_t a = block_depth(&st->body);
      uint32_t b = block_depth(&st->otherwise);
      return a > b ? a : b;
    }
    case IR_STMT_SWITCH:
      for (k = 0; k < st->arm_count; k++) {
        uint32_t a = block_depth(&st->arms[k]);
        if (a > d) d = a;
      }
      return d;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      return block_depth(&st->body);
    case IR_STMT_CRYPTO:
      return crypto_call_depth(st->crypto_op);
  }
  return 1u;
}

static uint32_t block_depth(const IrBlock *b) {
  uint32_t d = 1u;
  size_t i;
  for (i = 0; i < b->count; i++) {
    uint32_t a = stmt_depth(b->items[i]);
    if (a > d) d = a;
  }
  return d;
}

/* S6 U3 (T-9): exact static call depth D of FN (1 without crypto). */
uint32_t ir_call_depth(const IrFunc *fn) {
  return block_depth(&fn->body);
}
