/* The lowering from checked values to the first-order IR. SHARED by the tcc
   kits.

   Each entry is evaluated on variables for its parameters. The normal form
   is the residual program, and this file writes it as IR statements. Each
   value becomes an Operand: one word (see src/ir.h). An eliminator on a
   heap value loads the tag and the fields of the block. A fold over a list
   or a linear family walks the spine into a reversed chain, then folds the
   chain from its last node. A chain cell is a block [1, word, rest]. */
#include "front/lower.h"

#include <string.h>

#include "bound.h"
#include "front/blsag.h"
#include "front/check.h"
#include "wasm_bn254.h"
#include "wasm_frost.h"

#define IR_PRINT_DEPTH_MAX 4000u

/* A value at run time: its word, a constant or a local. */
typedef struct {
  const IrExpr *w;
} Operand;

/* The local of a result. */
typedef struct {
  uint32_t w;
} Slot;

typedef struct Buf Buf;

/* The operand of a value lowered earlier: one lowering per Value pointer
   (flag 51). A block finds the entries of its own memo and of the blocks it
   is placed in (flag 52), so a local set in a sibling arm is never read. */
typedef struct {
  const Value *key;
  Operand op;
} Memo;

struct Buf {
  const IrStmt **items;
  size_t count;
  size_t cap;
  const Buf *parent; /* the block this one is placed in, or NULL */
  Memo *memo;        /* open addressing on the Value pointer */
  size_t memo_count;
  size_t memo_cap; /* 0 or a power of two */
};

/* S6 U5 (D3, V2): compiled persistent State layout in linear memory. */
typedef enum {
  SFIELD_SCALAR, /* Nat or Flag: 8 B in state_slot */
  SFIELD_WORD,   /* U256 or Addr: 32 B in state_slot */
  SFIELD_MAP     /* Map K V: CONTRACT_MAP_TABLE_BYTES in map_tables */
} StateFieldKind;

typedef struct {
  StateFieldKind kind;
  uint64_t addr; /* linear-memory address of field in state_slot or map table */
  uint32_t map_idx;
} StateField;

typedef struct {
  int active;
  uint32_t env_fam;
  uint32_t env_ctor;
  uint32_t state_fam;
  uint32_t state_ctor;
  uint32_t out_fam;
  uint32_t init_def;
  uint64_t state_base;       /* S = env_buf address */
  uint64_t out_buf;          /* S + CONTRACT_ENV_BYTES */
  uint64_t slot_base;        /* S + CONTRACT_ENV_BYTES + CONTRACT_OUT_BUF_BYTES */
  uint64_t serial_addr;      /* slot_base + scalar/word bytes */
  uint64_t tables_base;      /* serial_addr + 8 */
  uint64_t state_bytes;      /* total static region bytes from S */
  uint64_t state_data_bytes; /* state_slot + map_tables bytes */
  StateField *fields;
  uint32_t field_count;
  uint32_t map_count;
} StateLayout;

typedef struct {
  Machine *m;
  uint32_t local_count;
  Operand *levels; /* the operand of each de Bruijn level */
  uint32_t level_count;
  uint32_t level_cap;
  int uses_bn254;           /* S6 U3: set when an IR_STMT_CRYPTO is emitted */
  const StateLayout *state; /* S6 U5: non-NULL & active for stateful programs */
} Low;

static int oom(Low *l) {
  return diag_fail(l->m->diag, "OOM", l->m->def, "out of memory");
}

static int internal(Low *l, const char *what) {
  return diag_fail(l->m->diag, "INTERNAL", l->m->def, "the lowering found %s", what);
}

static IrExpr *expr_alloc(Low *l, IrExprKind kind) {
  IrExpr *e = arena_alloc(l->m->arena, sizeof *e);
  if (e == NULL)
    oom(l);
  else
    e->kind = kind;
  return e;
}

static const IrExpr *ex_const(Low *l, uint64_t value) {
  IrExpr *e = expr_alloc(l, IR_EXPR_CONST);
  if (e != NULL)
    e->value = value;
  return e;
}

static const IrExpr *ex_local(Low *l, uint32_t local) {
  IrExpr *e = expr_alloc(l, IR_EXPR_LOCAL);
  if (e != NULL)
    e->local = local;
  return e;
}

/* The fuel of a walk over a heap spine. Each block of a spine has 3 words, so
   the count of the blocks of 3 words that the heap can hold is sufficient.
   The allocation bound pass (src/bound.c) gives this count a constant bound. */
static const IrExpr *ex_cells(Low *l) {
  return expr_alloc(l, IR_EXPR_CELLS);
}

static const IrExpr *ex_bin(Low *l, IrOp op, const IrExpr *a, const IrExpr *b) {
  IrExpr *e = a == NULL || b == NULL ? NULL : expr_alloc(l, IR_EXPR_BINARY);
  if (e == NULL)
    return NULL;
  e->op = op;
  e->left = a;
  e->right = b;
  return e;
}

/* Word WORD of the block at ADDR. */
static const IrExpr *ex_load(Low *l, const IrExpr *addr, uint32_t word) {
  IrExpr *e = addr == NULL ? NULL : expr_alloc(l, IR_EXPR_LOAD);
  if (e == NULL)
    return NULL;
  e->left = addr;
  e->field = word;
  return e;
}

static int is_const(const IrExpr *e, uint64_t value) {
  return e != NULL && e->kind == IR_EXPR_CONST && e->value == value;
}

static Operand operand(const IrExpr *w) {
  Operand o;
  o.w = w;
  return o;
}

static int give(Low *l, Operand *out, uint64_t w) {
  *out = operand(ex_const(l, w));
  return out->w != NULL;
}

static uint32_t local_new(Low *l) {
  return l->local_count++;
}

static Slot slot_new(Low *l) {
  Slot s;
  s.w = local_new(l);
  return s;
}

static Operand slot_get(Low *l, Slot s) {
  return operand(ex_local(l, s.w));
}

/* A new block, placed in PARENT (NULL for the body of an entry). */
static Buf buf_under(const Buf *parent) {
  Buf b;
  memset(&b, 0, sizeof b);
  b.parent = parent;
  return b;
}

/* The slot of KEY in MEMO (CAP entries): its entry, or the free slot
   where it goes. */
static size_t memo_slot(const Memo *memo, size_t cap, const Value *key) {
  size_t i = (((size_t)(uintptr_t)key) >> 4) * 2654435761u & (cap - 1u);
  while (memo[i].key != NULL && memo[i].key != key)
    i = (i + 1u) & (cap - 1u);
  return i;
}

/* 1 and OUT when V was lowered into B or into a block B is placed in. */
static int memo_find(const Buf *b, const Value *v, Operand *out) {
  size_t i;
  for (; b != NULL; b = b->parent) {
    if (b->memo_cap == 0)
      continue;
    i = memo_slot(b->memo, b->memo_cap, v);
    if (b->memo[i].key == v) {
      *out = b->memo[i].op;
      return 1;
    }
  }
  return 0;
}

static int memo_grow(Low *l, Buf *b) {
  size_t cap = b->memo_cap == 0 ? 16u : b->memo_cap * 2u;
  Memo *grown = arena_alloc(l->m->arena, cap * sizeof *grown);
  size_t i;
  if (grown == NULL)
    return oom(l);
  memset(grown, 0, cap * sizeof *grown);
  for (i = 0; i < b->memo_cap; i++)
    if (b->memo[i].key != NULL)
      grown[memo_slot(grown, cap, b->memo[i].key)] = b->memo[i];
  b->memo = grown;
  b->memo_cap = cap;
  return 1;
}

/* Records V as O in the memo of B. The table stays at most half full. */
static int memo_put(Low *l, Buf *b, const Value *v, Operand o) {
  size_t i;
  if (2u * (b->memo_count + 1u) > b->memo_cap && !memo_grow(l, b))
    return 0;
  i = memo_slot(b->memo, b->memo_cap, v);
  if (b->memo[i].key == NULL)
    b->memo_count++;
  b->memo[i].key = v;
  b->memo[i].op = o;
  return 1;
}

/* A value with a lowering worth one memo entry: an operation or a stuck
   operation (flag 54). A number, a type, a variable and a closure are
   constants, a level or a diagnostic. */
static int memo_kind(const Value *v) {
  return v->kind == VAL_OP || v->kind == VAL_STUCK;
}

static int buf_grow(Low *l, Buf *b) {
  size_t cap = b->cap == 0 ? 8u : b->cap * 2u;
  const IrStmt **grown = arena_alloc(l->m->arena, cap * sizeof *grown);
  size_t i;
  if (grown == NULL)
    return oom(l);
  for (i = 0; i < b->count; i++)
    grown[i] = b->items[i];
  b->items = grown;
  b->cap = cap;
  return 1;
}

static int emit(Low *l, Buf *b, const IrStmt *s) {
  if (s == NULL || (b->count == b->cap && !buf_grow(l, b)))
    return 0;
  b->items[b->count++] = s;
  return 1;
}

static int splice(Low *l, Buf *b, const Buf *in) {
  size_t i;
  for (i = 0; i < in->count; i++)
    if (!emit(l, b, in->items[i]))
      return 0;
  return 1;
}

static IrBlock block_of(const Buf *b) {
  IrBlock out;
  out.items = b->items;
  out.count = b->count;
  return out;
}

static IrStmt *stmt_new(Low *l, IrStmtKind kind) {
  IrStmt *s = arena_alloc(l->m->arena, sizeof *s);
  if (s == NULL)
    oom(l);
  else
    s->kind = kind;
  return s;
}

/* A statement that reads the expression E. */
static IrStmt *stmt_expr(Low *l, IrStmtKind kind, const IrExpr *e) {
  IrStmt *s = e == NULL ? NULL : stmt_new(l, kind);
  if (s != NULL)
    s->expr = e;
  return s;
}

static int set(Low *l, Buf *b, uint32_t local, const IrExpr *e) {
  IrStmt *s = stmt_expr(l, IR_STMT_SET, e);
  if (s != NULL)
    s->local = local;
  return emit(l, b, s);
}

/* DST := SRC. */
static int store(Low *l, Buf *b, Slot dst, Operand src) {
  if (src.w == NULL)
    return 0;
  return set(l, b, dst.w, src.w);
}

/* E as a constant or a local. */
static const IrExpr *atom(Low *l, Buf *b, const IrExpr *e) {
  uint32_t t;
  if (e == NULL || e->kind == IR_EXPR_CONST || e->kind == IR_EXPR_LOCAL)
    return e;
  t = local_new(l);
  return set(l, b, t, e) ? ex_local(l, t) : NULL;
}

static int atom_to(Low *l, Buf *b, const IrExpr *w, Operand *out) {
  out->w = atom(l, b, w);
  return out->w != NULL;
}

static int st_if(Low *l, Buf *b, const IrExpr *c, const Buf *yes, const Buf *no) {
  IrStmt *s = stmt_expr(l, IR_STMT_IF, c);
  if (s == NULL)
    return 0;
  s->body = block_of(yes);
  s->otherwise = block_of(no);
  return emit(l, b, s);
}

/* IF F {YES} ELSE {NO}. A constant F keeps one block. */
static int if_flag(Low *l, Buf *b, const IrExpr *f, const Buf *yes, const Buf *no) {
  if (f == NULL)
    return 0;
  if (is_const(f, 0) || is_const(f, 1))
    return splice(l, b, is_const(f, 1) ? yes : no);
  return st_if(l, b, f, yes, no);
}

static int st_switch(Low *l, Buf *b, const IrExpr *e, const IrBlock *arms, size_t n) {
  IrStmt *s = stmt_expr(l, IR_STMT_SWITCH, e);
  if (s == NULL)
    return 0;
  s->arms = arms;
  s->arm_count = n;
  return emit(l, b, s);
}

/* REPEAT COUNT {BODY}, with a new counter local. */
static int st_repeat(Low *l, Buf *b, const IrExpr *count, const Buf *body) {
  IrStmt *s = stmt_expr(l, IR_STMT_REPEAT, count);
  if (s == NULL)
    return 0;
  s->counter = local_new(l);
  s->body = block_of(body);
  return emit(l, b, s);
}

/* WHILE COUNT, LOCAL {BODY}, with a new counter local. */
static int st_while(Low *l, Buf *b, const IrExpr *count, uint32_t local, const Buf *body) {
  IrStmt *s = stmt_expr(l, IR_STMT_WHILE, count);
  if (s == NULL)
    return 0;
  s->counter = local_new(l);
  s->local = local;
  s->body = block_of(body);
  return emit(l, b, s);
}

/* S6 U5 (DV5): store VAL at byte address ADDR + 8 * WORD. */
static int st_store(Low *l, Buf *b, const IrExpr *addr, uint32_t word, const IrExpr *val) {
  const IrExpr **fields;
  IrStmt *s;
  if (addr == NULL || val == NULL)
    return 0;
  fields = arena_alloc(l->m->arena, sizeof *fields);
  s = stmt_new(l, IR_STMT_STORE);
  if (fields == NULL || s == NULL)
    return fields == NULL ? oom(l) : 0;
  fields[0] = val;
  s->expr = addr;
  s->local = word;
  s->fields = fields;
  s->field_count = 1u;
  return emit(l, b, s);
}

/* A new block [TAG, the word of each of the N operands]. */
static int block_ops(Low *l, Buf *b, uint64_t tag, const Operand *ops, uint32_t n, Operand *out) {
  const IrExpr **fields = arena_alloc(l->m->arena, ((size_t)n + 1u) * sizeof *fields);
  IrStmt *s = stmt_new(l, IR_STMT_ALLOC);
  uint32_t i;
  if (fields == NULL || s == NULL)
    return fields == NULL ? oom(l) : 0;
  fields[0] = ex_const(l, tag);
  for (i = 0; i < n; i++)
    fields[1u + i] = ops[i].w;
  s->local = local_new(l);
  s->fields = fields;
  s->field_count = (size_t)n + 1u;
  *out = operand(ex_local(l, s->local));
  return fields[0] != NULL && emit(l, b, s);
}

/* The operand of field K of the block at ADDR. */
static Operand field_op(Low *l, const IrExpr *addr, uint32_t k) {
  return operand(ex_load(l, addr, 1u + k));
}

/* Field K of the block at ADDR, copied into a new local. */
static int field_at(Low *l, Buf *b, const IrExpr *addr, uint32_t k, Operand *out) {
  Slot s = slot_new(l);
  *out = slot_get(l, s);
  return store(l, b, s, field_op(l, addr, k));
}

static int levels_grow(Low *l) {
  uint32_t cap = l->level_cap == 0 ? 64u : l->level_cap * 2u;
  Operand *grown = arena_alloc(l->m->arena, (size_t)cap * sizeof *grown);
  uint32_t i;
  if (grown == NULL)
    return oom(l);
  for (i = 0; i < l->level_count; i++)
    grown[i] = l->levels[i];
  l->levels = grown;
  l->level_cap = cap;
  return 1;
}

/* A new variable that stands for the operand O. Levels never repeat. */
static const Value *fresh(Low *l, Operand o) {
  if (o.w == NULL || (l->level_count == l->level_cap && !levels_grow(l)))
    return NULL;
  l->levels[l->level_count] = o;
  return val_var(l->m, l->level_count++);
}

static const char *op_word(IrOp op) {
  switch (op) {
  case IR_OP_ADD:
    return "add";
  case IR_OP_SUB:
    return "sub";
  case IR_OP_MUL:
    return "mul";
  case IR_OP_EQ:
    return "eq";
  case IR_OP_LE:
    return "le";
  case IR_OP_ADD_CARRY:
    return "add_carry";
  case IR_OP_MUL_CARRY:
    return "mul_carry";
  case IR_OP_MUL_HIGH:
    return "mul_high";
  case IR_OP_AND:
    return "and";
  }
  return "?";
}

static void expr_print(const IrExpr *e, FILE *out, unsigned depth) {
  if (depth > IR_PRINT_DEPTH_MAX) {
    fputs("...", out);
    return;
  }
  switch (e->kind) {
  case IR_EXPR_CONST:
    fprintf(out, "%llu", (unsigned long long)e->value);
    return;
  case IR_EXPR_LOCAL:
    fprintf(out, "l%u", (unsigned)e->local);
    return;
  case IR_EXPR_BINARY:
    fprintf(out, "%s(", op_word(e->op));
    expr_print(e->left, out, depth + 1u);
    fputs(", ", out);
    expr_print(e->right, out, depth + 1u);
    fputs(")", out);
    return;
  case IR_EXPR_LOAD:
    fputs("load(", out);
    expr_print(e->left, out, depth + 1u);
    fprintf(out, ", %u)", (unsigned)e->field);
    return;
  case IR_EXPR_CELLS:
    fputs("cells", out);
    return;
  }
}

static void block_print(const IrBlock *b, FILE *out, unsigned depth);

static void indent(FILE *out, unsigned depth) {
  fprintf(out, "%*s", (int)(2u * depth), "");
}

static void close_print(FILE *out, unsigned depth) {
  indent(out, depth);
  fputs("}\n", out);
}

static void stmt_print(const IrStmt *s, FILE *out, unsigned depth) {
  size_t i;
  indent(out, depth);
  switch (s->kind) {
  case IR_STMT_SET:
    fprintf(out, "l%u := ", (unsigned)s->local);
    expr_print(s->expr, out, 0);
    fputs("\n", out);
    return;
  case IR_STMT_ALLOC:
    fprintf(out, "l%u := alloc [", (unsigned)s->local);
    for (i = 0; i < s->field_count; i++) {
      fputs(i == 0 ? "" : ", ", out);
      expr_print(s->fields[i], out, 0);
    }
    fputs("]\n", out);
    return;
  case IR_STMT_IF:
    fputs("if ", out);
    expr_print(s->expr, out, 0);
    fputs(" {\n", out);
    block_print(&s->body, out, depth + 1u);
    indent(out, depth);
    fputs("} else {\n", out);
    block_print(&s->otherwise, out, depth + 1u);
    close_print(out, depth);
    return;
  case IR_STMT_SWITCH:
    fputs("switch ", out);
    expr_print(s->expr, out, 0);
    fputs(" {\n", out);
    for (i = 0; i < s->arm_count; i++) {
      indent(out, depth);
      fprintf(out, "arm %zu:\n", i);
      block_print(&s->arms[i], out, depth + 1u);
    }
    close_print(out, depth);
    return;
  case IR_STMT_REPEAT:
    fprintf(out, "repeat l%u := ", (unsigned)s->counter);
    expr_print(s->expr, out, 0);
    fputs(" {\n", out);
    block_print(&s->body, out, depth + 1u);
    close_print(out, depth);
    return;
  case IR_STMT_WHILE:
    fprintf(out, "while l%u := ", (unsigned)s->counter);
    expr_print(s->expr, out, 0);
    fprintf(out, ", l%u {\n", (unsigned)s->local);
    block_print(&s->body, out, depth + 1u);
    close_print(out, depth);
    return;
  case IR_STMT_RETURN:
    fputs("return ", out);
    if (s->field_count == 1u) {
      expr_print(s->fields[0], out, 0);
      fputs(", ", out);
    }
    expr_print(s->expr, out, 0);
    fputs("\n", out);
    return;
  case IR_STMT_CRYPTO: {
    static const char *const CNAMES[] = {
        "hash", "g1_of", "ec_add", "ec_mul", "zk_key", "zk_hp_at", "zk_sign_at", "zk_verify_at",
    };
    fprintf(out, "l%u := crypto %s(", (unsigned)s->local, CNAMES[s->crypto_op]);
    for (i = 0; i < s->field_count; i++) {
      fputs(i == 0 ? "" : ", ", out);
      expr_print(s->fields[i], out, 0);
    }
    if (s->ring_bound != 0u)
      fprintf(out, ") [ring=%u]\n", (unsigned)s->ring_bound);
    else
      fputs(")\n", out);
    return;
  }
  case IR_STMT_STORE:
    fputs("store(", out);
    expr_print(s->expr, out, 0);
    fprintf(out, ", %u) := ", (unsigned)s->local);
    expr_print(s->fields[0], out, 0);
    fputs("\n", out);
    return;
  }
}

static void block_print(const IrBlock *b, FILE *out, unsigned depth) {
  size_t i;
  if (depth > IR_PRINT_DEPTH_MAX) {
    fputs("...\n", out);
    return;
  }
  for (i = 0; i < b->count; i++)
    stmt_print(b->items[i], out, depth);
}

static const char *scalar_word(IrScalar s) {
  switch (s) {
  case IR_SCALAR_NAT:
    return "nat";
  case IR_SCALAR_FLAG:
    return "flag";
  case IR_SCALAR_U256:
    return "u256";
  case IR_SCALAR_ADDR:
    return "addr";
  }
  return "?";
}

/* S3 U6a part c: the IR scalar of an entry kind. */
static IrScalar scalar_of(EntryKind kind) {
  switch (kind) {
  case ENTRY_NAT:
    return IR_SCALAR_NAT;
  case ENTRY_FLAG:
    return IR_SCALAR_FLAG;
  case ENTRY_U256:
    return IR_SCALAR_U256;
  case ENTRY_ADDR:
    return IR_SCALAR_ADDR;
  }
  return IR_SCALAR_NAT;
}

/* S4 U3b: the IR result form of an entry. */
static IrResultForm form_of(ResultForm form) {
  switch (form) {
  case RESULT_VALUE:
    return IR_RESULT_VALUE;
  case RESULT_ENTRY:
  case RESULT_HOOK:
    return IR_RESULT_ENTRY;
  }
  return IR_RESULT_VALUE;
}

/* S4 U3b: the word before the result scalar of a func line. */
static const char *form_word(IrResultForm form) {
  switch (form) {
  case IR_RESULT_VALUE:
    return "";
  case IR_RESULT_ENTRY:
    return "entry ";
  }
  return "";
}

void ir_print(const IrProgram *prog, FILE *out) {
  size_t i;
  size_t k;
  for (i = 0; i < prog->func_count; i++) {
    const IrFunc *fn = &prog->funcs[i];
    fprintf(out, "func %s (", fn->name);
    for (k = 0; k < fn->param_count; k++)
      fprintf(out, "%s%s", k == 0 ? "" : ", ", scalar_word(fn->params[k]));
    fprintf(out, ") -> %s%s, %u locals\n", form_word(fn->form), scalar_word(fn->result), (unsigned)fn->local_count);
    block_print(&fn->body, out, 1u);
  }
}

static int lower(Low *l, Buf *b, const Value *v, Operand *out);
static int kmap_of(Low *l, Buf *b, const Value *v, Operand *out);

static int closure(Low *l) {
  return diag_fail(l->m->diag, "REFUSE_RUNTIME_CLOSURE", l->m->def, "a function value must exist at run time (HOST-LIMIT)");
}

/* bylaw-lang S1 U4a: a stuck elim has no Wasm lowering yet; either and option lower. */
static int elim_refused(Low *l) {
  return diag_fail(l->m->diag, "REFUSE_ELIM", l->m->def, "an elim on a run-time value has no Wasm lowering yet; use either (HOST-LIMIT)");
}

/* bylaw-lang S5 U4a (D7): an unapplied govParam has no Wasm lowering. */
static int gov_refused(Low *l) {
  return diag_fail(l->m->diag, "REFUSE_LOWER", l->m->def,
                   "an unapplied govParam has no Wasm lowering; apply it to an index (fun i => govParam i)");
}

/* S5 U4a (D7): read word W of the persistent governance slot at address 0. */
static int gov_word(Low *l, uint32_t w, Operand *out) {
  *out = operand(ex_load(l, ex_const(l, 0), w));
  return out->w != NULL;
}

/* S5 U4a (D7): branch-free, overflow-safe address of govParam(x) in the slot,
   falling back to the 4-limb zero block at GOV_AT_ZERO when x >= param_count. */
static int gov_param(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  const IrExpr *cnt;
  const IrExpr *inr;
  const IrExpr *off;
  const IrExpr *addr;
  if (!lower(l, b, v->args[0], &x))
    return 0;
  cnt = ex_load(l, ex_const(l, 0), GOV_W_PARAM_COUNT);
  inr = ex_bin(l, IR_OP_SUB, ex_const(l, 1), ex_bin(l, IR_OP_LE, cnt, x.w));
  off = ex_bin(l, IR_OP_SUB,
               ex_bin(l, IR_OP_ADD, ex_const(l, GOV_AT_PARAMS), ex_bin(l, IR_OP_MUL, x.w, ex_const(l, 32))),
               ex_const(l, GOV_AT_ZERO));
  addr = ex_bin(l, IR_OP_ADD, ex_const(l, GOV_AT_ZERO), ex_bin(l, IR_OP_MUL, inr, off));
  *out = operand(addr);
  return out->w != NULL;
}

/* 1 when the evaluator gave a value, else 0 after a diagnostic. */
static int got(Low *l, const Value *v) {
  return v != NULL ? 1 : (l->m->diag->set ? 0 : internal(l, "a missing value"));
}

/* RES := the lowering of V. */
static int lower_into(Low *l, Buf *b, const Value *v, Slot res) {
  Operand o;
  return lower(l, b, v, &o) && store(l, b, res, o);
}

/* RES := FN applied to N new variables, one for each operand of ARGS. */
static int apply_into(Low *l, Buf *b, const Value *fn, const Operand *args, uint32_t n, Slot res) {
  const Value *v = fn;
  const Value *x;
  uint32_t i;
  for (i = 0; i < n && v != NULL; i++) {
    x = fresh(l, args[i]);
    v = x == NULL ? NULL : apply_value(l->m, v, x);
  }
  return got(l, v) && lower_into(l, b, v, res);
}

/* A new block [TAG, the lowering of each of the N values of ARGS]. */
static int ctor_block(Low *l, Buf *b, uint64_t tag, const Value *const *args, uint32_t n, Operand *out) {
  Operand *ops = arena_alloc(l->m->arena, ((size_t)n + 1u) * sizeof *ops);
  uint32_t i;
  if (ops == NULL)
    return oom(l);
  for (i = 0; i < n; i++)
    if (!lower(l, b, args[i], &ops[i]))
      return 0;
  return block_ops(l, b, tag, ops, n, out);
}

/* A constructor with fewer arguments than its arity is a function. */
static int ctor_full(Low *l, Buf *b, const Value *v, uint32_t skip, uint32_t n, uint64_t tag, Operand *out) {
  return v->argc < skip + n ? closure(l) : ctor_block(l, b, tag, v->args + skip, n, out);
}

static int lower_ctor(Low *l, Buf *b, const Value *v, Operand *out) {
  const CtorInfo *c = &l->m->ctors[v->inst];
  const FamilyInfo *fam = &l->m->families[c->family];
  return ctor_full(l, b, v, fam->param_count, c->field_count, v->inst - fam->first_ctor, out);
}

/* A canonical value. An eliminator here has too few arguments, so it is a
   function. */
static int lower_canon(Low *l, Buf *b, const Value *v, Operand *out) {
  switch (v->op) {
  case OP_NAT:
  case OP_FLAG:
  case OP_UNIT:
  case OP_PROD:
  case OP_SUM:
  case OP_OPTION:
  case OP_LIST:
  case OP_EQ:
  case OP_FAMILY:
  case OP_UNIT_VAL:
  case OP_FLAG_NO:
  case OP_REFL:
  case OP_U256:
  case OP_G1:
  case OP_ADDR:
  case OP_KMAP:
  case OP_ENTRY:
    return give(l, out, 0);
  case OP_FLAG_YES:
    return give(l, out, 1);
  case OP_PAIR:
  case OP_PACK:
    return ctor_full(l, b, v, 0, 2, 0, out);
  case OP_INL:
    return ctor_full(l, b, v, 0, 1, 0, out);
  case OP_INR:
  case OP_SOME:
    return ctor_full(l, b, v, 0, 1, 1, out);
  case OP_NONE:
  case OP_NIL:
    return ctor_full(l, b, v, 0, 0, 0, out);
  case OP_CONS:
    return ctor_full(l, b, v, 0, 2, 1, out);
  case OP_CTOR:
    return lower_ctor(l, b, v, out);
  case OP_OK: /* S4 U3b: the tag is the status of Q-S4-5 */
    return ctor_full(l, b, v, 0, 1, 0, out);
  case OP_REFUSED:
    return ctor_full(l, b, v, 0, 1, 1, out);
  case OP_UNDERFUNDED:
    return ctor_full(l, b, v, 0, 1, 2, out);
  case OP_FIRST:
  case OP_SECOND:
  case OP_EITHER:
  case OP_OPTION_ELIM:
  case OP_ENTRY_ELIM:
  case OP_ELIM:
  case OP_PURE:
  case OP_MAP:
  case OP_BIND:
  case OP_FOLD_NAT:
  case OP_FOLD_LIST:
  case OP_FOLD_FAMILY:
  case OP_UNFOLD:
  case OP_FILTER:
  case OP_WITNESS:
  case OP_PAYLOAD:
  case OP_SYMM:
  case OP_TRANS:
  case OP_TRANSPORT:
  case OP_CONG:
  case OP_NAT_ADD:
  case OP_NAT_SUB:
  case OP_NAT_MUL:
  case OP_NAT_EQ:
  case OP_NAT_LE:
  case OP_NAT_ADD_OK:
  case OP_NAT_MUL_OK:
  case OP_FLAG_IF:
  case OP_PROJ:
  case OP_U256_ADD:
  case OP_U256_SUB:
  case OP_U256_LE:
  case OP_U256_EQ:
  case OP_TO_U256:
  case OP_TO_NAT:
  case OP_ADDR_EQ:
  case OP_ADDR_TO_U256:
  case OP_U256_ADD_OK:
  case OP_U256_MUL:
  case OP_U256_MUL_OK:
  case OP_G1_OF:
  case OP_G1_X:
  case OP_G1_Y:
  case OP_HASH:
  case OP_EC_ADD:
  case OP_EC_MUL:
  case OP_ZK_KEY:
  case OP_ZK_HP_AT:
  case OP_ZK_SIGN_AT:
  case OP_ZK_VERIFY_AT:
  case OP_KMAP_GET:
  case OP_KMAP_SET:
    return closure(l);
  case OP_G1_GEN: {
    Operand gx;
    Operand gy;
    Operand ops[2];
    const IrExpr **xf = arena_alloc(l->m->arena, 4u * sizeof *xf);
    const IrExpr **yf = arena_alloc(l->m->arena, 4u * sizeof *yf);
    IrStmt *sx = stmt_new(l, IR_STMT_ALLOC);
    IrStmt *sy = stmt_new(l, IR_STMT_ALLOC);
    if (xf == NULL || yf == NULL || sx == NULL || sy == NULL)
      return (xf == NULL || yf == NULL) ? oom(l) : 0;
    xf[0] = ex_const(l, 1); xf[1] = ex_const(l, 0); xf[2] = ex_const(l, 0); xf[3] = ex_const(l, 0);
    yf[0] = ex_const(l, 2); yf[1] = ex_const(l, 0); yf[2] = ex_const(l, 0); yf[3] = ex_const(l, 0);
    sx->local = local_new(l); sx->fields = xf; sx->field_count = 4u;
    sy->local = local_new(l); sy->fields = yf; sy->field_count = 4u;
    gx = operand(ex_local(l, sx->local));
    gy = operand(ex_local(l, sy->local));
    ops[0] = gx;
    ops[1] = gy;
    return xf[0] != NULL && xf[1] != NULL && xf[2] != NULL && xf[3] != NULL &&
           yf[0] != NULL && yf[1] != NULL && yf[2] != NULL && yf[3] != NULL &&
           gx.w != NULL && gy.w != NULL && emit(l, b, sx) && emit(l, b, sy) &&
           block_ops(l, b, 0, ops, 2u, out);
  }
  case OP_KMAP_OF:
    return kmap_of(l, b, v, out);
  case OP_GOV_EPOCH:
  case OP_GOV_RULESET:
  case OP_GOV_PARAM:
    return gov_refused(l);
  }
  return internal(l, "an unknown operation");
}

/* S3 U6a part b (design D1 and section 2): a word value (U256 or Addr) is
   the address of a block of four IR words with no tag word; word K is limb
   K, limb 0 the least significant. Only lower_stuck lowers a word operation
   (H4): lower_canon gets a function value and gives closure(l). */

/* A new word block [W0, W1, W2, W3]. */
static int word_block(Low *l, Buf *b, const IrExpr *w0, const IrExpr *w1, const IrExpr *w2, const IrExpr *w3,
                      Operand *out) {
  const IrExpr **fields = arena_alloc(l->m->arena, 4u * sizeof *fields);
  IrStmt *s = stmt_new(l, IR_STMT_ALLOC);
  if (fields == NULL || s == NULL)
    return fields == NULL ? oom(l) : 0;
  fields[0] = w0;
  fields[1] = w1;
  fields[2] = w2;
  fields[3] = w3;
  s->local = local_new(l);
  s->fields = fields;
  s->field_count = 4u;
  *out = operand(ex_local(l, s->local));
  return w0 != NULL && w1 != NULL && w2 != NULL && w3 != NULL && emit(l, b, s);
}

/* A word literal (VAL_WORD): ALLOC of its four limbs as CONST. */
static int word_lit(Low *l, Buf *b, const Value *v, Operand *out) {
  const uint64_t *k = v->word->limb;
  return word_block(l, b, ex_const(l, k[0]), ex_const(l, k[1]), ex_const(l, k[2]), ex_const(l, k[3]), out);
}

/* Limb K of the word at X; with NEG, NOT of it = SUB(2^64 - 1, x_K), which
   does not truncate. */
static const IrExpr *word_limb(Low *l, const IrExpr *x, uint32_t k, int neg) {
  const IrExpr *w = ex_load(l, x, k);
  return neg ? ex_bin(l, IR_OP_SUB, ex_const(l, UINT64_MAX), w) : w;
}

/* The carry chain of X + Y (Y negated with NEG) from the carry C0: S[K] =
   ADD(t_K, c) with t_K = ADD(x_K, y_K); the last carry goes to *C. The two
   carries of one limb are not 1 together, so their ADD is their OR. */
static int word_chain(Low *l, Buf *b, const IrExpr *x, const IrExpr *y, int neg, uint64_t c0, Operand *s,
                      Operand *c) {
  uint32_t k;
  if (!give(l, c, c0))
    return 0;
  for (k = 0; k < 4u; k++) {
    Operand t;
    const IrExpr *xk = ex_load(l, x, k);
    const IrExpr *yk = word_limb(l, y, k, neg);
    const IrExpr *carry;
    if (!atom_to(l, b, ex_bin(l, IR_OP_ADD, xk, yk), &t) || !atom_to(l, b, ex_bin(l, IR_OP_ADD, t.w, c->w), &s[k]))
      return 0;
    carry = ex_bin(l, IR_OP_ADD, ex_bin(l, IR_OP_ADD_CARRY, xk, yk), ex_bin(l, IR_OP_ADD_CARRY, t.w, c->w));
    if (!atom_to(l, b, carry, c))
      return 0;
  }
  return 1;
}

/* The terms of limbs 1 to 3 of a word product (U6b design (b)): OP on limb
   I of X and limb J of Y, with L = MUL (the low word) and H = MUL_HIGH (the
   high word). Limb 1: H00, L01, L10. Limb 2: H01, H10, L02, L11, L20. Limb
   3: H02, H11, H20, L03, L12, L21, L30. */
typedef struct {
  IrOp op;
  uint32_t i;
  uint32_t j;
} LimbTerm;

static const LimbTerm mul_terms[15] = {
    {IR_OP_MUL_HIGH, 0, 0}, {IR_OP_MUL, 0, 1},      {IR_OP_MUL, 1, 0},      {IR_OP_MUL_HIGH, 0, 1},
    {IR_OP_MUL_HIGH, 1, 0}, {IR_OP_MUL, 0, 2},      {IR_OP_MUL, 1, 1},      {IR_OP_MUL, 2, 0},
    {IR_OP_MUL_HIGH, 0, 2}, {IR_OP_MUL_HIGH, 1, 1}, {IR_OP_MUL_HIGH, 2, 0}, {IR_OP_MUL, 0, 3},
    {IR_OP_MUL, 1, 2},      {IR_OP_MUL, 2, 1},      {IR_OP_MUL, 3, 0}};

/* A limb of a word product: *S gets the sum modulo 2^64 of *C (the carry
   count of the limb below) and the N terms T; *C gets the count of its
   carries (at most 7, so no ADD wraps). atom_to after each step keeps the
   IR flat. */
static int word_limb_sum(Low *l, Buf *b, const IrExpr *x, const IrExpr *y, const LimbTerm *t, uint32_t n, Operand *s,
                         Operand *c) {
  uint32_t k;
  *s = *c;
  if (!give(l, c, 0))
    return 0;
  for (k = 0; k < n; k++) {
    Operand p;
    Operand acc = *s;
    if (!atom_to(l, b, ex_bin(l, t[k].op, ex_load(l, x, t[k].i), ex_load(l, y, t[k].j)), &p) ||
        !atom_to(l, b, ex_bin(l, IR_OP_ADD, c->w, ex_bin(l, IR_OP_ADD_CARRY, acc.w, p.w)), c) ||
        !atom_to(l, b, ex_bin(l, IR_OP_ADD, acc.w, p.w), s))
      return 0;
  }
  return 1;
}

/* The product of the words at X and Y: S[0..3] get the product modulo
   2^256. With OVER, *OVER is 0 if and only if the product is at most
   2^256 - 1: the sum of the carry count of limb 3, MUL_CARRY of each pair
   with i + j = 3, and MUL(LE(1, x_i), LE(1, y_j)) of each pair with
   i + j >= 4 (each term that is not 0 is at least 2^256). The sum is at
   most 17. */
static int word_mul(Low *l, Buf *b, const IrExpr *x, const IrExpr *y, Operand *s, Operand *over) {
  Operand c;
  uint32_t i;
  if (!give(l, &c, 0) || !atom_to(l, b, ex_bin(l, IR_OP_MUL, ex_load(l, x, 0), ex_load(l, y, 0)), &s[0]) ||
      !word_limb_sum(l, b, x, y, mul_terms, 3u, &s[1], &c) ||
      !word_limb_sum(l, b, x, y, mul_terms + 3, 5u, &s[2], &c) ||
      !word_limb_sum(l, b, x, y, mul_terms + 8, 7u, &s[3], &c))
    return 0;
  if (over == NULL)
    return 1;
  *over = c;
  for (i = 0; i < 4u; i++) {
    uint32_t j;
    for (j = 3u - i; j < 4u; j++) {
      const IrExpr *xi = ex_load(l, x, i);
      const IrExpr *yj = ex_load(l, y, j);
      const IrExpr *term = i + j == 3u ? ex_bin(l, IR_OP_MUL_CARRY, xi, yj)
                                       : ex_bin(l, IR_OP_MUL, ex_bin(l, IR_OP_LE, ex_const(l, 1), xi),
                                                ex_bin(l, IR_OP_LE, ex_const(l, 1), yj));
      if (!atom_to(l, b, ex_bin(l, IR_OP_ADD, over->w, term), over))
        return 0;
    }
  }
  return 1;
}

/* The word operations of rows U6a (design section 2) and U6b. */
typedef enum {
  WORD_OF_NAT,
  WORD_TO_NAT,
  WORD_ADDR_TO_U256,
  WORD_ADD,
  WORD_SUB,
  WORD_ADD_OK,
  WORD_LE,
  WORD_EQ,
  WORD_MUL,
  WORD_MUL_OK
} WordOp;

/* EQ of limb K of X and limb K of Y. */
static const IrExpr *word_eq_at(Low *l, const IrExpr *x, const IrExpr *y, uint32_t k) {
  return ex_bin(l, IR_OP_EQ, ex_load(l, x, k), ex_load(l, y, k));
}

/* The word operation OP on the arguments of V. u256Sub gives ALLOC
   [MUL(s_K, k)] with k = the last carry of a + NOT b + 1: 0 when a < b (H1:
   u256_sub truncates at 0, as natSub). u256Le is the last carry of
   b + NOT a + 1. addrToU256 gives the same pointer (D1, D4). */
static int word_op(Low *l, Buf *b, const Value *v, WordOp op, Operand *out) {
  Operand x;
  Operand y;
  Operand s[4];
  Operand c;
  if (!lower(l, b, v->args[0], &x))
    return 0;
  switch (op) {
  case WORD_OF_NAT:
    return word_block(l, b, x.w, ex_const(l, 0), ex_const(l, 0), ex_const(l, 0), out);
  case WORD_TO_NAT:
    return atom_to(l, b, ex_load(l, x.w, 0), out);
  case WORD_ADDR_TO_U256:
    *out = x;
    return 1;
  case WORD_ADD:
    return lower(l, b, v->args[1], &y) && word_chain(l, b, x.w, y.w, 0, 0, s, &c) &&
           word_block(l, b, s[0].w, s[1].w, s[2].w, s[3].w, out);
  case WORD_SUB:
    return lower(l, b, v->args[1], &y) && word_chain(l, b, x.w, y.w, 1, 1, s, &c) &&
           word_block(l, b, ex_bin(l, IR_OP_MUL, s[0].w, c.w), ex_bin(l, IR_OP_MUL, s[1].w, c.w),
                      ex_bin(l, IR_OP_MUL, s[2].w, c.w), ex_bin(l, IR_OP_MUL, s[3].w, c.w), out);
  case WORD_ADD_OK:
    return lower(l, b, v->args[1], &y) && word_chain(l, b, x.w, y.w, 0, 0, s, &c) &&
           atom_to(l, b, ex_bin(l, IR_OP_EQ, c.w, ex_const(l, 0)), out);
  case WORD_LE:
    return lower(l, b, v->args[1], &y) && word_chain(l, b, y.w, x.w, 1, 1, s, out);
  case WORD_EQ:
    return lower(l, b, v->args[1], &y) &&
           atom_to(l, b,
                   ex_bin(l, IR_OP_EQ,
                          ex_bin(l, IR_OP_ADD, ex_bin(l, IR_OP_ADD, word_eq_at(l, x.w, y.w, 0), word_eq_at(l, x.w, y.w, 1)),
                                 ex_bin(l, IR_OP_ADD, word_eq_at(l, x.w, y.w, 2), word_eq_at(l, x.w, y.w, 3))),
                          ex_const(l, 4)),
                   out);
  case WORD_MUL:
    return lower(l, b, v->args[1], &y) && word_mul(l, b, x.w, y.w, s, NULL) &&
           word_block(l, b, s[0].w, s[1].w, s[2].w, s[3].w, out);
  case WORD_MUL_OK:
    return lower(l, b, v->args[1], &y) && word_mul(l, b, x.w, y.w, s, &c) &&
           atom_to(l, b, ex_bin(l, IR_OP_EQ, c.w, ex_const(l, 0)), out);
  }
  return internal(l, "an unknown word operation");
}

/* S6 U3: generator G = (1, 2) as a 2-word G1 pair [0, ptr_x, ptr_y]. */
static int g1_gen_op(Low *l, Buf *b, Operand *out) {
  Operand ops[2];
  return word_block(l, b, ex_const(l, 1), ex_const(l, 0), ex_const(l, 0), ex_const(l, 0), &ops[0]) &&
         word_block(l, b, ex_const(l, 2), ex_const(l, 0), ex_const(l, 0), ex_const(l, 0), &ops[1]) &&
         block_ops(l, b, 0, ops, 2u, out);
}

/* S6 U3: static ring length in 1..BLSAG_RING_MAX when V is a closed list
   spine of valid ring size; else 0 (dynamic bound BLSAG_RING_MAX). */
static uint32_t static_ring_len(const Value *v) {
  uint32_t k = 0;
  while (val_is(v, OP_CONS) && k <= BLSAG_RING_MAX) {
    k++;
    v = v->args[1];
  }
  return (val_is(v, OP_NIL) && k >= 1u && k <= BLSAG_RING_MAX) ? k : 0u;
}

/* S6 U3 (Q-S3-15 (a)): lower a crypto intrinsic to IR_STMT_CRYPTO. */
static int crypto_op(Low *l, Buf *b, const Value *v, IrCryptoOp op, uint32_t argc,
                     uint32_t ring_bound, Operand *out) {
  const IrExpr **fields = arena_alloc(l->m->arena, (size_t)argc * sizeof *fields);
  IrStmt *s = stmt_new(l, IR_STMT_CRYPTO);
  uint32_t i;
  if (fields == NULL || s == NULL)
    return fields == NULL ? oom(l) : 0;
  for (i = 0; i < argc; i++) {
    Operand arg;
    if (!lower(l, b, v->args[i], &arg))
      return 0;
    fields[i] = arg.w;
  }
  s->local = local_new(l);
  s->crypto_op = op;
  s->fields = fields;
  s->field_count = argc;
  s->ring_bound = ring_bound;
  l->uses_bn254 = 1;
  *out = operand(ex_local(l, s->local));
  return out->w != NULL && emit(l, b, s);
}

/* A Nat operation. ADD and MUL wrap: the checker proved the fit (rule R1). */
static int nat_bin(Low *l, Buf *b, const Value *v, IrOp op, Operand *out) {
  Operand x;
  Operand y;
  if (!lower(l, b, v->args[0], &x) || !lower(l, b, v->args[1], &y))
    return 0;
  return atom_to(l, b, ex_bin(l, op, x.w, y.w), out);
}

/* natAddOk and natMulOk (S2 U1a): 1 when CARRY (ADD_CARRY or MUL_CARRY) is
   0. No new IR op: the Wasm form is the carry test of src/wasm.c, then
   i64.eq 0. */
static int nat_fit(Low *l, Buf *b, const Value *v, IrOp carry, Operand *out) {
  Operand x;
  Operand y;
  if (!lower(l, b, v->args[0], &x) || !lower(l, b, v->args[1], &y))
    return 0;
  return atom_to(l, b, ex_bin(l, IR_OP_EQ, ex_bin(l, carry, x.w, y.w), ex_const(l, 0)), out);
}

/* Field K of the block X. */
static int field_of(Low *l, Buf *b, const Value *xv, uint32_t k, Operand *out) {
  Operand x;
  Slot res = slot_new(l);
  Buf in = buf_under(b);
  *out = slot_get(l, res);
  return lower(l, b, xv, &x) && store(l, &in, res, field_op(l, x.w, k)) && splice(l, b, &in);
}

static int flag_if(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand c;
  Slot res = slot_new(l);
  Buf yes = buf_under(b);
  Buf no = buf_under(b);
  Buf in = buf_under(b);
  *out = slot_get(l, res);
  return lower(l, b, v->args[0], &c) && lower_into(l, &yes, v->args[1], res) && lower_into(l, &no, v->args[2], res) &&
         if_flag(l, &in, c.w, &yes, &no) && splice(l, b, &in);
}

/* SWITCH on the tag of X, N arms. Arm I applies CASES[I] to the FIELDS[I]
   fields of the block (with 0 fields, the arm lowers CASES[I]). */
static int cases_of(Low *l, Buf *b, const Value *xv, const Value *const *cases, const uint32_t *fields, uint32_t n, Operand *out) {
  IrBlock *arms = arena_alloc(l->m->arena, ((size_t)n + 1u) * sizeof *arms);
  Operand *args;
  Operand x;
  Slot res = slot_new(l);
  Buf in = buf_under(b);
  Buf arm;
  uint32_t i;
  uint32_t k;
  *out = slot_get(l, res);
  if (arms == NULL)
    return oom(l);
  if (!lower(l, b, xv, &x))
    return 0;
  for (i = 0; i < n; i++) {
    arm = buf_under(b);
    args = arena_alloc(l->m->arena, ((size_t)fields[i] + 1u) * sizeof *args);
    if (args == NULL)
      return oom(l);
    for (k = 0; k < fields[i]; k++)
      if (!field_at(l, &arm, x.w, k, &args[k]))
        return 0;
    if (!apply_into(l, &arm, cases[i], args, fields[i], res))
      return 0;
    arms[i] = block_of(&arm);
  }
  return st_switch(l, &in, ex_load(l, x.w, 0), arms, n) && splice(l, b, &in);
}

static int two_cases(Low *l, Buf *b, const Value *v, uint32_t none_fields, Operand *out) {
  uint32_t fields[2];
  fields[0] = none_fields;
  fields[1] = 1;
  return cases_of(l, b, v->args[2], v->args, fields, 2, out);
}

/* S6 U4 (D1): entry f r u e lowers via a 3-arm SWITCH on tag 0/1/2 (ok,
   refused, underfunded), each arm taking field 0 (payload or code). */
static int three_cases(Low *l, Buf *b, const Value *v, Operand *out) {
  static const uint32_t fields[3] = {1u, 1u, 1u};
  return cases_of(l, b, v->args[3], v->args, fields, 3u, out);
}

/* S6 U4 (D2..D7): Map K V lowering via uniform 9-word (72-byte) per-call
   scratch overlay nodes: [next, k0..k3, v0..v3]. An empty map is 0; a live
   node at byte address P has handle P + 1 so address 0 (heap_base == 0 in
   non-governed modules) never collides with empty map 0. */
static int kmap_ksort(Low *l, uint32_t inst, uint32_t *out) {
  if (inst != KMAP_KEY_SCALAR && inst != KMAP_KEY_WORD)
    return internal(l, "a map op without a key sort");
  *out = inst;
  return 1;
}

static int kmap_vsort(Low *l, const Value *vt, uint32_t *out) {
  if (val_is(vt, OP_NAT) || val_is(vt, OP_FLAG)) {
    *out = KMAP_KEY_SCALAR;
    return 1;
  }
  if (val_is(vt, OP_U256) || val_is(vt, OP_ADDR)) {
    *out = KMAP_KEY_WORD;
    return 1;
  }
  return internal(l, "a map value type that is not a word type");
}

static int kmap_lit_limbs(Low *l, const Value *v, uint64_t limbs[4]) {
  if (v->kind == VAL_NAT) {
    limbs[0] = v->nat;
    limbs[1] = 0;
    limbs[2] = 0;
    limbs[3] = 0;
    return 1;
  }
  if (v->kind == VAL_WORD) {
    limbs[0] = v->word->limb[0];
    limbs[1] = v->word->limb[1];
    limbs[2] = v->word->limb[2];
    limbs[3] = v->word->limb[3];
    return 1;
  }
  if (val_is(v, OP_FLAG_YES) || val_is(v, OP_FLAG_NO)) {
    limbs[0] = val_is(v, OP_FLAG_YES) ? 1u : 0u;
    limbs[1] = 0;
    limbs[2] = 0;
    limbs[3] = 0;
    return 1;
  }
  return internal(l, "a map literal item that is not a literal");
}

static int kmap_alloc_node(Low *l, Buf *b, const IrExpr *next, const IrExpr *const *k,
                           const IrExpr *const *val, Operand *out) {
  const IrExpr **fields = arena_alloc(l->m->arena, 9u * sizeof *fields);
  IrStmt *s = stmt_new(l, IR_STMT_ALLOC);
  uint32_t ref;
  uint32_t i;
  if (fields == NULL || s == NULL)
    return fields == NULL ? oom(l) : 0;
  if (next == NULL)
    return 0;
  fields[0] = next;
  for (i = 0; i < 4u; i++) {
    if (k[i] == NULL || val[i] == NULL)
      return 0;
    fields[1u + i] = k[i];
    fields[5u + i] = val[i];
  }
  s->local = local_new(l);
  s->fields = fields;
  s->field_count = 9u;
  ref = local_new(l);
  *out = operand(ex_local(l, ref));
  return out->w != NULL && emit(l, b, s) &&
         set(l, b, ref, ex_bin(l, IR_OP_ADD, ex_local(l, s->local), ex_const(l, 1)));
}

static int kmap_of(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand cur;
  uint32_t i;
  if (v->argc % 2u != 0u)
    return internal(l, "a map literal with an odd item count");
  if (!give(l, &cur, 0))
    return 0;
  for (i = v->argc; i >= 2u; i -= 2u) {
    uint64_t kl[4];
    uint64_t vl[4];
    const IrExpr *ke[4];
    const IrExpr *ve[4];
    uint32_t j;
    if (!kmap_lit_limbs(l, v->args[i - 2u], kl) || !kmap_lit_limbs(l, v->args[i - 1u], vl))
      return 0;
    for (j = 0; j < 4u; j++) {
      ke[j] = ex_const(l, kl[j]);
      ve[j] = ex_const(l, vl[j]);
    }
    if (!kmap_alloc_node(l, b, cur.w, ke, ve, &cur))
      return 0;
  }
  *out = cur;
  return 1;
}

static int kmap_widen(Low *l, Buf *b, uint32_t sort, Operand x, int save_limbs, const IrExpr *out[4]) {
  uint32_t i;
  if (sort == KMAP_KEY_SCALAR) {
    out[0] = atom(l, b, x.w);
    out[1] = ex_const(l, 0);
    out[2] = ex_const(l, 0);
    out[3] = ex_const(l, 0);
  } else {
    const IrExpr *p = atom(l, b, x.w);
    for (i = 0; i < 4u; i++) {
      const IrExpr *limb = ex_load(l, p, i);
      out[i] = save_limbs ? atom(l, b, limb) : limb;
    }
  }
  return out[0] != NULL && out[1] != NULL && out[2] != NULL && out[3] != NULL;
}

/* S6 U5: 1 when words 1..4 of the block at BASE_ADDR equal K[0..3]. */
static const IrExpr *kmap_key_eq(Low *l, const IrExpr *base_addr, const IrExpr *const *k) {
  const IrExpr *eq0 = ex_bin(l, IR_OP_EQ, ex_load(l, base_addr, 1u), k[0]);
  const IrExpr *eq1 = ex_bin(l, IR_OP_EQ, ex_load(l, base_addr, 2u), k[1]);
  const IrExpr *eq2 = ex_bin(l, IR_OP_EQ, ex_load(l, base_addr, 3u), k[2]);
  const IrExpr *eq3 = ex_bin(l, IR_OP_EQ, ex_load(l, base_addr, 4u), k[3]);
  const IrExpr *sum = ex_bin(l, IR_OP_ADD, ex_bin(l, IR_OP_ADD, eq0, eq1), ex_bin(l, IR_OP_ADD, eq2, eq3));
  return ex_bin(l, IR_OP_EQ, sum, ex_const(l, 4));
}

/* S6 U5: 1 when all 4 limbs of V[0..3] are zero. */
static const IrExpr *kmap_val_is_zero(Low *l, const IrExpr *const *v) {
  const IrExpr *z0 = ex_bin(l, IR_OP_EQ, v[0], ex_const(l, 0));
  const IrExpr *z1 = ex_bin(l, IR_OP_EQ, v[1], ex_const(l, 0));
  const IrExpr *z2 = ex_bin(l, IR_OP_EQ, v[2], ex_const(l, 0));
  const IrExpr *z3 = ex_bin(l, IR_OP_EQ, v[3], ex_const(l, 0));
  const IrExpr *sum = ex_bin(l, IR_OP_ADD, ex_bin(l, IR_OP_ADD, z0, z1), ex_bin(l, IR_OP_ADD, z2, z3));
  return ex_bin(l, IR_OP_EQ, sum, ex_const(l, 4));
}

static int kmap_zero_into(Low *l, Buf *b, uint32_t vsort, Slot res) {
  Operand zero;
  if (vsort == KMAP_KEY_SCALAR)
    return set(l, b, res.w, ex_const(l, 0));
  return word_block(l, b, ex_const(l, 0), ex_const(l, 0), ex_const(l, 0), ex_const(l, 0), &zero) &&
         store(l, b, res, zero);
}

/* S6 U4 (D7), S6 U5 (D7, DV7): base-table probe on stateful programs; zero value on U4. */
static int kmap_miss(Low *l, Buf *b, uint32_t vsort, const IrExpr *const *k,
                     const IrExpr *root, Slot res) {
  Buf probe_arm;
  Buf zero_arm;
  Buf loop_b;
  Buf live_b;
  Buf live_no;
  Buf hit_b;
  Buf miss_b;
  Buf hit_set;
  Buf hit_skip;
  uint32_t tbase;
  uint32_t idx;
  uint32_t cont;
  uint32_t ent;
  uint32_t thit;
  Operand wval;
  if (l->state == NULL || !l->state->active || root == NULL)
    return kmap_zero_into(l, b, vsort, res);
  probe_arm = buf_under(b);
  zero_arm = buf_under(b);
  loop_b = buf_under(&probe_arm);
  live_b = buf_under(&loop_b);
  live_no = buf_under(&loop_b);
  hit_set = buf_under(&live_b);
  hit_skip = buf_under(&live_b);
  hit_b = buf_under(&probe_arm);
  miss_b = buf_under(&probe_arm);
  tbase = local_new(l);
  idx = local_new(l);
  cont = local_new(l);
  ent = local_new(l);
  thit = local_new(l);
  if (!set(l, &probe_arm, tbase, ex_bin(l, IR_OP_SUB, root, ex_const(l, 2))) ||
      !set(l, &probe_arm, idx, ex_const(l, 0)) ||
      !set(l, &probe_arm, cont, ex_const(l, 1)) ||
      !set(l, &probe_arm, thit, ex_const(l, 0)))
    return 0;
  if (!set(l, &loop_b, ent,
           ex_bin(l, IR_OP_ADD, ex_local(l, tbase),
                  ex_bin(l, IR_OP_ADD, ex_const(l, 8),
                         ex_bin(l, IR_OP_MUL, ex_local(l, idx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES))))) ||
      !set(l, &hit_set, thit, ex_local(l, ent)) ||
      !set(l, &hit_set, cont, ex_const(l, 0)) ||
      !st_if(l, &live_b, kmap_key_eq(l, ex_local(l, ent), k), &hit_set, &hit_skip) ||
      !st_if(l, &loop_b, ex_load(l, ex_local(l, ent), 0u), &live_b, &live_no) ||
      !set(l, &loop_b, idx, ex_bin(l, IR_OP_ADD, ex_local(l, idx), ex_const(l, 1))) ||
      !st_while(l, &probe_arm, ex_const(l, CONTRACT_MAP_CAP), cont, &loop_b))
    return 0;
  if (vsort == KMAP_KEY_SCALAR) {
    if (!set(l, &hit_b, res.w, ex_load(l, ex_local(l, thit), 5u)))
      return 0;
  } else {
    /* DV7: copy into a fresh 32-byte scratch word_block so no live value or Out
       event aliases mutable persistent map table storage across commit writes. */
    if (!word_block(l, &hit_b,
                    ex_load(l, ex_local(l, thit), 5u),
                    ex_load(l, ex_local(l, thit), 6u),
                    ex_load(l, ex_local(l, thit), 7u),
                    ex_load(l, ex_local(l, thit), 8u), &wval) ||
        !store(l, &hit_b, res, wval))
      return 0;
  }
  if (!kmap_zero_into(l, &miss_b, vsort, res) ||
      !st_if(l, &probe_arm, ex_local(l, thit), &hit_b, &miss_b) ||
      !kmap_zero_into(l, &zero_arm, vsort, res))
    return 0;
  if (root->kind == IR_EXPR_CONST && (root->value & 7u) == 2u)
    return splice(l, b, &probe_arm);
  return st_if(l, b, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, root, ex_const(l, 7)), ex_const(l, 2)),
               &probe_arm, &zero_arm);
}

static int kmap_set(Low *l, Buf *b, const Value *v, Operand *out) {
  uint32_t ksort;
  uint32_t vsort;
  Operand map;
  Operand key;
  Operand val;
  const IrExpr *k[4];
  const IrExpr *ve[4];
  if (!kmap_ksort(l, v->inst, &ksort) || !kmap_vsort(l, v->args[0], &vsort))
    return 0;
  if (!lower(l, b, v->args[1], &map) || !lower(l, b, v->args[2], &key) ||
      !lower(l, b, v->args[3], &val) ||
      !kmap_widen(l, b, ksort, key, 0, k) ||
      !kmap_widen(l, b, vsort, val, 0, ve))
    return 0;
  return kmap_alloc_node(l, b, map.w, k, ve, out);
}

static int kmap_get(Low *l, Buf *b, const Value *v, Operand *out) {
  uint32_t ksort;
  uint32_t vsort;
  Operand map;
  Operand key;
  const IrExpr *k[4];
  uint32_t cur;
  uint32_t ptr;
  uint32_t hit;
  Slot res;
  Buf body = buf_under(b);
  Buf eq_yes = buf_under(&body);
  Buf eq_no = buf_under(&body);
  Buf found = buf_under(b);
  Buf miss = buf_under(b);
  const IrExpr *eq0;
  const IrExpr *eq1;
  const IrExpr *eq2;
  const IrExpr *eq3;
  const IrExpr *sum;
  const IrExpr *match;
  const IrExpr *found_val;
  if (!kmap_ksort(l, v->inst, &ksort) || !kmap_vsort(l, v->args[0], &vsort))
    return 0;
  if (!lower(l, b, v->args[1], &map) || !lower(l, b, v->args[2], &key) ||
      !kmap_widen(l, b, ksort, key, 1, k))
    return 0;
  if (l->state != NULL && l->state->active) {
    uint32_t cont;
    res = slot_new(l);
    *out = slot_get(l, res);
    if (out->w == NULL)
      return 0;
    if (map.w->kind == IR_EXPR_CONST && (map.w->value & 7u) == 2u)
      return kmap_miss(l, b, vsort, k, map.w, res);
    cur = local_new(l);
    ptr = local_new(l);
    hit = local_new(l);
    cont = local_new(l);
    if (!set(l, &body, ptr, ex_bin(l, IR_OP_SUB, ex_local(l, cur), ex_const(l, 1))) ||
        !set(l, &eq_yes, hit, ex_local(l, cur)) ||
        !set(l, &eq_yes, cur, ex_const(l, 0)) ||
        !set(l, &eq_yes, cont, ex_const(l, 0)) ||
        !set(l, &eq_no, cur, ex_load(l, ex_local(l, ptr), 0u)) ||
        !set(l, &eq_no, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) ||
        !st_if(l, &body, kmap_key_eq(l, ex_local(l, ptr), k), &eq_yes, &eq_no))
      return 0;
    found_val = vsort == KMAP_KEY_SCALAR
        ? ex_load(l, ex_bin(l, IR_OP_SUB, ex_local(l, hit), ex_const(l, 1)), 5u)
        : ex_bin(l, IR_OP_ADD, ex_local(l, hit), ex_const(l, 39));
    if (!set(l, &found, res.w, found_val) ||
        !kmap_miss(l, &miss, vsort, k, ex_local(l, cur), res))
      return 0;
    return set(l, b, cur, map.w) && set(l, b, hit, ex_const(l, 0)) &&
           set(l, b, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) &&
           st_while(l, b, ex_cells(l), cont, &body) &&
           st_if(l, b, ex_local(l, hit), &found, &miss);
  }
  cur = local_new(l);
  ptr = local_new(l);
  hit = local_new(l);
  res = slot_new(l);
  *out = slot_get(l, res);
  if (out->w == NULL)
    return 0;
  eq0 = ex_bin(l, IR_OP_EQ, ex_load(l, ex_local(l, ptr), 1u), k[0]);
  eq1 = ex_bin(l, IR_OP_EQ, ex_load(l, ex_local(l, ptr), 2u), k[1]);
  eq2 = ex_bin(l, IR_OP_EQ, ex_load(l, ex_local(l, ptr), 3u), k[2]);
  eq3 = ex_bin(l, IR_OP_EQ, ex_load(l, ex_local(l, ptr), 4u), k[3]);
  sum = ex_bin(l, IR_OP_ADD, ex_bin(l, IR_OP_ADD, eq0, eq1), ex_bin(l, IR_OP_ADD, eq2, eq3));
  match = ex_bin(l, IR_OP_EQ, sum, ex_const(l, 4));
  if (!set(l, &body, ptr, ex_bin(l, IR_OP_SUB, ex_local(l, cur), ex_const(l, 1))) ||
      !set(l, &eq_yes, hit, ex_local(l, cur)) || !set(l, &eq_yes, cur, ex_const(l, 0)) ||
      !set(l, &eq_no, cur, ex_load(l, ex_local(l, ptr), 0u)) ||
      !st_if(l, &body, match, &eq_yes, &eq_no))
    return 0;
  found_val = vsort == KMAP_KEY_SCALAR
      ? ex_load(l, ex_bin(l, IR_OP_SUB, ex_local(l, hit), ex_const(l, 1)), 5u)
      : ex_bin(l, IR_OP_ADD, ex_local(l, hit), ex_const(l, 39));
  if (!set(l, &found, res.w, found_val) || !kmap_miss(l, &miss, vsort, k, NULL, res))
    return 0;
  return set(l, b, cur, map.w) && set(l, b, hit, ex_const(l, 0)) &&
         st_while(l, b, ex_cells(l), cur, &body) &&
         st_if(l, b, ex_local(l, hit), &found, &miss);
}

/* A constructor without a recursive field. */
#define NO_REC UINT32_MAX

/* The recursive field of each list tag: nil has none, cons has the tail. */
static const uint32_t LIST_REC[2] = {NO_REC, 1u};

/* The locals of a walk: the reversed chain, its length, the node where the
   walk stopped, and the WHILE condition. */
typedef struct {
  uint32_t rev;
  uint32_t count;
  uint32_t cur;
  uint32_t cont;
} Walk;

static Walk walk_new(Low *l) {
  Walk w;
  w.rev = local_new(l);
  w.count = local_new(l);
  w.cur = local_new(l);
  w.cont = local_new(l);
  return w;
}

/* REV := a new chain cell [1, the word of OP, REV], and COUNT increases by
   1. */
static int chain_push(Low *l, Buf *b, const Walk *w, Operand op) {
  Operand ops[2];
  Operand c;
  ops[0] = op;
  ops[1] = operand(ex_local(l, w->rev));
  return block_ops(l, b, 1, ops, 2u, &c) && set(l, b, w->rev, c.w) &&
         set(l, b, w->count, ex_bin(l, IR_OP_ADD, ex_local(l, w->count), ex_const(l, 1)));
}

/* A walk step at a node whose recursive field is K: push the node, then go
   to field K. */
static int walk_step(Low *l, Buf *b, const Walk *w, uint32_t k) {
  const IrExpr *cur = ex_local(l, w->cur);
  return chain_push(l, b, w, operand(cur)) && set(l, b, w->cur, ex_load(l, cur, 1u + k));
}

/* The spine walk of X. A node with tag I has the recursive field REC[I] (or
   NO_REC). A node with a recursive field goes on the chain. The walk stops
   at a node without one (CUR). The cell of the last node comes first. */
static int walk(Low *l, Buf *b, Operand x, const uint32_t *rec, uint32_t n, Walk *w) {
  IrBlock *arms = arena_alloc(l->m->arena, ((size_t)n + 1u) * sizeof *arms);
  Buf body = buf_under(b);
  Buf arm;
  uint32_t i;
  *w = walk_new(l);
  if (arms == NULL)
    return oom(l);
  for (i = 0; i < n; i++) {
    arm = buf_under(&body);
    if (!(rec[i] == NO_REC ? set(l, &arm, w->cont, ex_const(l, 0)) : walk_step(l, &arm, w, rec[i])))
      return 0;
    arms[i] = block_of(&arm);
  }
  return set(l, b, w->rev, ex_const(l, 0)) && set(l, b, w->count, ex_const(l, 0)) && set(l, b, w->cur, x.w) &&
         set(l, b, w->cont, ex_const(l, 1)) && st_switch(l, &body, ex_load(l, ex_local(l, w->cur), 0), arms, n) &&
         st_while(l, b, ex_cells(l), w->cont, &body);
}

/* The start of a pass over the chain of W: NODE := word 1 of the cell. */
static int chain_node(Low *l, Buf *body, const Walk *w, const IrExpr **node) {
  uint32_t t = local_new(l);
  *node = ex_local(l, t);
  return set(l, body, t, ex_load(l, ex_local(l, w->rev), 1));
}

/* The start of a pass over a chain of list nodes: H := the head. */
static int chain_head(Low *l, Buf *body, const Walk *w, Operand *h) {
  const IrExpr *node;
  return chain_node(l, body, w, &node) && field_at(l, body, node, 0, h);
}

/* The end of a pass: REV := the next cell, and REPEAT COUNT {BODY}. */
static int chain_end(Low *l, Buf *b, const Walk *w, Buf *body) {
  return set(l, body, w->rev, ex_load(l, ex_local(l, w->rev), 2)) && st_repeat(l, b, ex_local(l, w->count), body);
}

/* OUT := nil. */
static int tail_init(Low *l, Buf *b, Slot out) {
  Operand nil;
  return block_ops(l, b, 0, NULL, 0, &nil) && store(l, b, out, nil);
}

/* OUT := a new cons cell [1, H, OUT]. */
static int prepend(Low *l, Buf *b, Operand h, Slot out) {
  Operand ops[2];
  Operand c;
  ops[0] = h;
  ops[1] = slot_get(l, out);
  return block_ops(l, b, 1, ops, 2u, &c) && store(l, b, out, c);
}

/* A right fold over a list. F takes the head, then the acc. */
static int fold_list(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand args[2];
  Walk w;
  Slot acc = slot_new(l);
  Buf in = buf_under(b);
  Buf body = buf_under(b);
  *out = slot_get(l, acc);
  args[1] = slot_get(l, acc);
  return lower(l, b, v->args[2], &x) && walk(l, b, x, LIST_REC, 2u, &w) && lower_into(l, &in, v->args[1], acc) &&
         splice(l, b, &in) && chain_head(l, &body, &w, &args[0]) &&
         apply_into(l, &body, v->args[0], args, 2u, acc) && chain_end(l, b, &w, &body);
}

/* MAP on a list. */
static int list_map(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand h;
  Walk w;
  Slot res = slot_new(l);
  Slot ys = slot_new(l);
  Buf body = buf_under(b);
  *out = slot_get(l, res);
  return lower(l, b, v->args[1], &x) && walk(l, b, x, LIST_REC, 2u, &w) && tail_init(l, b, res) &&
         chain_head(l, &body, &w, &h) && apply_into(l, &body, v->args[0], &h, 1u, ys) &&
         prepend(l, &body, slot_get(l, ys), res) && chain_end(l, b, &w, &body);
}

/* BIND on a list. The pass starts at the last node. */
static int list_bind(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand h;
  Operand y;
  Walk w;
  Walk u;
  Slot res = slot_new(l);
  Slot rs = slot_new(l);
  Buf body = buf_under(b);
  Buf inner = buf_under(&body);
  *out = slot_get(l, res);
  return lower(l, b, v->args[0], &x) && walk(l, b, x, LIST_REC, 2u, &w) && tail_init(l, b, res) &&
         chain_head(l, &body, &w, &h) && apply_into(l, &body, v->args[1], &h, 1u, rs) &&
         walk(l, &body, slot_get(l, rs), LIST_REC, 2u, &u) &&
         chain_head(l, &inner, &u, &y) && prepend(l, &inner, y, res) && chain_end(l, &body, &u, &inner) &&
         chain_end(l, b, &w, &body);
}

/* FILTER on a list. The pass starts at the last node. */
static int list_filter(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand h;
  Walk w;
  Slot res = slot_new(l);
  Slot ts = slot_new(l);
  Buf body = buf_under(b);
  Buf keep = buf_under(&body);
  Buf drop = buf_under(&body);
  Buf test = buf_under(&body);
  *out = slot_get(l, res);
  return lower(l, b, v->args[1], &x) && walk(l, b, x, LIST_REC, 2u, &w) && tail_init(l, b, res) &&
         chain_head(l, &body, &w, &h) && apply_into(l, &body, v->args[0], &h, 1u, ts) && prepend(l, &keep, h, res) &&
         if_flag(l, &test, ex_local(l, ts.w), &keep, &drop) && splice(l, &body, &test) &&
         chain_end(l, b, &w, &body);
}

/* Push the item of the pair at P, then SEED := the next seed. */
static int unfold_push(Low *l, Buf *b, const Walk *w, const IrExpr *p, Slot seed) {
  Operand a;
  Operand s;
  return field_at(l, b, p, 0, &a) && field_at(l, b, p, 1, &s) && chain_push(l, b, w, a) && store(l, b, seed, s);
}

/* The WHILE body of an unfold: R := G SEED. None stops; some(pair) pushes
   the item. */
static int unfold_step(Low *l, Buf *b, const Walk *w, const Value *g, Slot seed) {
  Operand s = slot_get(l, seed);
  Operand p;
  Slot rs = slot_new(l);
  Operand r = slot_get(l, rs);
  Buf some = buf_under(b);
  Buf none = buf_under(b);
  return apply_into(l, b, g, &s, 1u, rs) && field_at(l, &some, r.w, 0, &p) && unfold_push(l, &some, w, p.w, seed) &&
         set(l, &none, w->cont, ex_const(l, 0)) && if_flag(l, b, ex_load(l, r.w, 0), &some, &none);
}

/* UNFOLD G LIMIT SEED. The WHILE pushes the items on a chain, then a pass
   from the last item builds the list. */
static int unfold(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand lim;
  Operand h;
  Walk w = walk_new(l);
  Slot res = slot_new(l);
  Slot seed = slot_new(l);
  Buf in = buf_under(b);
  Buf step = buf_under(&in);
  Buf body = buf_under(&in);
  *out = slot_get(l, res);
  return lower(l, b, v->args[1], &lim) && set(l, &in, w.rev, ex_const(l, 0)) && set(l, &in, w.count, ex_const(l, 0)) &&
         set(l, &in, w.cont, ex_const(l, 1)) && lower_into(l, &in, v->args[2], seed) &&
         unfold_step(l, &step, &w, v->args[0], seed) && st_while(l, &in, lim.w, w.cont, &step) && tail_init(l, &in, res) &&
         field_at(l, &body, ex_local(l, w.rev), 0, &h) && prepend(l, &body, h, res) && chain_end(l, &in, &w, &body) &&
         splice(l, b, &in);
}

/* A fold step at the node ADDR of the constructor C: ACC := FN applied to
   the fields, with ACC for the recursive field R. */
static int fam_case(Low *l, Buf *b, const IrExpr *addr, const Value *fn, const CtorInfo *c, uint32_t r, Slot acc) {
  Operand *args = arena_alloc(l->m->arena, ((size_t)c->field_count + 1u) * sizeof *args);
  uint32_t k;
  if (args == NULL)
    return oom(l);
  for (k = 0; k < c->field_count; k++)
    if (k != r && !field_at(l, b, addr, k, &args[k]))
      return 0;
  if (r < c->field_count)
    args[r] = slot_get(l, acc);
  return apply_into(l, b, fn, args, c->field_count, acc);
}

/* SWITCH on the tag of the node at ADDR into ACC. When REC_ARMS is 1, the
   arms of the constructors with a recursive field apply their case (else
   the arms of the ones without). The other arms are not reached: they are
   empty. */
static int fam_switch(Low *l, Buf *b, const IrExpr *addr, const Value *v, const uint32_t *rec, int rec_arms, Slot acc) {
  const FamilyInfo *fam = &l->m->families[v->inst];
  IrBlock *arms = arena_alloc(l->m->arena, ((size_t)fam->ctor_count + 1u) * sizeof *arms);
  Buf arm;
  uint32_t i;
  if (arms == NULL)
    return oom(l);
  for (i = 0; i < fam->ctor_count; i++) {
    arm = buf_under(b);
    if ((rec[i] != NO_REC) == rec_arms && !fam_case(l, &arm, addr, v->args[i], &l->m->ctors[fam->first_ctor + i], rec[i], acc))
      return 0;
    arms[i] = block_of(&arm);
  }
  return st_switch(l, b, ex_load(l, addr, 0), arms, fam->ctor_count);
}

/* A fold over a linear family: the walk, the base node into ACC, then a
   pass from the last recursive node with ACC for its recursive field. */
static int family_spine(Low *l, Buf *b, const Value *v, const uint32_t *rec, Operand *out) {
  const FamilyInfo *fam = &l->m->families[v->inst];
  const IrExpr *node;
  Operand x;
  Walk w;
  Slot acc = slot_new(l);
  Buf in = buf_under(b);
  Buf body = buf_under(b);
  *out = slot_get(l, acc);
  return lower(l, b, v->args[fam->ctor_count], &x) && walk(l, b, x, rec, fam->ctor_count, &w) &&
         fam_switch(l, &in, ex_local(l, w.cur), v, rec, 0, acc) && splice(l, b, &in) &&
         chain_node(l, &body, &w, &node) && fam_switch(l, &body, node, v, rec, 1, acc) && chain_end(l, b, &w, &body);
}

/* A fold over a family without a recursive field is a case split. With at
   most one recursive field in each constructor, it is a spine walk. */
static int family_fold(Low *l, Buf *b, const Value *v, Operand *out) {
  const FamilyInfo *fam = &l->m->families[v->inst];
  uint32_t *fields = arena_alloc(l->m->arena, ((size_t)fam->ctor_count + 1u) * sizeof *fields);
  uint32_t *recs = arena_alloc(l->m->arena, ((size_t)fam->ctor_count + 1u) * sizeof *recs);
  const CtorInfo *c;
  uint32_t rec = 0;
  uint32_t here;
  uint32_t i;
  uint32_t k;
  if (fields == NULL || recs == NULL)
    return oom(l);
  for (i = 0; i < fam->ctor_count; i++) {
    c = &l->m->ctors[fam->first_ctor + i];
    here = 0;
    recs[i] = NO_REC;
    for (k = 0; k < c->field_count; k++) {
      here += c->fields[k].recursive ? 1u : 0u;
      recs[i] = c->fields[k].recursive ? k : recs[i];
    }
    if (here > 1u)
      return diag_fail(l->m->diag, "REFUSE_RUNTIME_TREE", l->m->def, "a fold over a tree of %s must exist at run time (HOST-LIMIT)", fam->name);
    rec += here;
    fields[i] = c->field_count;
  }
  return rec != 0 ? family_spine(l, b, v, recs, out) : cases_of(l, b, v->args[fam->ctor_count], v->args, fields, fam->ctor_count, out);
}

/* The two arms of an option or a sum: a SWITCH on the tag of X. */
static int two_arms(Low *l, Buf *b, Operand x, const Buf *a0, const Buf *a1) {
  IrBlock *arms = arena_alloc(l->m->arena, 2u * sizeof *arms);
  Buf in = buf_under(b);
  if (arms == NULL)
    return oom(l);
  arms[0] = block_of(a0);
  arms[1] = block_of(a1);
  return st_switch(l, &in, ex_load(l, x.w, 0), arms, 2u) && splice(l, b, &in);
}

/* Lowers the option or sum XV into X. Arm 0 gets RES := X; arm 1 gets P :=
   the payload. */
static int carrier_begin(Low *l, Buf *b, const Value *xv, Slot res, Operand *x, Buf *a0, Buf *a1, Operand *p) {
  return lower(l, b, xv, x) && store(l, a0, res, *x) && field_at(l, a1, x->w, 0, p);
}

static int carrier_map(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand p;
  Operand y;
  Operand t;
  Slot res = slot_new(l);
  Slot ts = slot_new(l);
  Buf a0 = buf_under(b);
  Buf a1 = buf_under(b);
  *out = slot_get(l, res);
  t = slot_get(l, ts);
  return carrier_begin(l, b, v->args[1], res, &x, &a0, &a1, &p) && apply_into(l, &a1, v->args[0], &p, 1, ts) &&
         block_ops(l, &a1, 1, &t, 1, &y) && store(l, &a1, res, y) && two_arms(l, b, x, &a0, &a1);
}

static int carrier_bind(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand p;
  Slot res = slot_new(l);
  Buf a0 = buf_under(b);
  Buf a1 = buf_under(b);
  *out = slot_get(l, res);
  return carrier_begin(l, b, v->args[0], res, &x, &a0, &a1, &p) && apply_into(l, &a1, v->args[1], &p, 1, res) &&
         two_arms(l, b, x, &a0, &a1);
}

static int carrier_filter(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand x;
  Operand p;
  Operand y;
  Slot res = slot_new(l);
  Slot ts = slot_new(l);
  Buf a0 = buf_under(b);
  Buf a1 = buf_under(b);
  Buf keep = buf_under(&a1);
  Buf drop = buf_under(&a1);
  Buf test = buf_under(&a1);
  *out = slot_get(l, res);
  return carrier_begin(l, b, v->args[1], res, &x, &a0, &a1, &p) && apply_into(l, &a1, v->args[0], &p, 1, ts) &&
         store(l, &keep, res, x) && block_ops(l, &drop, 0, NULL, 0, &y) && store(l, &drop, res, y) &&
         if_flag(l, &test, ex_local(l, ts.w), &keep, &drop) && splice(l, &a1, &test) &&
         two_arms(l, b, x, &a0, &a1);
}

/* FILTER on a list, or on a sum. */
static int not_option(Low *l, Buf *b, const Value *v, Operand *out) {
  return v->inst == CARRIER_LIST ? list_filter(l, b, v, out) : internal(l, "a filter over a sum");
}

/* ACC := Z, then ACC := STEP ACC, N times. */
static int fold_nat(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand n;
  Operand a;
  Slot acc = slot_new(l);
  Buf in = buf_under(b);
  Buf body = buf_under(&in);
  *out = slot_get(l, acc);
  a = slot_get(l, acc);
  return lower(l, b, v->args[2], &n) && lower_into(l, &in, v->args[1], acc) && apply_into(l, &body, v->args[0], &a, 1, acc) &&
         st_repeat(l, &in, n.w, &body) && splice(l, b, &in);
}

/* A proof erases to 0. Its arguments are still lowered, so each refusal
   stays the same. */
static int proof_op(Low *l, Buf *b, const Value *v, uint32_t first, uint32_t count, Operand *out) {
  Operand p;
  uint32_t i;
  for (i = first; i < first + count; i++)
    if (!lower(l, b, v->args[i], &p))
      return 0;
  return give(l, out, 0);
}

static int transport(Low *l, Buf *b, const Value *v, Operand *out) {
  Operand proof;
  Slot res = slot_new(l);
  Buf in = buf_under(b);
  *out = slot_get(l, res);
  return lower(l, b, v->args[1], &proof) && lower_into(l, &in, v->args[2], res) && splice(l, b, &in);
}

/* An eliminator on a variable. */
static int lower_stuck(Low *l, Buf *b, const Value *v, Operand *out) {
  switch (v->op) {
  case OP_NAT:
  case OP_FLAG:
  case OP_UNIT:
  case OP_PROD:
  case OP_SUM:
  case OP_OPTION:
  case OP_LIST:
  case OP_EQ:
  case OP_FAMILY:
  case OP_UNIT_VAL:
  case OP_FLAG_YES:
  case OP_FLAG_NO:
  case OP_U256:
  case OP_G1:
  case OP_ADDR:
  case OP_KMAP:
  case OP_PAIR:
  case OP_INL:
  case OP_INR:
  case OP_NONE:
  case OP_SOME:
  case OP_NIL:
  case OP_CONS:
  case OP_PACK:
  case OP_REFL:
  case OP_CTOR:
  case OP_PURE:
  case OP_ENTRY:
  case OP_OK:
  case OP_REFUSED:
  case OP_UNDERFUNDED:
    return internal(l, "a stuck canonical value");
  case OP_FIRST:
  case OP_WITNESS:
    return field_of(l, b, v->args[0], 0, out);
  case OP_SECOND:
  case OP_PAYLOAD:
    return field_of(l, b, v->args[0], 1, out);
  case OP_PROJ:
    return field_of(l, b, v->args[0], v->field, out);
  case OP_EITHER:
    return two_cases(l, b, v, 1, out);
  case OP_OPTION_ELIM:
    return two_cases(l, b, v, 0, out);
  case OP_ELIM:
    return elim_refused(l);
  case OP_ENTRY_ELIM:
    return three_cases(l, b, v, out);
  case OP_MAP:
    return v->inst == CARRIER_LIST ? list_map(l, b, v, out) : carrier_map(l, b, v, out);
  case OP_BIND:
    return v->inst == CARRIER_LIST ? list_bind(l, b, v, out) : carrier_bind(l, b, v, out);
  case OP_FILTER:
    return v->inst == CARRIER_OPTION ? carrier_filter(l, b, v, out) : not_option(l, b, v, out);
  case OP_FOLD_NAT:
    return fold_nat(l, b, v, out);
  case OP_FOLD_LIST:
    return fold_list(l, b, v, out);
  case OP_UNFOLD:
    return unfold(l, b, v, out);
  case OP_FOLD_FAMILY:
    return family_fold(l, b, v, out);
  case OP_SYMM:
    return proof_op(l, b, v, 0, 1, out);
  case OP_TRANS:
    return proof_op(l, b, v, 0, 2, out);
  case OP_CONG:
    return proof_op(l, b, v, 1, 1, out);
  case OP_TRANSPORT:
    return transport(l, b, v, out);
  case OP_NAT_ADD:
    return nat_bin(l, b, v, IR_OP_ADD, out);
  case OP_NAT_SUB:
    return nat_bin(l, b, v, IR_OP_SUB, out);
  case OP_NAT_MUL:
    return nat_bin(l, b, v, IR_OP_MUL, out);
  case OP_NAT_EQ:
    return nat_bin(l, b, v, IR_OP_EQ, out);
  case OP_NAT_LE:
    return nat_bin(l, b, v, IR_OP_LE, out);
  case OP_NAT_ADD_OK:
    return nat_fit(l, b, v, IR_OP_ADD_CARRY, out);
  case OP_NAT_MUL_OK:
    return nat_fit(l, b, v, IR_OP_MUL_CARRY, out);
  case OP_FLAG_IF:
    return flag_if(l, b, v, out);
  case OP_U256_ADD:
    return word_op(l, b, v, WORD_ADD, out);
  case OP_U256_SUB:
    return word_op(l, b, v, WORD_SUB, out);
  case OP_U256_LE:
    return word_op(l, b, v, WORD_LE, out);
  case OP_U256_EQ:
  case OP_ADDR_EQ:
    return word_op(l, b, v, WORD_EQ, out);
  case OP_TO_U256:
    return word_op(l, b, v, WORD_OF_NAT, out);
  case OP_TO_NAT:
    return word_op(l, b, v, WORD_TO_NAT, out);
  case OP_ADDR_TO_U256:
    return word_op(l, b, v, WORD_ADDR_TO_U256, out);
  case OP_U256_ADD_OK:
    return word_op(l, b, v, WORD_ADD_OK, out);
  case OP_U256_MUL:
    return word_op(l, b, v, WORD_MUL, out);
  case OP_U256_MUL_OK:
    return word_op(l, b, v, WORD_MUL_OK, out);
  case OP_G1_GEN:
    return g1_gen_op(l, b, out);
  case OP_G1_X:
    return field_of(l, b, v->args[0], 0, out);
  case OP_G1_Y:
    return field_of(l, b, v->args[0], 1, out);
  case OP_G1_OF:
    return crypto_op(l, b, v, IR_CRYPTO_G1_OF, 2u, 0u, out);
  case OP_HASH:
    return crypto_op(l, b, v, IR_CRYPTO_HASH, 2u, 0u, out);
  case OP_EC_ADD:
    return crypto_op(l, b, v, IR_CRYPTO_EC_ADD, 2u, 0u, out);
  case OP_EC_MUL:
    return crypto_op(l, b, v, IR_CRYPTO_EC_MUL, 2u, 0u, out);
  case OP_ZK_KEY:
    return crypto_op(l, b, v, IR_CRYPTO_ZK_KEY, 1u, 0u, out);
  case OP_ZK_HP_AT:
    return crypto_op(l, b, v, IR_CRYPTO_ZK_HP_AT, 2u, 0u, out);
  case OP_ZK_SIGN_AT:
    return crypto_op(l, b, v, IR_CRYPTO_ZK_SIGN_AT, 4u, static_ring_len(v->args[0]), out);
  case OP_ZK_VERIFY_AT:
    return crypto_op(l, b, v, IR_CRYPTO_ZK_VERIFY_AT, 4u, static_ring_len(v->args[0]), out);
  case OP_KMAP_OF:
    return internal(l, "a stuck map literal");
  case OP_KMAP_GET:
    return kmap_get(l, b, v, out);
  case OP_KMAP_SET:
    return kmap_set(l, b, v, out);
  case OP_GOV_EPOCH:
    return gov_word(l, GOV_W_EPOCH, out);
  case OP_GOV_RULESET:
    return gov_word(l, GOV_W_RULESET, out);
  case OP_GOV_PARAM:
    return gov_param(l, b, v, out);
  }
  return internal(l, "an unknown operation");
}

static int lower_value(Low *l, Buf *b, const Value *v, Operand *out) {
  switch (v->kind) {
  case VAL_NAT:
    return give(l, out, v->nat);
  case VAL_WORD:
    return word_lit(l, b, v, out);
  case VAL_UNIV:
  case VAL_PI:
  case VAL_SIGMA:
    return give(l, out, 0);
  case VAL_LAM:
  case VAL_APP:
    return closure(l);
  case VAL_VAR:
    if (v->nat >= l->level_count)
      return internal(l, "a variable without an operand");
    *out = l->levels[v->nat];
    return 1;
  case VAL_OP:
    return lower_canon(l, b, v, out);
  case VAL_STUCK:
    return lower_stuck(l, b, v, out);
  }
  return internal(l, "an unknown value");
}

static int lower(Low *l, Buf *b, const Value *v, Operand *out) {
  int ok;
  if (v == NULL)
    return got(l, v);
  if (memo_kind(v) && memo_find(b, v, out))
    return 1;
  if (l->m->depth >= EVAL_DEPTH_LIMIT)
    return diag_fail(l->m->diag, "EVAL_DEPTH", l->m->def, "the lowering nests deeper than %u levels", EVAL_DEPTH_LIMIT);
  l->m->depth++;
  ok = lower_value(l, b, v, out);
  l->m->depth--;
  return ok && (!memo_kind(v) || memo_put(l, b, v, *out));
}

/* The entry INDEX, applied to a variable for each parameter. The body ends
   in RETURN of the result word. */
/* The allocation bound pass (PLAN T-4, src/bound.c). An entry refuses when
   the heap of one call has no constant bound. */
static int heap_bound(Low *l, IrFunc *fn) {
  const char *why = NULL;
  switch (ir_heap_bound(fn, IR_HEAP_LIMIT, &fn->heap_bytes, &why)) {
  case IR_HEAP_BOUND_OK:
    return 1;
  case IR_HEAP_BOUND_NONE:
    return diag_fail(l->m->diag, "REFUSE_LOWER", l->m->def, "the heap of a call has no constant bound: %s", why);
  case IR_HEAP_BOUND_OOM:
    return oom(l);
  }
  return 0;
}

static int cost_bound(Low *l, IrFunc *fn) {
  const char *why = NULL;
  switch (ir_cost_bound(fn, IR_COST_LIMIT, &fn->steps, &why)) {
  case IR_HEAP_BOUND_OK:
    return 1;
  case IR_HEAP_BOUND_NONE:
    return diag_fail(l->m->diag, "REFUSE_LOWER", l->m->def, "the steps of a call have no constant bound: %s", why);
  case IR_HEAP_BOUND_OOM:
    return oom(l);
  }
  return 0;
}

/* S4 U3b: the RETURN of an entry. An Entry result is a block of the status
   (word 0) and the value (word 1): RETURN takes the value as expr and the
   status as fields[0]. */
static IrStmt *status_return(Low *l, const IrExpr *status_e, const IrExpr *val_e) {
  const IrExpr **status = arena_alloc(l->m->arena, sizeof *status);
  IrStmt *s;
  if (status == NULL) {
    (void)oom(l);
    return NULL;
  }
  status[0] = status_e;
  s = status_e == NULL ? NULL : stmt_expr(l, IR_STMT_RETURN, val_e);
  if (s != NULL) {
    s->fields = status;
    s->field_count = 1u;
  }
  return s;
}

static IrStmt *entry_return(Low *l, ResultForm form, const IrExpr *w) {
  switch (form) {
  case RESULT_VALUE:
    return stmt_expr(l, IR_STMT_RETURN, w);
  case RESULT_ENTRY:
  case RESULT_HOOK:
    return status_return(l, ex_load(l, w, 0), ex_load(l, w, 1));
  }
  return NULL;
}

/* S6 U5 (D8, DV5): emit duplicate check from HEAD down to CUR against K[0..3].
   Sets DUP to 1 if a newer node in the chain already wrote K, else 0. */
static int hook_dup_check(Low *l, Buf *b, uint32_t head, uint32_t cur,
                          uint32_t fuel_loc, const IrExpr *const *k, uint32_t dup) {
  uint32_t scan = local_new(l);
  uint32_t scont = local_new(l);
  uint32_t sptr = local_new(l);
  Buf loop_b = buf_under(b);
  Buf yes_b = buf_under(&loop_b);
  Buf no_b = buf_under(&loop_b);
  if (!set(l, b, scan, ex_local(l, head)) ||
      !set(l, b, dup, ex_const(l, 0)) ||
      !set(l, b, scont, ex_bin(l, IR_OP_SUB, ex_const(l, 1), ex_bin(l, IR_OP_EQ, ex_local(l, scan), ex_local(l, cur)))) ||
      !set(l, &loop_b, sptr, ex_bin(l, IR_OP_SUB, ex_local(l, scan), ex_const(l, 1))) ||
      !set(l, &yes_b, dup, ex_const(l, 1)) ||
      !set(l, &yes_b, scont, ex_const(l, 0)) ||
      !set(l, &no_b, scan, ex_load(l, ex_local(l, sptr), 0u)) ||
      !set(l, &no_b, scont, ex_bin(l, IR_OP_SUB, ex_const(l, 1), ex_bin(l, IR_OP_EQ, ex_local(l, scan), ex_local(l, cur)))) ||
      !st_if(l, &loop_b, kmap_key_eq(l, ex_local(l, sptr), k), &yes_b, &no_b))
    return 0;
  return st_while(l, b, ex_local(l, fuel_loc), scont, &loop_b);
}

/* S6 U5 (D8): find tail handle of scratch chain starting at HEAD, writing TAIL. */
static int hook_chain_tail(Low *l, Buf *b, uint32_t head, uint32_t fuel_loc, uint32_t tail) {
  uint32_t cont = local_new(l);
  Buf loop_b = buf_under(b);
  if (!set(l, b, tail, ex_local(l, head)) ||
      !set(l, b, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, tail), ex_const(l, 7)), ex_const(l, 1))) ||
      !set(l, &loop_b, tail, ex_load(l, ex_bin(l, IR_OP_SUB, ex_local(l, tail), ex_const(l, 1)), 0u)) ||
      !set(l, &loop_b, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, tail), ex_const(l, 7)), ex_const(l, 1))))
    return 0;
  return st_while(l, b, ex_local(l, fuel_loc), cont, &loop_b);
}

/* Append a copy of a map node to a private overlay, preserving lookup order. */
static int hook_append_map_node(Low *l, Buf *b, uint32_t src, uint32_t head, uint32_t link) {
  const IrExpr *keys[4];
  const IrExpr *values[4];
  Operand node;
  Buf first = buf_under(b);
  Buf next = buf_under(b);
  uint32_t i;
  for (i = 0; i < 4u; i++) {
    keys[i] = ex_load(l, ex_local(l, src), 1u + i);
    values[i] = ex_load(l, ex_local(l, src), 5u + i);
  }
  return kmap_alloc_node(l, b, ex_const(l, 0), keys, values, &node) &&
         set(l, &first, head, node.w) &&
         st_store(l, &next, ex_bin(l, IR_OP_SUB, ex_local(l, link), ex_const(l, 1)), 0u, node.w) &&
         st_if(l, b, ex_local(l, link), &next, &first) &&
         set(l, b, link, node.w);
}

/* Snapshot a foreign base table before any persistent table is written. */
static int hook_snapshot_map(Low *l, Buf *b, uint32_t new_state, uint32_t fidx,
                             uint64_t tbase, uint32_t fuel) {
  uint32_t original = local_new(l);
  uint32_t tail = local_new(l);
  uint32_t head = local_new(l);
  uint32_t link = local_new(l);
  uint32_t cur = local_new(l);
  uint32_t cont = local_new(l);
  uint32_t src = local_new(l);
  uint32_t idx = local_new(l);
  Buf copy = buf_under(b);
  Buf keep = buf_under(b);
  Buf overlay = buf_under(&copy);
  Buf table = buf_under(&copy);
  Buf live = buf_under(&table);
  Buf dead = buf_under(&table);
  const IrExpr *foreign = ex_bin(l, IR_OP_AND,
      ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, tail), ex_const(l, 7)), ex_const(l, 2)),
      ex_bin(l, IR_OP_SUB, ex_const(l, 1),
             ex_bin(l, IR_OP_EQ, ex_local(l, tail), ex_const(l, tbase + 2u))));
  const IrExpr *entry = ex_bin(l, IR_OP_ADD,
      ex_bin(l, IR_OP_ADD, ex_local(l, tail), ex_const(l, 6u)),
      ex_bin(l, IR_OP_MUL, ex_local(l, idx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES)));
  const IrExpr *is_overlay = ex_bin(l, IR_OP_EQ,
      ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1));
  return set(l, b, original, ex_load(l, ex_local(l, new_state), 1u + fidx)) &&
         hook_chain_tail(l, b, original, fuel, tail) &&
         set(l, &copy, head, ex_const(l, 0)) &&
         set(l, &copy, link, ex_const(l, 0)) &&
         set(l, &copy, cur, ex_local(l, original)) &&
         set(l, &copy, cont, is_overlay) &&
         set(l, &overlay, src, ex_bin(l, IR_OP_SUB, ex_local(l, cur), ex_const(l, 1))) &&
         hook_append_map_node(l, &overlay, src, head, link) &&
         set(l, &overlay, cur, ex_load(l, ex_local(l, src), 0u)) &&
         set(l, &overlay, cont, is_overlay) &&
         st_while(l, &copy, ex_local(l, fuel), cont, &overlay) &&
         set(l, &copy, idx, ex_const(l, 0)) &&
         set(l, &table, src, entry) &&
         hook_append_map_node(l, &live, src, head, link) &&
         st_if(l, &table, ex_load(l, ex_local(l, src), 0u), &live, &dead) &&
         set(l, &table, idx, ex_bin(l, IR_OP_ADD, ex_local(l, idx), ex_const(l, 1))) &&
         st_repeat(l, &copy, ex_const(l, CONTRACT_MAP_CAP), &table) &&
         st_store(l, &copy, ex_local(l, new_state), 1u + fidx, ex_local(l, head)) &&
         st_if(l, b, foreign, &copy, &keep);
}

/* S6 U5 (D8, DV5): precheck map field FIDX (persistent table at TBASE).
   Refuses with (1, CONTRACT_REFUSE_MAP_FULL) without writing persistent memory. */
static int hook_precheck_map(Low *l, Buf *b, uint32_t new_state, uint32_t fidx,
                             uint64_t tbase_val, uint32_t fuel_loc) {
  uint32_t head = local_new(l);
  uint32_t tail = local_new(l);
  Buf empty_b = buf_under(b);
  Buf work_b = buf_under(b);
  Buf delta_b = buf_under(&work_b);
  Buf other_b = buf_under(&work_b);
  Buf repl_b = buf_under(&other_b);
  Buf bad_b = buf_under(&other_b);
  /* Delta mode: chain ends at tbase + 2. */
  uint32_t cur = local_new(l);
  uint32_t cont = local_new(l);
  uint32_t ptr = local_new(l);
  uint32_t dup = local_new(l);
  uint32_t add_n = local_new(l);
  uint32_t del_n = local_new(l);
  uint32_t in_tbl = local_new(l);
  uint32_t idx = local_new(l);
  uint32_t pcont = local_new(l);
  uint32_t ent = local_new(l);
  uint32_t kloc[4];
  uint32_t vloc[4];
  const IrExpr *kexpr[4];
  const IrExpr *vexpr[4];
  uint32_t j;
  Buf dloop = buf_under(&delta_b);
  Buf duniq = buf_under(&dloop);
  Buf dskip = buf_under(&dloop);
  Buf ploop = buf_under(&duniq);
  Buf plive = buf_under(&ploop);
  Buf pdead = buf_under(&ploop);
  Buf phit = buf_under(&plive);
  Buf pmiss = buf_under(&plive);
  Buf dz_yes = buf_under(&duniq);
  Buf dz_no = buf_under(&duniq);
  Buf dz_del = buf_under(&dz_yes);
  Buf dz_del_no = buf_under(&dz_yes);
  Buf dz_add = buf_under(&dz_no);
  Buf dz_add_no = buf_under(&dz_no);
  Buf over_yes = buf_under(&delta_b);
  Buf over_no = buf_under(&delta_b);
  /* Replace-from-empty mode: chain ends at 0. */
  uint32_t rcur = local_new(l);
  uint32_t rcont = local_new(l);
  uint32_t rptr = local_new(l);
  uint32_t rdup = local_new(l);
  uint32_t radd = local_new(l);
  uint32_t rkloc[4];
  uint32_t rvloc[4];
  const IrExpr *rkexpr[4];
  const IrExpr *rvexpr[4];
  Buf rloop = buf_under(&repl_b);
  Buf runiq = buf_under(&rloop);
  Buf rskip = buf_under(&rloop);
  Buf rz_yes = buf_under(&runiq);
  Buf rz_no = buf_under(&runiq);
  Buf rover_yes = buf_under(&repl_b);
  Buf rover_no = buf_under(&repl_b);

  if (!set(l, b, head, ex_load(l, ex_local(l, new_state), 1u + fidx)))
    return 0;
  if (!hook_chain_tail(l, &work_b, head, fuel_loc, tail))
    return 0;

  /* --- Delta mode --- */
  for (j = 0; j < 4u; j++) {
    kloc[j] = local_new(l);
    vloc[j] = local_new(l);
    kexpr[j] = ex_local(l, kloc[j]);
    vexpr[j] = ex_local(l, vloc[j]);
  }
  if (!set(l, &delta_b, add_n, ex_const(l, 0)) ||
      !set(l, &delta_b, del_n, ex_const(l, 0)) ||
      !set(l, &delta_b, cur, ex_local(l, head)) ||
      !set(l, &delta_b, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) ||
      !set(l, &dloop, ptr, ex_bin(l, IR_OP_SUB, ex_local(l, cur), ex_const(l, 1))))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!set(l, &dloop, kloc[j], ex_load(l, ex_local(l, ptr), 1u + j)) ||
        !set(l, &dloop, vloc[j], ex_load(l, ex_local(l, ptr), 5u + j)))
      return 0;
  }
  if (!hook_dup_check(l, &dloop, head, cur, fuel_loc, kexpr, dup))
    return 0;
  if (!set(l, &duniq, in_tbl, ex_const(l, 0)) ||
      !set(l, &duniq, idx, ex_const(l, 0)) ||
      !set(l, &duniq, pcont, ex_const(l, 1)) ||
      !set(l, &ploop, ent,
           ex_bin(l, IR_OP_ADD, ex_const(l, tbase_val + 8u),
                  ex_bin(l, IR_OP_MUL, ex_local(l, idx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES)))) ||
      !set(l, &phit, in_tbl, ex_const(l, 1)) ||
      !set(l, &phit, pcont, ex_const(l, 0)) ||
      !st_if(l, &plive, kmap_key_eq(l, ex_local(l, ent), kexpr), &phit, &pmiss) ||
      !st_if(l, &ploop, ex_load(l, ex_local(l, ent), 0u), &plive, &pdead) ||
      !set(l, &ploop, idx, ex_bin(l, IR_OP_ADD, ex_local(l, idx), ex_const(l, 1))) ||
      !st_while(l, &duniq, ex_const(l, CONTRACT_MAP_CAP), pcont, &ploop) ||
      !set(l, &dz_del, del_n, ex_bin(l, IR_OP_ADD, ex_local(l, del_n), ex_const(l, 1))) ||
      !st_if(l, &dz_yes, ex_local(l, in_tbl), &dz_del, &dz_del_no) ||
      !set(l, &dz_add, add_n, ex_bin(l, IR_OP_ADD, ex_local(l, add_n), ex_const(l, 1))) ||
      !st_if(l, &dz_no, ex_bin(l, IR_OP_EQ, ex_local(l, in_tbl), ex_const(l, 0)), &dz_add, &dz_add_no) ||
      !st_if(l, &duniq, kmap_val_is_zero(l, vexpr), &dz_yes, &dz_no) ||
      !st_if(l, &dloop, ex_bin(l, IR_OP_EQ, ex_local(l, dup), ex_const(l, 0)), &duniq, &dskip) ||
      !set(l, &dloop, cur, ex_load(l, ex_local(l, ptr), 0u)) ||
      !set(l, &dloop, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) ||
      !st_while(l, &delta_b, ex_local(l, fuel_loc), cont, &dloop))
    return 0;
  if (!emit(l, &over_yes, status_return(l, ex_const(l, 1), ex_const(l, CONTRACT_REFUSE_MAP_FULL))) ||
      !st_if(l, &delta_b,
             ex_bin(l, IR_OP_LE, ex_const(l, CONTRACT_MAP_CAP + 1u),
                    ex_bin(l, IR_OP_ADD,
                           ex_bin(l, IR_OP_SUB, ex_load(l, ex_const(l, tbase_val), 0u), ex_local(l, del_n)),
                           ex_local(l, add_n))),
             &over_yes, &over_no))
    return 0;

  /* --- Replace-from-empty mode --- */
  for (j = 0; j < 4u; j++) {
    rkloc[j] = local_new(l);
    rvloc[j] = local_new(l);
    rkexpr[j] = ex_local(l, rkloc[j]);
    rvexpr[j] = ex_local(l, rvloc[j]);
  }
  if (!set(l, &repl_b, radd, ex_const(l, 0)) ||
      !set(l, &repl_b, rcur, ex_local(l, head)) ||
      !set(l, &repl_b, rcont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, rcur), ex_const(l, 7)), ex_const(l, 1))) ||
      !set(l, &rloop, rptr, ex_bin(l, IR_OP_SUB, ex_local(l, rcur), ex_const(l, 1))))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!set(l, &rloop, rkloc[j], ex_load(l, ex_local(l, rptr), 1u + j)) ||
        !set(l, &rloop, rvloc[j], ex_load(l, ex_local(l, rptr), 5u + j)))
      return 0;
  }
  if (!hook_dup_check(l, &rloop, head, rcur, fuel_loc, rkexpr, rdup) ||
      !set(l, &rz_no, radd, ex_bin(l, IR_OP_ADD, ex_local(l, radd), ex_const(l, 1))) ||
      !st_if(l, &runiq, kmap_val_is_zero(l, rvexpr), &rz_yes, &rz_no) ||
      !st_if(l, &rloop, ex_bin(l, IR_OP_EQ, ex_local(l, rdup), ex_const(l, 0)), &runiq, &rskip) ||
      !set(l, &rloop, rcur, ex_load(l, ex_local(l, rptr), 0u)) ||
      !set(l, &rloop, rcont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, rcur), ex_const(l, 7)), ex_const(l, 1))) ||
      !st_while(l, &repl_b, ex_local(l, fuel_loc), rcont, &rloop) ||
      !emit(l, &rover_yes, status_return(l, ex_const(l, 1), ex_const(l, CONTRACT_REFUSE_MAP_FULL))) ||
      !st_if(l, &repl_b, ex_bin(l, IR_OP_LE, ex_const(l, CONTRACT_MAP_CAP + 1u), ex_local(l, radd)),
             &rover_yes, &rover_no))
    return 0;

  if (!emit(l, &bad_b, status_return(l, ex_const(l, 1), ex_const(l, CONTRACT_REFUSE_MAP_FULL))) ||
      !st_if(l, &other_b, ex_bin(l, IR_OP_EQ, ex_local(l, tail), ex_const(l, 0)), &repl_b, &bad_b) ||
      !st_if(l, &work_b, ex_bin(l, IR_OP_EQ, ex_local(l, tail), ex_const(l, tbase_val + 2u)), &delta_b, &other_b))
    return 0;

  return st_if(l, b, ex_bin(l, IR_OP_EQ, ex_local(l, head), ex_const(l, tbase_val + 2u)),
               &empty_b, &work_b);
}

/* S6 U5 (D8, DV5): write pass for map field FIDX (persistent table at TBASE).
   Runs deletions (is_zero == 1) BEFORE upserts (is_zero == 0) so a 64/64 full
   table that empties one key and inserts another in one hook always finds a
   free slot. */
static int hook_write_map(Low *l, Buf *b, uint32_t new_state, uint32_t fidx,
                          uint64_t tbase_val, uint32_t fuel_loc) {
  uint32_t head = local_new(l);
  uint32_t tail = local_new(l);
  Buf empty_b = buf_under(b);
  Buf work_b = buf_under(b);
  Buf clr_yes = buf_under(&work_b);
  Buf clr_no = buf_under(&work_b);
  Buf clr_loop = buf_under(&clr_yes);
  uint32_t cidx = local_new(l);
  /* Pass 1: deletions (is_zero == 1). */
  uint32_t cur = local_new(l);
  uint32_t cont = local_new(l);
  uint32_t ptr = local_new(l);
  uint32_t dup = local_new(l);
  uint32_t idx = local_new(l);
  uint32_t pcont = local_new(l);
  uint32_t ent = local_new(l);
  uint32_t kloc[4];
  uint32_t vloc[4];
  const IrExpr *kexpr[4];
  const IrExpr *vexpr[4];
  uint32_t j;
  Buf dloop = buf_under(&work_b);
  Buf duniq = buf_under(&dloop);
  Buf dskip = buf_under(&dloop);
  Buf dz_yes = buf_under(&duniq);
  Buf dz_no = buf_under(&duniq);
  Buf ploop = buf_under(&dz_yes);
  Buf plive = buf_under(&ploop);
  Buf pdead = buf_under(&ploop);
  Buf phit = buf_under(&plive);
  Buf pmiss = buf_under(&plive);
  /* Pass 2: upserts (is_zero == 0). */
  uint32_t ucur = local_new(l);
  uint32_t ucont = local_new(l);
  uint32_t uptr = local_new(l);
  uint32_t udup = local_new(l);
  uint32_t uidx = local_new(l);
  uint32_t uent = local_new(l);
  uint32_t found_ent = local_new(l);
  uint32_t free_ent = local_new(l);
  uint32_t ukloc[4];
  uint32_t uvloc[4];
  const IrExpr *ukexpr[4];
  const IrExpr *uvexpr[4];
  Buf uloop = buf_under(&work_b);
  Buf uuniq = buf_under(&uloop);
  Buf uskip = buf_under(&uloop);
  Buf uz_yes = buf_under(&uuniq);
  Buf uz_no = buf_under(&uuniq);
  Buf sloop = buf_under(&uz_no);
  Buf slive = buf_under(&sloop);
  Buf sdead = buf_under(&sloop);
  Buf smatch = buf_under(&slive);
  Buf smiss = buf_under(&slive);
  Buf sfree_set = buf_under(&sdead);
  Buf sfree_no = buf_under(&sdead);
  Buf upd_yes = buf_under(&uz_no);
  Buf upd_no = buf_under(&uz_no);
  Buf ins_yes = buf_under(&upd_no);
  Buf ins_no = buf_under(&upd_no);

  if (!set(l, b, head, ex_load(l, ex_local(l, new_state), 1u + fidx)))
    return 0;
  if (!hook_chain_tail(l, &work_b, head, fuel_loc, tail))
    return 0;

  /* If tail == 0 (replace-from-empty), clear live_count and all 64 slots first. */
  if (!st_store(l, &clr_yes, ex_const(l, tbase_val), 0u, ex_const(l, 0)) ||
      !set(l, &clr_yes, cidx, ex_const(l, 0)) ||
      !st_store(l, &clr_loop,
                ex_bin(l, IR_OP_ADD, ex_const(l, tbase_val + 8u),
                       ex_bin(l, IR_OP_MUL, ex_local(l, cidx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES))),
                0u, ex_const(l, 0)) ||
      !set(l, &clr_loop, cidx, ex_bin(l, IR_OP_ADD, ex_local(l, cidx), ex_const(l, 1))) ||
      !st_repeat(l, &clr_yes, ex_const(l, CONTRACT_MAP_CAP), &clr_loop) ||
      !st_if(l, &work_b, ex_bin(l, IR_OP_EQ, ex_local(l, tail), ex_const(l, 0)), &clr_yes, &clr_no))
    return 0;

  /* Pass 1: deletions. */
  for (j = 0; j < 4u; j++) {
    kloc[j] = local_new(l);
    vloc[j] = local_new(l);
    kexpr[j] = ex_local(l, kloc[j]);
    vexpr[j] = ex_local(l, vloc[j]);
  }
  if (!set(l, &work_b, cur, ex_local(l, head)) ||
      !set(l, &work_b, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) ||
      !set(l, &dloop, ptr, ex_bin(l, IR_OP_SUB, ex_local(l, cur), ex_const(l, 1))))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!set(l, &dloop, kloc[j], ex_load(l, ex_local(l, ptr), 1u + j)) ||
        !set(l, &dloop, vloc[j], ex_load(l, ex_local(l, ptr), 5u + j)))
      return 0;
  }
  if (!hook_dup_check(l, &dloop, head, cur, fuel_loc, kexpr, dup) ||
      !set(l, &dz_yes, idx, ex_const(l, 0)) ||
      !set(l, &dz_yes, pcont, ex_const(l, 1)) ||
      !set(l, &ploop, ent,
           ex_bin(l, IR_OP_ADD, ex_const(l, tbase_val + 8u),
                  ex_bin(l, IR_OP_MUL, ex_local(l, idx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES)))) ||
      !st_store(l, &phit, ex_local(l, ent), 0u, ex_const(l, 0)) ||
      !st_store(l, &phit, ex_const(l, tbase_val), 0u,
                ex_bin(l, IR_OP_SUB, ex_load(l, ex_const(l, tbase_val), 0u), ex_const(l, 1))) ||
      !set(l, &phit, pcont, ex_const(l, 0)) ||
      !st_if(l, &plive, kmap_key_eq(l, ex_local(l, ent), kexpr), &phit, &pmiss) ||
      !st_if(l, &ploop, ex_load(l, ex_local(l, ent), 0u), &plive, &pdead) ||
      !set(l, &ploop, idx, ex_bin(l, IR_OP_ADD, ex_local(l, idx), ex_const(l, 1))) ||
      !st_while(l, &dz_yes, ex_const(l, CONTRACT_MAP_CAP), pcont, &ploop) ||
      !st_if(l, &duniq, kmap_val_is_zero(l, vexpr), &dz_yes, &dz_no) ||
      !st_if(l, &dloop, ex_bin(l, IR_OP_EQ, ex_local(l, dup), ex_const(l, 0)), &duniq, &dskip) ||
      !set(l, &dloop, cur, ex_load(l, ex_local(l, ptr), 0u)) ||
      !set(l, &dloop, cont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, cur), ex_const(l, 7)), ex_const(l, 1))) ||
      !st_while(l, &work_b, ex_local(l, fuel_loc), cont, &dloop))
    return 0;

  /* Pass 2: upserts. */
  for (j = 0; j < 4u; j++) {
    ukloc[j] = local_new(l);
    uvloc[j] = local_new(l);
    ukexpr[j] = ex_local(l, ukloc[j]);
    uvexpr[j] = ex_local(l, uvloc[j]);
  }
  if (!set(l, &work_b, ucur, ex_local(l, head)) ||
      !set(l, &work_b, ucont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, ucur), ex_const(l, 7)), ex_const(l, 1))) ||
      !set(l, &uloop, uptr, ex_bin(l, IR_OP_SUB, ex_local(l, ucur), ex_const(l, 1))))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!set(l, &uloop, ukloc[j], ex_load(l, ex_local(l, uptr), 1u + j)) ||
        !set(l, &uloop, uvloc[j], ex_load(l, ex_local(l, uptr), 5u + j)))
      return 0;
  }
  if (!hook_dup_check(l, &uloop, head, ucur, fuel_loc, ukexpr, udup) ||
      !set(l, &uz_no, found_ent, ex_const(l, 0)) ||
      !set(l, &uz_no, free_ent, ex_const(l, 0)) ||
      !set(l, &uz_no, uidx, ex_const(l, 0)) ||
      !set(l, &sloop, uent,
           ex_bin(l, IR_OP_ADD, ex_const(l, tbase_val + 8u),
                  ex_bin(l, IR_OP_MUL, ex_local(l, uidx), ex_const(l, CONTRACT_MAP_ENTRY_BYTES)))) ||
      !set(l, &smatch, found_ent, ex_local(l, uent)) ||
      !st_if(l, &slive, kmap_key_eq(l, ex_local(l, uent), ukexpr), &smatch, &smiss) ||
      !set(l, &sfree_set, free_ent, ex_local(l, uent)) ||
      !st_if(l, &sdead, ex_bin(l, IR_OP_EQ, ex_local(l, free_ent), ex_const(l, 0)), &sfree_set, &sfree_no) ||
      !st_if(l, &sloop, ex_load(l, ex_local(l, uent), 0u), &slive, &sdead) ||
      !set(l, &sloop, uidx, ex_bin(l, IR_OP_ADD, ex_local(l, uidx), ex_const(l, 1))) ||
      !st_repeat(l, &uz_no, ex_const(l, CONTRACT_MAP_CAP), &sloop))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!st_store(l, &upd_yes, ex_local(l, found_ent), 5u + j, uvexpr[j]))
      return 0;
  }
  if (!st_store(l, &ins_yes, ex_local(l, free_ent), 0u, ex_const(l, 1)))
    return 0;
  for (j = 0; j < 4u; j++) {
    if (!st_store(l, &ins_yes, ex_local(l, free_ent), 1u + j, ukexpr[j]) ||
        !st_store(l, &ins_yes, ex_local(l, free_ent), 5u + j, uvexpr[j]))
      return 0;
  }
  if (!st_store(l, &ins_yes, ex_const(l, tbase_val), 0u,
                ex_bin(l, IR_OP_ADD, ex_load(l, ex_const(l, tbase_val), 0u), ex_const(l, 1))) ||
      !st_if(l, &upd_no, ex_local(l, free_ent), &ins_yes, &ins_no) ||
      !st_if(l, &uz_no, ex_local(l, found_ent), &upd_yes, &upd_no) ||
      !st_if(l, &uuniq, kmap_val_is_zero(l, uvexpr), &uz_yes, &uz_no) ||
      !st_if(l, &uloop, ex_bin(l, IR_OP_EQ, ex_local(l, udup), ex_const(l, 0)), &uuniq, &uskip) ||
      !set(l, &uloop, ucur, ex_load(l, ex_local(l, uptr), 0u)) ||
      !set(l, &uloop, ucont, ex_bin(l, IR_OP_EQ, ex_bin(l, IR_OP_AND, ex_local(l, ucur), ex_const(l, 7)), ex_const(l, 1))) ||
      !st_while(l, &work_b, ex_local(l, fuel_loc), ucont, &uloop))
    return 0;

  return st_if(l, b, ex_bin(l, IR_OP_EQ, ex_local(l, head), ex_const(l, tbase_val + 2u)),
               &empty_b, &work_b);
}

/* S6 U5 (D8, V3, DV8): serialize one Out value EV into record DST in out_buf. */
static int hook_write_out_event(Low *l, Buf *b, uint32_t ev, uint32_t dst) {
  const StateLayout *st = l->state;
  const FamilyInfo *out_fam = &l->m->families[st->out_fam];
  uint32_t ccount = out_fam->ctor_count;
  IrBlock *arms = arena_alloc(l->m->arena, ((size_t)ccount + 1u) * sizeof *arms);
  uint32_t tag = local_new(l);
  uint32_t c;
  if (arms == NULL)
    return oom(l);
  if (!set(l, b, tag, ex_load(l, ex_local(l, ev), 0u)) ||
      !st_store(l, b, ex_local(l, dst), 0u, ex_local(l, tag)))
    return 0;
  for (c = 0; c < ccount; c++) {
    const CtorInfo *ci = &l->m->ctors[out_fam->first_ctor + c];
    Buf arm = buf_under(b);
    if (!ci->is_event && strcmp(ci->name, "emit") == 0 && ci->field_count == 2u) {
      uint32_t ef = local_new(l);
      uint32_t efc = local_new(l);
      uint32_t efi = local_new(l);
      uint32_t eword = local_new(l);
      uint32_t fdst = local_new(l);
      Buf eloop = buf_under(&arm);
      uint32_t k;
      if (!st_store(l, &arm, ex_local(l, dst), 2u, ex_load(l, ex_local(l, ev), 1u)) ||
          !st_store(l, &arm, ex_local(l, dst), 3u, ex_const(l, 0)) ||
          !st_store(l, &arm, ex_local(l, dst), 4u, ex_const(l, 0)) ||
          !st_store(l, &arm, ex_local(l, dst), 5u, ex_const(l, 0)) ||
          !set(l, &arm, ef, ex_load(l, ex_local(l, ev), 2u)) ||
          !set(l, &arm, efi, ex_const(l, 0)) ||
          !set(l, &arm, efc, ex_load(l, ex_local(l, ef), 0u)) ||
          !set(l, &eloop, eword, ex_load(l, ex_local(l, ef), 1u)) ||
          !set(l, &eloop, fdst,
               ex_bin(l, IR_OP_ADD, ex_local(l, dst),
                      ex_bin(l, IR_OP_ADD, ex_const(l, 48u),
                             ex_bin(l, IR_OP_MUL, ex_local(l, efi), ex_const(l, 32u)))))
          )
        return 0;
      for (k = 0; k < 4u; k++) {
        if (!st_store(l, &eloop, ex_local(l, fdst), k, ex_load(l, ex_local(l, eword), k)))
          return 0;
      }
      if (!set(l, &eloop, efi, ex_bin(l, IR_OP_ADD, ex_local(l, efi), ex_const(l, 1))) ||
          !set(l, &eloop, ef, ex_load(l, ex_local(l, ef), 2u)) ||
          !set(l, &eloop, efc, ex_load(l, ex_local(l, ef), 0u)) ||
          !st_while(l, &arm, ex_const(l, CONTRACT_OUT_MAX_FIELDS - 1u), efc, &eloop) ||
          !st_store(l, &arm, ex_local(l, dst), 1u, ex_bin(l, IR_OP_ADD, ex_const(l, 1), ex_local(l, efi))))
        return 0;
    } else {
      uint32_t f;
      if (!st_store(l, &arm, ex_local(l, dst), 1u, ex_const(l, ci->field_count)))
        return 0;
      for (f = 0; f < ci->field_count && f < CONTRACT_OUT_MAX_FIELDS; f++) {
        const Value *ft = eval_core(l->m, NULL, ci->fields[f].type);
        uint32_t wbase = 2u + 4u * f;
        if (!got(l, ft))
          return 0;
        if (val_is(ft, OP_NAT) || val_is(ft, OP_FLAG)) {
          if (!st_store(l, &arm, ex_local(l, dst), wbase, ex_load(l, ex_local(l, ev), 1u + f)) ||
              !st_store(l, &arm, ex_local(l, dst), wbase + 1u, ex_const(l, 0)) ||
              !st_store(l, &arm, ex_local(l, dst), wbase + 2u, ex_const(l, 0)) ||
              !st_store(l, &arm, ex_local(l, dst), wbase + 3u, ex_const(l, 0)))
            return 0;
        } else {
          uint32_t fp = local_new(l);
          uint32_t k;
          if (!set(l, &arm, fp, ex_load(l, ex_local(l, ev), 1u + f)))
            return 0;
          for (k = 0; k < 4u; k++) {
            if (!st_store(l, &arm, ex_local(l, dst), wbase + k, ex_load(l, ex_local(l, fp), k)))
              return 0;
          }
        }
      }
    }
    arms[c] = block_of(&arm);
  }
  return st_switch(l, b, ex_local(l, tag), arms, ccount);
}

/* S6 U5 (D8, V3..V5): atomic pre-checked commit + out_buf serialization for hooks.
   Always ends with a top-level IR_STMT_RETURN so Wasm validation stays polymorphic. */
static int hook_commit_return(Low *l, Buf *b, const IrExpr *entry_w) {
  const StateLayout *st = l->state;
  const IrExpr *ew = atom(l, b, entry_w);
  uint32_t tag = local_new(l);
  uint32_t pay = local_new(l);
  uint32_t fuel_loc = local_new(l);
  uint32_t new_state = local_new(l);
  uint32_t outs_head = local_new(l);
  uint32_t oc = local_new(l);
  uint32_t on = local_new(l);
  uint32_t ocont = local_new(l);
  uint32_t oidx = local_new(l);
  uint32_t ev = local_new(l);
  uint32_t dst = local_new(l);
  Buf non_ok = buf_under(b);
  Buf ok_cont = buf_under(b);
  Buf ocheck_loop = buf_under(b);
  Buf oover_yes = buf_under(b);
  Buf oover_no = buf_under(b);
  Buf owrite_loop = buf_under(b);
  uint32_t i;
  uint32_t k;

  if (ew == NULL ||
      !set(l, b, tag, ex_load(l, ew, 0u)) ||
      !set(l, b, pay, ex_load(l, ew, 1u)) ||
      !emit(l, &non_ok, status_return(l, ex_local(l, tag), ex_local(l, pay))) ||
      !st_if(l, b, ex_local(l, tag), &non_ok, &ok_cont))
    return 0;

  /* Hoist cells fuel once at loops == 0 (DV5). */
  if (!set(l, b, fuel_loc, ex_cells(l)) ||
      !set(l, b, new_state, ex_load(l, ex_local(l, pay), 1u)) ||
      !set(l, b, outs_head, ex_load(l, ex_local(l, pay), 2u)))
    return 0;

  /* Precheck A: List Out length <= CONTRACT_OUT_CAP (16), else (1, 65). */
  if (!set(l, b, oc, ex_local(l, outs_head)) ||
      !set(l, b, on, ex_const(l, 0)) ||
      !set(l, b, ocont, ex_load(l, ex_local(l, oc), 0u)) ||
      !set(l, &ocheck_loop, on, ex_bin(l, IR_OP_ADD, ex_local(l, on), ex_const(l, 1))) ||
      !set(l, &ocheck_loop, oc, ex_load(l, ex_local(l, oc), 2u)) ||
      !set(l, &ocheck_loop, ocont, ex_load(l, ex_local(l, oc), 0u)) ||
      !st_while(l, b, ex_const(l, CONTRACT_OUT_CAP + 1u), ocont, &ocheck_loop) ||
      !emit(l, &oover_yes, status_return(l, ex_const(l, 1), ex_const(l, CONTRACT_REFUSE_OUT_FULL))) ||
      !st_if(l, b, ex_bin(l, IR_OP_LE, ex_const(l, CONTRACT_OUT_CAP + 1u), ex_local(l, on)),
             &oover_yes, &oover_no))
    return 0;

  if (st->map_count > 1u) {
    for (i = 0; i < st->field_count; i++) {
      if (st->fields[i].kind == SFIELD_MAP &&
          !hook_snapshot_map(l, b, new_state, i, st->fields[i].addr, fuel_loc))
        return 0;
    }
    /* A normalized chain adds at most one table to its original overlay. */
    if (!set(l, b, fuel_loc, ex_bin(l, IR_OP_ADD, ex_local(l, fuel_loc),
                                  ex_const(l, CONTRACT_MAP_CAP))))
      return 0;
  }

  /* Precheck B: every map field stays within MAP_CAP = 64, else (1, 64). */
  for (i = 0; i < st->field_count; i++) {
    if (st->fields[i].kind == SFIELD_MAP &&
        !hook_precheck_map(l, b, new_state, i, st->fields[i].addr, fuel_loc))
      return 0;
  }

  /* Write pass A: commit all map fields (deletes before upserts). */
  for (i = 0; i < st->field_count; i++) {
    if (st->fields[i].kind == SFIELD_MAP &&
        !hook_write_map(l, b, new_state, i, st->fields[i].addr, fuel_loc))
      return 0;
  }

  /* Write pass B: commit scalar/word fields to state_slot + increment serial. */
  for (i = 0; i < st->field_count; i++) {
    if (st->fields[i].kind == SFIELD_SCALAR) {
      if (!st_store(l, b, ex_const(l, st->fields[i].addr), 0u,
                    ex_load(l, ex_local(l, new_state), 1u + i)))
        return 0;
    } else if (st->fields[i].kind == SFIELD_WORD) {
      uint32_t wp = local_new(l);
      if (!set(l, b, wp, ex_load(l, ex_local(l, new_state), 1u + i)))
        return 0;
      for (k = 0; k < 4u; k++) {
        if (!st_store(l, b, ex_const(l, st->fields[i].addr), k, ex_load(l, ex_local(l, wp), k)))
          return 0;
      }
    }
  }
  if (!st_store(l, b, ex_const(l, st->serial_addr), 0u,
                ex_bin(l, IR_OP_ADD, ex_load(l, ex_const(l, st->serial_addr), 0u), ex_const(l, 1))))
    return 0;

  /* Serialize List Out to out_buf and return (0, event_count). */
  if (!set(l, b, oc, ex_local(l, outs_head)) ||
      !set(l, b, oidx, ex_const(l, 0)) ||
      !set(l, b, ocont, ex_load(l, ex_local(l, oc), 0u)) ||
      !set(l, &owrite_loop, ev, ex_load(l, ex_local(l, oc), 1u)) ||
      !set(l, &owrite_loop, dst,
           ex_bin(l, IR_OP_ADD, ex_const(l, st->out_buf),
                  ex_bin(l, IR_OP_MUL, ex_local(l, oidx), ex_const(l, CONTRACT_OUT_REC_BYTES)))) ||
      !hook_write_out_event(l, &owrite_loop, ev, dst) ||
      !set(l, &owrite_loop, oidx, ex_bin(l, IR_OP_ADD, ex_local(l, oidx), ex_const(l, 1))) ||
      !set(l, &owrite_loop, oc, ex_load(l, ex_local(l, oc), 2u)) ||
      !set(l, &owrite_loop, ocont, ex_load(l, ex_local(l, oc), 0u)) ||
      !st_while(l, b, ex_const(l, CONTRACT_OUT_CAP), ocont, &owrite_loop))
    return 0;

  return emit(l, b, status_return(l, ex_const(l, 0), ex_local(l, oidx)));
}

/* S6 U5 (D5, V1, V2, DV7): synthesize Env and State ctor values from linear memory. */
static const Value *contract_apply_env_state(Low *l, Buf *b, const Value *v) {
  const StateLayout *st = l->state;
  const Value **env_args = arena_alloc(l->m->arena, 4u * sizeof *env_args);
  const Value **st_args = arena_alloc(l->m->arena, ((size_t)st->field_count + 1u) * sizeof *st_args);
  const Value *env_val;
  const Value *st_val;
  uint32_t loc_now;
  uint32_t i;
  if (env_args == NULL || st_args == NULL) {
    (void)oom(l);
    return NULL;
  }
  loc_now = local_new(l);
  if (!set(l, b, loc_now, ex_load(l, ex_const(l, st->state_base), 0u)))
    return NULL;
  env_args[0] = fresh(l, operand(ex_local(l, loc_now)));
  env_args[1] = fresh(l, operand(ex_const(l, st->state_base + 8u)));
  env_args[2] = fresh(l, operand(ex_const(l, st->state_base + 40u)));
  env_args[3] = fresh(l, operand(ex_const(l, st->state_base + 72u)));
  if (env_args[0] == NULL || env_args[1] == NULL || env_args[2] == NULL || env_args[3] == NULL)
    return NULL;
  env_val = val_op(l->m, VAL_OP, OP_CTOR, st->env_ctor, 0u, env_args, 4u);
  if (env_val == NULL)
    return NULL;
  for (i = 0; i < st->field_count; i++) {
    if (st->fields[i].kind == SFIELD_SCALAR) {
      uint32_t sloc = local_new(l);
      if (!set(l, b, sloc, ex_load(l, ex_const(l, st->fields[i].addr), 0u)))
        return NULL;
      st_args[i] = fresh(l, operand(ex_local(l, sloc)));
    } else if (st->fields[i].kind == SFIELD_WORD) {
      Operand wop;
      const IrExpr *base = ex_const(l, st->fields[i].addr);
      if (!word_block(l, b, ex_load(l, base, 0u), ex_load(l, base, 1u),
                      ex_load(l, base, 2u), ex_load(l, base, 3u), &wop))
        return NULL;
      st_args[i] = fresh(l, wop);
    } else {
      st_args[i] = fresh(l, operand(ex_const(l, st->fields[i].addr + 2u)));
    }
    if (st_args[i] == NULL)
      return NULL;
  }
  st_val = val_op(l->m, VAL_OP, OP_CTOR, st->state_ctor, 0u, st_args, st->field_count);
  if (st_val == NULL)
    return NULL;
  v = apply_value(l->m, v, env_val);
  return v == NULL ? NULL : apply_value(l->m, v, st_val);
}

static int lower_entry(Machine *m, uint32_t index, const Entry *e, const StateLayout *st,
                       IrFunc *fn, int *uses_bn254) {
  Low l;
  Buf body = buf_under(NULL);
  IrScalar *params = arena_alloc(m->arena, ((size_t)e->param_count + 1u) * sizeof *params);
  const Value *v;
  const Value *x;
  Operand r;
  uint32_t k;
  memset(&l, 0, sizeof l);
  l.m = m;
  l.local_count = e->param_count;
  l.state = st;
  m->def = m->defs[index].name;
  m->fuel = EVAL_FUEL_STEPS;
  if (params == NULL)
    return oom(&l);
  v = def_value(m, index);
  if (e->contract != CONTRACT_NONE && v != NULL)
    v = contract_apply_env_state(&l, &body, v);
  for (k = 0; k < e->param_count && v != NULL; k++) {
    params[k] = scalar_of(e->param_kind[k]);
    x = fresh(&l, operand(ex_local(&l, k)));
    v = x == NULL ? NULL : apply_value(m, v, x);
  }
  if (!got(&l, v) || !lower(&l, &body, v, &r))
    return 0;
  if (e->result_form == RESULT_HOOK) {
    if (!hook_commit_return(&l, &body, r.w))
      return 0;
  } else if (!emit(&l, &body, entry_return(&l, e->result_form, r.w))) {
    return 0;
  }
  fn->name = m->defs[index].name;
  fn->params = params;
  fn->param_count = e->param_count;
  fn->result = scalar_of(e->result_kind);
  fn->form = form_of(e->result_form);
  fn->local_count = l.local_count;
  fn->body = block_of(&body);
  fn->depth = ir_call_depth(fn);
  if (l.uses_bn254)
    *uses_bn254 = 1;
  return heap_bound(&l, fn) && cost_bound(&l, fn);
}

static void put_le64(unsigned char *dst, uint64_t v) {
  unsigned k;
  for (k = 0; k < 8u; k++)
    dst[k] = (unsigned char)((v >> (8u * k)) & 0xFFu);
}

/* S5 U4a (D2, D3, D7): build the Section 11 persistent governance slot. */
static int gov_slot(Machine *m, IrProgram *prog) {
  unsigned char *slot = arena_alloc(m->arena, GOV_SLOT_BYTES);
  size_t i;
  unsigned k;
  if (slot == NULL)
    return diag_fail(m->diag, "OOM", m->def, "out of memory");
  memset(slot, 0, GOV_SLOT_BYTES);
  put_le64(slot + 8u * (size_t)GOV_W_EPOCH, m->gov.epoch);
  put_le64(slot + 8u * (size_t)GOV_W_RULESET, m->gov.ruleset);
  put_le64(slot + 8u * (size_t)GOV_W_RULESETS, m->gov.rulesets);
  put_le64(slot + 8u * (size_t)GOV_W_PARAM_COUNT, (uint64_t)m->gov.param_count);
  put_le64(slot + 8u * (size_t)GOV_W_T, m->gov.t);
  put_le64(slot + 8u * (size_t)GOV_W_N, m->gov.n);
  for (i = 0; i < m->gov.param_count && i < GOV_MAX_PARAMS; i++) {
    for (k = 0; k < 4u; k++)
      put_le64(slot + GOV_AT_PARAMS + i * 32u + (size_t)k * 8u, m->gov.params[i].limb[k]);
  }
  memcpy(slot + GOV_AT_HASH, m->gov.hash, 32u);
  memcpy(slot + GOV_AT_GROUP, m->gov.group, 33u);
  memcpy(slot + GOV_AT_MEMBERS_HASH, m->gov.members_hash, 32u);
  prog->data = slot;
  prog->heap_base = GOV_SLOT_BYTES;
  return 1;
}

/* S6 U5 (V6): predict BN254 usage from Core AST to compute exact state_base. */
static int core_mentions_bn254(const Core *c, unsigned depth) {
  uint32_t i;
  if (c == NULL || depth > EVAL_DEPTH_LIMIT)
    return 0;
  switch (c->kind) {
  case CORE_OP:
    if (c->op == OP_HASH || c->op == OP_G1_OF || c->op == OP_EC_ADD || c->op == OP_EC_MUL ||
        c->op == OP_ZK_KEY || c->op == OP_ZK_HP_AT || c->op == OP_ZK_SIGN_AT || c->op == OP_ZK_VERIFY_AT)
      return 1;
    for (i = 0; i < c->argc; i++)
      if (core_mentions_bn254(c->args[i], depth + 1u))
        return 1;
    return 0;
  case CORE_LAM:
    return core_mentions_bn254(c->b, depth + 1u);
  case CORE_PI:
  case CORE_SIGMA:
  case CORE_APP:
    return core_mentions_bn254(c->a, depth + 1u) || core_mentions_bn254(c->b, depth + 1u);
  case CORE_VAR:
  case CORE_GLOBAL:
  case CORE_NAT:
  case CORE_WORD:
  case CORE_UNIV:
    return 0;
  }
  return 0;
}

static int program_mentions_bn254(const Machine *m) {
  uint32_t i;
  for (i = 0; i < m->def_count; i++) {
    if (m->defs[i].origin == ORIGIN_PROGRAM && core_mentions_bn254(m->defs[i].body, 0u))
      return 1;
  }
  return 0;
}

static uint64_t state_base_for(int gov, int bn) {
  uint64_t b = 0;
  if (gov && bn) b = (uint64_t)WF_AM_HEAP + (uint64_t)WB_MEM_BYTES;
  else if (gov) b = (uint64_t)WF_AM_HEAP;
  else if (bn) b = (uint64_t)WF_MEM_BYTES + (uint64_t)WB_MEM_BYTES;
  return (b + 7u) & ~(uint64_t)7u;
}

static uint32_t find_family_by_name(const Machine *m, const char *name) {
  uint32_t i;
  for (i = 0; i < m->family_count; i++) {
    if (strcmp(m->families[i].name, name) == 0)
      return i;
  }
  return UINT32_MAX;
}

/* S6 U5 (D1, D3, V2, V9): detect stateful program, lay out linear memory at S,
   and serialize `def init : State` into prog->state_data. */
static int state_layout_init(Machine *m, uint64_t sbase, StateLayout *st, IrProgram *prog) {
  uint32_t env_fam = find_family_by_name(m, "Env");
  uint32_t st_fam = find_family_by_name(m, "State");
  uint32_t out_fam = find_family_by_name(m, "Out");
  uint32_t init_def = UINT32_MAX;
  const CtorInfo *ci;
  const Value *iv;
  unsigned char *data;
  uint64_t off;
  uint32_t i;
  uint32_t m_idx = 0;
  memset(st, 0, sizeof *st);
  if (st_fam == UINT32_MAX || env_fam == UINT32_MAX || out_fam == UINT32_MAX)
    return 1;
  if (m->families[st_fam].param_count != 0u || m->families[st_fam].ctor_count != 1u)
    return 1;
  for (i = 0; i < m->def_count; i++) {
    const Value *dt = m->defs[i].type;
    if (m->defs[i].origin == ORIGIN_PROGRAM && strcmp(m->defs[i].name, "init") == 0 &&
        dt != NULL && dt->kind == VAL_OP && dt->op == OP_FAMILY && dt->argc == 0u && dt->inst == st_fam) {
      init_def = i;
      break;
    }
  }
  if (init_def == UINT32_MAX)
    return 1;
  ci = &m->ctors[m->families[st_fam].first_ctor];
  st->active = 1;
  st->env_fam = env_fam;
  st->env_ctor = m->families[env_fam].first_ctor;
  st->state_fam = st_fam;
  st->state_ctor = m->families[st_fam].first_ctor;
  st->out_fam = out_fam;
  st->init_def = init_def;
  st->state_base = sbase;
  st->out_buf = sbase + CONTRACT_ENV_BYTES;
  st->slot_base = st->out_buf + CONTRACT_OUT_BUF_BYTES;
  st->field_count = ci->field_count;
  st->fields = arena_alloc(m->arena, ((size_t)ci->field_count + 1u) * sizeof *st->fields);
  if (st->fields == NULL)
    return diag_fail(m->diag, "OOM", "init", "out of memory");
  m->def = "init";
  m->fuel = EVAL_FUEL_STEPS;
  off = 0;
  for (i = 0; i < ci->field_count; i++) {
    const Value *ft = eval_core(m, NULL, ci->fields[i].type);
    if (ft == NULL)
      return 0;
    if (val_is(ft, OP_NAT) || val_is(ft, OP_FLAG)) {
      st->fields[i].kind = SFIELD_SCALAR;
      st->fields[i].addr = st->slot_base + off;
      off += 8u;
    } else if (val_is(ft, OP_U256) || val_is(ft, OP_ADDR)) {
      st->fields[i].kind = SFIELD_WORD;
      st->fields[i].addr = st->slot_base + off;
      off += 32u;
    } else if (val_is(ft, OP_KMAP)) {
      st->fields[i].kind = SFIELD_MAP;
      st->fields[i].map_idx = m_idx++;
    } else {
      return diag_fail(m->diag, "REFUSE_LOWER", "init",
                       "persistent state field %s must have type Nat, Flag, U256, Addr or Map K V",
                       ci->fields[i].name);
    }
  }
  st->serial_addr = st->slot_base + off;
  st->tables_base = st->serial_addr + 8u;
  st->map_count = m_idx;
  for (i = 0; i < ci->field_count; i++) {
    if (st->fields[i].kind == SFIELD_MAP)
      st->fields[i].addr = st->tables_base + (uint64_t)st->fields[i].map_idx * CONTRACT_MAP_TABLE_BYTES;
  }
  st->state_data_bytes = (st->tables_base - st->slot_base) + (uint64_t)st->map_count * CONTRACT_MAP_TABLE_BYTES;
  st->state_bytes = CONTRACT_ENV_BYTES + CONTRACT_OUT_BUF_BYTES + st->state_data_bytes;
  data = arena_alloc(m->arena, (size_t)st->state_data_bytes);
  if (data == NULL)
    return diag_fail(m->diag, "OOM", "init", "out of memory");
  memset(data, 0, (size_t)st->state_data_bytes);
  iv = def_value(m, init_def);
  if (iv == NULL)
    return 0;
  if (iv->kind != VAL_OP || iv->op != OP_CTOR || iv->inst != st->state_ctor || iv->argc != ci->field_count)
    return diag_fail(m->diag, "REFUSE_LOWER", "init", "state init must evaluate to a closed State value");
  for (i = 0; i < ci->field_count; i++) {
    const Value *av = iv->args[i];
    size_t rel = (size_t)(st->fields[i].addr - st->slot_base);
    if (st->fields[i].kind == SFIELD_SCALAR) {
      uint64_t w;
      if (av->kind == VAL_NAT) w = av->nat;
      else if (val_is(av, OP_FLAG_YES)) w = 1u;
      else if (val_is(av, OP_FLAG_NO)) w = 0u;
      else return diag_fail(m->diag, "REFUSE_LOWER", "init", "state init field %s must be a closed scalar", ci->fields[i].name);
      put_le64(data + rel, w);
    } else if (st->fields[i].kind == SFIELD_WORD) {
      uint32_t k;
      if (av->kind != VAL_WORD)
        return diag_fail(m->diag, "REFUSE_LOWER", "init", "state init field %s must be a closed word", ci->fields[i].name);
      for (k = 0; k < 4u; k++)
        put_le64(data + rel + 8u * (size_t)k, av->word->limb[k]);
    } else {
      uint32_t e;
      uint32_t count;
      if (!val_is(av, OP_KMAP_OF) || (av->argc % 2u) != 0u)
        return diag_fail(m->diag, "REFUSE_LOWER", "init", "state init map %s must be a closed map", ci->fields[i].name);
      count = av->argc / 2u;
      if (count > CONTRACT_MAP_CAP)
        return diag_fail(m->diag, "REFUSE_LOWER", "init", "state init map %s has %u entries, max is %u",
                         ci->fields[i].name, (unsigned)count, (unsigned)CONTRACT_MAP_CAP);
      put_le64(data + rel, count);
      for (e = 0; e < count; e++) {
        Low tmp_l;
        uint64_t kl[4];
        uint64_t vl[4];
        size_t erel = rel + 8u + (size_t)e * CONTRACT_MAP_ENTRY_BYTES;
        uint32_t k;
        memset(&tmp_l, 0, sizeof tmp_l);
        tmp_l.m = m;
        if (!kmap_lit_limbs(&tmp_l, av->args[2u * e], kl) ||
            !kmap_lit_limbs(&tmp_l, av->args[2u * e + 1u], vl))
          return 0;
        put_le64(data + erel, 1u);
        for (k = 0; k < 4u; k++) {
          put_le64(data + erel + 8u * (size_t)(1u + k), kl[k]);
          put_le64(data + erel + 8u * (size_t)(5u + k), vl[k]);
        }
      }
    }
  }
  prog->stateful = 1;
  prog->state_base = st->state_base;
  prog->state_bytes = st->state_bytes;
  prog->state_data = data;
  prog->state_data_base = st->slot_base;
  prog->state_data_bytes = st->state_data_bytes;
  return 1;
}

static int lower_entries_pass(Machine *m, IrProgram *prog, IrFunc *funcs,
                              const StateLayout *st, size_t *out_count) {
  Entry e;
  size_t n = 0;
  uint32_t i;
  int entry;
  prog->uses_bn254 = 0;
  for (i = 0; i < m->def_count; i++) {
    m->fuel = EVAL_FUEL_STEPS;
    entry = m->defs[i].origin == ORIGIN_PROGRAM && entry_of(m, m->defs[i].type, &e) &&
            (st->active ? e.contract != CONTRACT_NONE : e.contract == CONTRACT_NONE);
    if (entry && !lower_entry(m, i, &e, st->active ? st : NULL, &funcs[n], &prog->uses_bn254))
      return 0;
    n += entry ? 1u : 0u;
  }
  *out_count = n;
  return 1;
}

int lower_program(Machine *m, IrProgram *prog) {
  IrFunc *funcs = arena_alloc(m->arena, ((size_t)m->def_count + 1u) * sizeof *funcs);
  StateLayout st;
  size_t n = 0;
  int guess_bn;
  memset(prog, 0, sizeof *prog);
  prog->funcs = funcs;
  if (funcs == NULL)
    return diag_fail(m->diag, "OOM", m->def, "out of memory");
  if (m->gov.governed && !gov_slot(m, prog))
    return 0;
  guess_bn = program_mentions_bn254(m);
  if (!state_layout_init(m, state_base_for(m->gov.governed, guess_bn), &st, prog))
    return 0;
  if (!lower_entries_pass(m, prog, funcs, &st, &n))
    return 0;
  if (st.active && prog->uses_bn254 != guess_bn) {
    if (!state_layout_init(m, state_base_for(m->gov.governed, prog->uses_bn254), &st, prog))
      return 0;
    if (!lower_entries_pass(m, prog, funcs, &st, &n))
      return 0;
  }
  prog->func_count = n;
  return 1;
}
