/* The type checker (see front/check.h). SHARED by the tcc kits.

   Checking is bidirectional. A term is checked against an expected type (the
   hint) or its type is inferred. Two types are equal when their normal forms
   are equal (front/eval.c). The checker writes core terms (front/core.h). */
#include "front/check.h"
#include "front/lexer.h"
#include "front/parser.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CHECK_DEPTH_LIMIT 2000u
#define SPINE_MAX 64u
#define SHOW_MAX 512u
#define NAMES_MAX 64u
#define UNIVERSE_MAX 2u
#define PRINT_MAX 65536u
#define NO_FAMILY UINT32_MAX
#define NO_DEF UINT32_MAX

#define FAIL(c, code, ...) diag_fail((c)->m->diag, (code), (c)->m->def, __VA_ARGS__)

typedef struct Scope Scope;
struct Scope {
  const char *name; /* NULL for the binder of `A -> B` */
  const Value *type;
  uint32_t level;
  const Scope *next;
};

typedef struct {
  Machine *m;
  const DeclList *decls;
  size_t decl_index;
  const Scope *scope; /* the innermost binder first */
  const Env *env;     /* a variable for each binder */
  uint32_t level;     /* the number of binders */
  unsigned depth;
  uint32_t eta_count;
  uint32_t self;      /* the family whose fields are checked, or NO_FAMILY */
  uint32_t self_uses; /* the uses of that family in the current field */
} Checker;

typedef enum {
  RULE_TYPE0,
  RULE_TYPE1,
  RULE_TYPE2,
  RULE_EQ,
  RULE_VALUE0,
  RULE_PAIR,
  RULE_INJ,
  RULE_EMPTY,
  RULE_SOME,
  RULE_CONS,
  RULE_PACK,
  RULE_REFL,
  RULE_PART,
  RULE_SIGMA_PART,
  RULE_EITHER,
  RULE_OPTION,
  RULE_ELIM,
  RULE_PURE,
  RULE_MAP,
  RULE_BIND,
  RULE_FILTER,
  RULE_FOLD,
  RULE_UNFOLD,
  RULE_SYMM,
  RULE_TRANS,
  RULE_CONG,
  RULE_TRANSPORT,
  RULE_NAT2,
  RULE_U256_2,
  RULE_FIXED,
  RULE_ADDR2,
  RULE_TO_U256,
  RULE_FLAG_IF,
  RULE_KMAP,
  RULE_KMAP_GET,
  RULE_KMAP_SET,
  RULE_CODE,
  RULE_ENTRY,
  RULE_GOV
} Rule;

typedef struct {
  const char *name;
  uint32_t arity; /* fold: the least number of arguments */
  Rule rule;
  Op op;
  Op result;     /* VALUE0, NAT2: the result type. EMPTY, INJ: the type former. */
  uint32_t part; /* INJ, PART, SIGMA_PART: 0 or 1 */
} Builtin;

static const Builtin BUILTINS[] = {
  {"Nat", 0, RULE_TYPE0, OP_NAT, OP_NAT, 0},
  {"Flag", 0, RULE_TYPE0, OP_FLAG, OP_NAT, 0},
  {"U256", 0, RULE_TYPE0, OP_U256, OP_NAT, 0},
  {"G1", 0, RULE_TYPE0, OP_G1, OP_NAT, 0},
  {"Addr", 0, RULE_TYPE0, OP_ADDR, OP_NAT, 0},
  {"Unit", 0, RULE_TYPE0, OP_UNIT, OP_NAT, 0},
  {"Prod", 2, RULE_TYPE2, OP_PROD, OP_NAT, 0},
  {"Sum", 2, RULE_TYPE2, OP_SUM, OP_NAT, 0},
  {"Option", 1, RULE_TYPE1, OP_OPTION, OP_NAT, 0},
  {"List", 1, RULE_TYPE1, OP_LIST, OP_NAT, 0},
  {"Eq", 3, RULE_EQ, OP_EQ, OP_NAT, 0},
  {"unit", 0, RULE_VALUE0, OP_UNIT_VAL, OP_UNIT, 0},
  {"flagYes", 0, RULE_VALUE0, OP_FLAG_YES, OP_FLAG, 0},
  {"flagNo", 0, RULE_VALUE0, OP_FLAG_NO, OP_FLAG, 0},
  {"pair", 2, RULE_PAIR, OP_PAIR, OP_PROD, 0},
  {"inl", 1, RULE_INJ, OP_INL, OP_SUM, 0},
  {"inr", 1, RULE_INJ, OP_INR, OP_SUM, 1},
  {"none", 0, RULE_EMPTY, OP_NONE, OP_OPTION, 0},
  {"nil", 0, RULE_EMPTY, OP_NIL, OP_LIST, 0},
  {"some", 1, RULE_SOME, OP_SOME, OP_OPTION, 0},
  {"cons", 2, RULE_CONS, OP_CONS, OP_LIST, 0},
  {"pack", 2, RULE_PACK, OP_PACK, OP_NAT, 0},
  {"refl", 0, RULE_REFL, OP_REFL, OP_EQ, 0},
  {"first", 1, RULE_PART, OP_FIRST, OP_PROD, 0},
  {"second", 1, RULE_PART, OP_SECOND, OP_PROD, 1},
  {"witness", 1, RULE_SIGMA_PART, OP_WITNESS, OP_NAT, 0},
  {"payload", 1, RULE_SIGMA_PART, OP_PAYLOAD, OP_NAT, 1},
  {"either", 3, RULE_EITHER, OP_EITHER, OP_SUM, 0},
  {"option", 3, RULE_OPTION, OP_OPTION_ELIM, OP_OPTION, 0},
  {"Entry", 1, RULE_TYPE1, OP_ENTRY, OP_NAT, 0},
  {"ok", 1, RULE_SOME, OP_OK, OP_ENTRY, 0},
  {"refused", 1, RULE_CODE, OP_REFUSED, OP_ENTRY, 0},
  {"underfunded", 1, RULE_CODE, OP_UNDERFUNDED, OP_ENTRY, 0},
  {"entry", 4, RULE_ENTRY, OP_ENTRY_ELIM, OP_ENTRY, 0},
  {"elim", 3, RULE_ELIM, OP_ELIM, OP_SUM, 0},
  {"pure", 1, RULE_PURE, OP_PURE, OP_NAT, 0},
  {"map", 2, RULE_MAP, OP_MAP, OP_NAT, 0},
  {"bind", 2, RULE_BIND, OP_BIND, OP_NAT, 0},
  {"filter", 2, RULE_FILTER, OP_FILTER, OP_NAT, 0},
  {"fold", 2, RULE_FOLD, OP_FOLD_NAT, OP_NAT, 0},
  {"unfold", 3, RULE_UNFOLD, OP_UNFOLD, OP_LIST, 0},
  {"symm", 1, RULE_SYMM, OP_SYMM, OP_EQ, 0},
  {"trans", 2, RULE_TRANS, OP_TRANS, OP_EQ, 0},
  {"cong", 2, RULE_CONG, OP_CONG, OP_EQ, 0},
  {"transport", 3, RULE_TRANSPORT, OP_TRANSPORT, OP_EQ, 0},
  {"natAdd", 2, RULE_NAT2, OP_NAT_ADD, OP_NAT, 0},
  {"natSub", 2, RULE_NAT2, OP_NAT_SUB, OP_NAT, 0},
  {"natMul", 2, RULE_NAT2, OP_NAT_MUL, OP_NAT, 0},
  {"natEq", 2, RULE_NAT2, OP_NAT_EQ, OP_FLAG, 0},
  {"natLe", 2, RULE_NAT2, OP_NAT_LE, OP_FLAG, 0},
  {"natAddOk", 2, RULE_NAT2, OP_NAT_ADD_OK, OP_FLAG, 0},
  {"natMulOk", 2, RULE_NAT2, OP_NAT_MUL_OK, OP_FLAG, 0},
  {"flagIf", 3, RULE_FLAG_IF, OP_FLAG_IF, OP_FLAG, 0},
  {"u256Add", 2, RULE_U256_2, OP_U256_ADD, OP_U256, 0},
  {"u256Sub", 2, RULE_U256_2, OP_U256_SUB, OP_U256, 0},
  {"u256Mul", 2, RULE_U256_2, OP_U256_MUL, OP_U256, 0},
  {"u256Le", 2, RULE_U256_2, OP_U256_LE, OP_FLAG, 0},
  {"u256Eq", 2, RULE_U256_2, OP_U256_EQ, OP_FLAG, 0},
  {"u256AddOk", 2, RULE_U256_2, OP_U256_ADD_OK, OP_FLAG, 0},
  {"u256MulOk", 2, RULE_U256_2, OP_U256_MUL_OK, OP_FLAG, 0},
  {"toU256", 1, RULE_TO_U256, OP_TO_U256, OP_U256, 0},
  {"toNat", 1, RULE_U256_2, OP_TO_NAT, OP_NAT, 0},
  {"addrEq", 2, RULE_ADDR2, OP_ADDR_EQ, OP_FLAG, 0},
  {"addrToU256", 1, RULE_ADDR2, OP_ADDR_TO_U256, OP_U256, 0},
  {"hash", 2, RULE_U256_2, OP_HASH, OP_U256, 0},
  {"ecAdd", 2, RULE_FIXED, OP_EC_ADD, OP_G1, 0},
  {"ecMul", 2, RULE_FIXED, OP_EC_MUL, OP_G1, 0},
  {"zkKey", 1, RULE_FIXED, OP_ZK_KEY, OP_U256, 0},
  {"zkHpAt", 2, RULE_FIXED, OP_ZK_HP_AT, OP_G1, 0},
  {"zkSignAt", 4, RULE_FIXED, OP_ZK_SIGN_AT, OP_OPTION, 0},
  {"zkVerifyAt", 4, RULE_FIXED, OP_ZK_VERIFY_AT, OP_FLAG, 0},
  {"g1Of", 2, RULE_FIXED, OP_G1_OF, OP_OPTION, 0},
  {"g1X", 1, RULE_FIXED, OP_G1_X, OP_U256, 0},
  {"g1Y", 1, RULE_FIXED, OP_G1_Y, OP_U256, 0},
  {"g1Gen", 0, RULE_FIXED, OP_G1_GEN, OP_G1, 0},
  {"Map", 2, RULE_KMAP, OP_KMAP, OP_NAT, 0},
  {"mapEmpty", 0, RULE_EMPTY, OP_KMAP_OF, OP_KMAP, 0},
  {"mapGet", 2, RULE_KMAP_GET, OP_KMAP_GET, OP_KMAP, 0},
  {"mapSet", 3, RULE_KMAP_SET, OP_KMAP_SET, OP_KMAP, 0},
  {"govEpoch", 0, RULE_GOV, OP_GOV_EPOCH, OP_NAT, 0},
  {"govRuleset", 0, RULE_GOV, OP_GOV_RULESET, OP_NAT, 0},
  {"govParam", 1, RULE_GOV, OP_GOV_PARAM, OP_U256, 0}
};

#define BUILTIN_COUNT ((uint32_t)(sizeof BUILTINS / sizeof BUILTINS[0]))

/* Names that no declaration can take (rule R4). */
static const char *const RESERVED[] = {"Bool", "Text"};

typedef enum {
  HEAD_TERM, /* a local, a definition or another term: plain application */
  HEAD_FAMILY,
  HEAD_CTOR,
  HEAD_PROJ,
  HEAD_BUILTIN
} HeadKind;

typedef struct {
  HeadKind kind;
  uint32_t index; /* FAMILY: the family. CTOR, PROJ: the constructor. */
  uint32_t field; /* PROJ: the field number */
  const Builtin *builtin;
} Head;

/* One application of a core name to the arguments of a spine. */
typedef struct {
  Checker *c;
  const Builtin *b;
  const Term *const *args;
  uint32_t argc;      /* the arguments in the spine */
  const Value *hint;  /* the expected type of the result, or NULL */
  const Value *outer; /* the expected type of the whole spine, or NULL */
  uint32_t used;      /* the arguments that the core name takes */
  const Value *type;  /* the type of the result */
} Call;

static const Core *nul(int failed) {
  (void)failed;
  return NULL;
}

static const Value *vnul(int failed) {
  (void)failed;
  return NULL;
}

static Core *new_core(Checker *c, CoreKind kind) {
  Core *k = arena_alloc(c->m->arena, sizeof *k);
  if (k == NULL) {
    FAIL(c, "OOM", "out of memory");
    return NULL;
  }
  k->kind = kind;
  return k;
}

static const Core *core_index(Checker *c, CoreKind kind, uint32_t index) {
  Core *k = new_core(c, kind);
  if (k != NULL)
    k->index = index;
  return k;
}

static const Core *core_leaf(Checker *c, CoreKind kind, uint64_t nat) {
  Core *k = new_core(c, kind);
  if (k != NULL)
    k->nat = nat;
  return k;
}

static const Core *core_word(Checker *c, uint64_t sort, const U256 *word) {
  Core *k = new_core(c, CORE_WORD);
  if (k != NULL) {
    k->nat = sort;
    k->word = word;
  }
  return k;
}

static const Core *core_bind(Checker *c, CoreKind kind, const char *name, const Core *a, const Core *b) {
  Core *k;
  if (b == NULL || (a == NULL && kind != CORE_LAM))
    return NULL;
  k = new_core(c, kind);
  if (k == NULL)
    return NULL;
  k->name = name;
  k->a = a;
  k->b = b;
  return k;
}

static const Core *core_app(Checker *c, const Core *f, const Core *x) {
  Core *k;
  if (f == NULL || x == NULL)
    return NULL;
  k = new_core(c, CORE_APP);
  if (k == NULL)
    return NULL;
  k->a = f;
  k->b = x;
  return k;
}

static const Core *core_op(Checker *c, Op op, uint32_t inst, uint32_t field, const Core *const *args, uint32_t n) {
  const Core **copy = arena_alloc(c->m->arena, ((size_t)n + 1u) * sizeof *copy);
  Core *k;
  uint32_t i;
  if (copy == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  for (i = 0; i < n; i++) {
    if (args[i] == NULL)
      return NULL;
    copy[i] = args[i];
  }
  k = new_core(c, CORE_OP);
  if (k == NULL)
    return NULL;
  k->op = op;
  k->inst = inst;
  k->field = field;
  k->args = copy;
  k->argc = n;
  return k;
}

static const Core *op3(Checker *c, Op op, uint32_t inst, uint32_t n, const Core *a, const Core *b, const Core *x) {
  const Core *args[3];
  args[0] = a;
  args[1] = b;
  args[2] = x;
  return core_op(c, op, inst, 0, args, n);
}

static const Value *tyop(Checker *c, Op op, uint32_t n, const Value *a, const Value *b, const Value *x) {
  return val_make(c->m, op, 0, n, a, b, x);
}

static const Value *nat_type(Checker *c) {
  return tyop(c, OP_NAT, 0, NULL, NULL, NULL);
}

static const Value *flag_type(Checker *c) {
  return tyop(c, OP_FLAG, 0, NULL, NULL, NULL);
}

/* The value of the core term K in the current context. */
static const Value *here(Checker *c, const Core *k) {
  return k == NULL ? NULL : eval_core(c->m, c->env, k);
}

/* V in the surface syntax, for a diagnostic. */
static const char *show(Checker *c, const Value *v) {
  const char *names[NAMES_MAX];
  const Scope *s;
  char *buf = arena_alloc(c->m->arena, SHOW_MAX);
  uint32_t count = c->level < NAMES_MAX ? c->level : NAMES_MAX;
  for (s = c->scope; s != NULL; s = s->next) {
    if (s->level < NAMES_MAX)
      names[s->level] = s->name != NULL ? s->name : "_";
  }
  if (buf == NULL || v == NULL)
    return "?";
  value_print(c->m, names, count, v, buf, SHOW_MAX);
  return buf;
}

static int push(Checker *c, const char *name, const Value *type) {
  Scope *s = arena_alloc(c->m->arena, sizeof *s);
  const Env *e = env_push(c->m, c->env, val_var(c->m, c->level));
  if (type == NULL || s == NULL || e == NULL)
    return c->m->diag->set ? 0 : FAIL(c, "OOM", "out of memory");
  s->name = name;
  s->type = type;
  s->level = c->level;
  s->next = c->scope;
  c->scope = s;
  c->env = e;
  c->level++;
  return 1;
}

static void pop(Checker *c) {
  c->scope = c->scope->next;
  c->env = c->env->next;
  c->level--;
}

/* 1 when a term of type FOUND can stand where WANT is expected.
   Universes are not cumulative (former F14). */
static int expect(Checker *c, const Value *found, const Value *want) {
  if (found == NULL || want == NULL)
    return 0;
  if (conv_values(c->m, c->level, found, want))
    return 1;
  return FAIL(c, "TYPE_MISMATCH", "expected a term of type %s, found a term of type %s", show(c, want), show(c, found));
}

static const Scope *find_local(const Checker *c, const char *name) {
  const Scope *s;
  for (s = c->scope; s != NULL; s = s->next) {
    if (s->name != NULL && strcmp(s->name, name) == 0)
      return s;
  }
  return NULL;
}

static uint32_t find_def(const Machine *m, const char *name) {
  uint32_t i;
  for (i = 0; i < m->def_count; i++) {
    if (strcmp(m->defs[i].name, name) == 0)
      return i;
  }
  return NO_DEF;
}

/* An environment that binds VALS in order: the last one is index 0. */
static const Env *env_of(Checker *c, const Value *const *vals, uint32_t n) {
  const Env *e = NULL;
  uint32_t i;
  for (i = 0; i < n; i++)
    e = env_push(c->m, e, vals[i]);
  return e;
}

static const Core *elab(Checker *c, const Term *t, const Value *hint, const Value **type);
static const Core *check_lam(Checker *c, const Term *t, const Value *hint, const Value **type);

static const Core *check(Checker *c, const Term *t, const Value *want) {
  const Value *type = NULL;
  return want == NULL ? NULL : elab(c, t, want, &type);
}

static const Core *infer(Checker *c, const Term *t, const Value **type) {
  *type = NULL;
  return elab(c, t, NULL, type);
}

/* infer, but a failure leaves no diagnostic. */
static const Core *try_infer(Checker *c, const Term *t, const Value **type) {
  Diag saved = *c->m->diag;
  const Core *k = infer(c, t, type);
  if (k == NULL)
    *c->m->diag = saved;
  return k;
}

static const Core *check_type(Checker *c, const Term *t, uint64_t *level) {
  const Value *type = NULL;
  const Core *k = infer(c, t, &type);
  if (k == NULL)
    return NULL;
  if (type == NULL || type->kind != VAL_UNIV)
    return nul(FAIL(c, "TYPE_MISMATCH", "expected a type, found a term of type %s", show(c, type)));
  *level = type->nat;
  return k;
}

/* Compares the inferred *TYPE with HINT. */
static const Core *finish(Checker *c, const Core *k, const Value *hint, const Value **type) {
  if (k == NULL || *type == NULL)
    return NULL;
  if (hint != NULL && !expect(c, *type, hint))
    return NULL;
  *type = hint != NULL ? hint : *type;
  return k;
}

/* 1 when T is Option A, List A or Sum E A. *ELEM is A. */
static int carrier_of(const Value *t, Carrier *carrier, const Value **elem) {
  if (val_is(t, OP_OPTION) || val_is(t, OP_LIST)) {
    *carrier = val_is(t, OP_OPTION) ? CARRIER_OPTION : CARRIER_LIST;
    *elem = t->args[0];
    return 1;
  }
  if (!val_is(t, OP_SUM))
    return 0;
  *carrier = CARRIER_SUM;
  *elem = t->args[1];
  return 1;
}

/* SHAPE (Option, List or Sum E) with the element ELEM. */
static const Value *carried(Checker *c, const Value *shape, const Value *elem) {
  if (shape == NULL)
    return NULL;
  return val_is(shape, OP_SUM) ? tyop(c, OP_SUM, 2, shape->args[0], elem, NULL) : tyop(c, shape->op, 1, elem, NULL, NULL);
}

/* Checks T as a function from DOM. *RESULT is WANT, or the result type that
   T infers when WANT is NULL. */
static const Core *fn_into(Checker *c, const Term *t, const Value *dom, const Value *want, const Value **result) {
  const Value *ft = NULL;
  const Core *f;
  if (want != NULL) {
    *result = want;
    return check(c, t, val_arrow(c->m, dom, want));
  }
  f = infer(c, t, &ft);
  if (f == NULL)
    return NULL;
  if (ft == NULL || ft->kind != VAL_PI)
    return nul(FAIL(c, "TYPE_NOT_FUNCTION", "expected a function, found a term of type %s", show(c, ft)));
  *result = closure_apply(c->m, ft, val_var(c->m, c->level));
  /* Compare at two fresh arguments before the result leaves the binder.
     Reusing its level in expect would capture a dependent result. */
  if (!conv_values(c->m, c->level + 2u, *result,
                   closure_apply(c->m, ft, val_var(c->m, c->level + 1u))))
    return nul(FAIL(c, "TYPE_MISMATCH", "this operation needs a function with a non-dependent result type"));
  return expect(c, ft, val_arrow(c->m, dom, *result)) ? f : NULL;
}

/* The argument type of the function T, from its binder or its type. */
static const Value *lam_domain(Checker *c, const Term *t) {
  uint64_t level = 0;
  const Value *ft = NULL;
  if (t->kind == TERM_LAM && t->left != NULL)
    return here(c, check_type(c, t->left, &level));
  return try_infer(c, t, &ft) != NULL && ft != NULL && ft->kind == VAL_PI ? ft->dom : NULL;
}

/* The carried argument ARG of map, bind or filter. When ARG does not infer
   (`inr 3`), its type comes from the expected type and from the binder of
   the function FN. */
static const Core *carried_arg(Call *k, const Term *arg, const Term *fn, const Value **type) {
  Checker *c = k->c;
  Carrier carrier = CARRIER_OPTION;
  const Value *elem = NULL;
  const Value *dom;
  const Core *x = try_infer(c, arg, type);
  if (x != NULL)
    return x;
  if (!carrier_of(k->hint, &carrier, &elem))
    return infer(c, arg, type);
  dom = lam_domain(c, fn);
  if (dom == NULL)
    return infer(c, arg, type);
  *type = carried(c, k->hint, dom);
  return check(c, arg, *type);
}

static const Core *need_type(Call *k, const char *what) {
  return nul(FAIL(k->c, "TYPE_INFER", "%s needs a declared type %s here", k->b->name, what));
}

static const Core *not_carrier(Call *k, const Value *type) {
  return nul(FAIL(k->c, "TYPE_MISMATCH", "%s needs a value of type Option A, List A or Sum E A, found a term of type %s", k->b->name, show(k->c, type)));
}

static const Core *infer_eq(Call *k, uint32_t i, const Value **type) {
  const Core *e = infer(k->c, k->args[i], type);
  if (e == NULL)
    return NULL;
  return val_is(*type, OP_EQ) ? e : nul(FAIL(k->c, "TYPE_MISMATCH", "%s needs a proof of type Eq A a b, found a term of type %s", k->b->name, show(k->c, *type)));
}

static const Core *rule_type1(Call *k) {
  uint64_t level = 0;
  const Core *a = check_type(k->c, k->args[0], &level);
  k->type = val_univ(k->c->m, level);
  return op3(k->c, k->b->op, 0, 1, a, NULL, NULL);
}

static const Core *rule_type2(Call *k) {
  uint64_t la = 0;
  uint64_t lb = 0;
  const Core *a = check_type(k->c, k->args[0], &la);
  const Core *b = a == NULL ? NULL : check_type(k->c, k->args[1], &lb);
  k->type = val_univ(k->c->m, la > lb ? la : lb);
  return op3(k->c, k->b->op, 0, 2, a, b, NULL);
}

static const Core *rule_eq(Call *k) {
  Checker *c = k->c;
  uint64_t level = 0;
  const Core *t = check_type(c, k->args[0], &level);
  const Value *tv = here(c, t);
  const Core *a = check(c, k->args[1], tv);
  const Core *b = a == NULL ? NULL : check(c, k->args[2], tv);
  k->type = val_univ(c->m, 0);
  return op3(c, OP_EQ, 0, 3, t, a, b);
}

static const Core *rule_pair(Call *k) {
  Checker *c = k->c;
  const Value *ta = val_is(k->hint, OP_PROD) ? k->hint->args[0] : NULL;
  const Value *tb = val_is(k->hint, OP_PROD) ? k->hint->args[1] : NULL;
  const Core *a = ta != NULL ? check(c, k->args[0], ta) : infer(c, k->args[0], &ta);
  const Core *b = a == NULL ? NULL : (tb != NULL ? check(c, k->args[1], tb) : infer(c, k->args[1], &tb));
  k->type = tyop(c, OP_PROD, 2, ta, tb, NULL);
  return op3(c, OP_PAIR, 0, 2, a, b, NULL);
}

static const Core *rule_inj(Call *k) {
  if (!val_is(k->hint, OP_SUM))
    return need_type(k, "Sum A B");
  k->type = k->hint;
  return op3(k->c, k->b->op, 0, 1, check(k->c, k->args[0], k->hint->args[k->b->part]), NULL, NULL);
}

static const Core *rule_empty(Call *k) {
  if (!val_is(k->hint, k->b->result))
    return need_type(k, k->b->result == OP_OPTION ? "Option A" : k->b->result == OP_KMAP ? "Map K V" : "List A");
  k->type = k->hint;
  return op3(k->c, k->b->op, 0, 0, NULL, NULL, NULL);
}

/* some x, ok x: the row gives the type former (result) and the constructor (op). */
static const Core *rule_some(Call *k) {
  Checker *c = k->c;
  const Value *a = val_is(k->hint, k->b->result) ? k->hint->args[0] : NULL;
  const Core *x = a != NULL ? check(c, k->args[0], a) : infer(c, k->args[0], &a);
  k->type = tyop(c, k->b->result, 1, a, NULL, NULL);
  return op3(c, k->b->op, 0, 1, x, NULL, NULL);
}

/* refused n, underfunded n: the hint must give Entry A, as for none. */
static const Core *rule_code(Call *k) {
  Checker *c = k->c;
  const Core *n;
  if (!val_is(k->hint, OP_ENTRY))
    return need_type(k, "Entry A");
  n = check(c, k->args[0], nat_type(c));
  k->type = k->hint;
  return op3(c, k->b->op, 0, 1, n, NULL, NULL);
}

static const Core *rule_cons(Call *k) {
  Checker *c = k->c;
  const Value *a = val_is(k->hint, OP_LIST) ? k->hint->args[0] : NULL;
  const Core *x = a != NULL ? check(c, k->args[0], a) : infer(c, k->args[0], &a);
  const Value *list = tyop(c, OP_LIST, 1, a, NULL, NULL);
  const Core *xs = x == NULL ? NULL : check(c, k->args[1], list);
  k->type = list;
  return op3(c, OP_CONS, 0, 2, x, xs, NULL);
}

static const Core *rule_pack(Call *k) {
  Checker *c = k->c;
  const Value *s = k->hint;
  const Core *w;
  const Core *p;
  if (s == NULL || s->kind != VAL_SIGMA)
    return need_type(k, "Sigma (x : A) B");
  w = check(c, k->args[0], s->dom);
  p = w == NULL ? NULL : check(c, k->args[1], closure_apply(c->m, s, here(c, w)));
  k->type = s;
  return op3(c, OP_PACK, 0, 2, w, p, NULL);
}

static const Core *rule_refl(Call *k) {
  Checker *c = k->c;
  const Value *e = k->hint;
  if (!val_is(e, OP_EQ))
    return need_type(k, "Eq A a b");
  if (!conv_values(c->m, c->level, e->args[1], e->args[2]))
    return nul(FAIL(c, "TYPE_REFL", "refl cannot prove the equality: the left side normalizes to %s, the right side normalizes to %s", show(c, e->args[1]), show(c, e->args[2])));
  k->type = e;
  return op3(c, OP_REFL, 0, 0, NULL, NULL, NULL);
}

static const Core *rule_part(Call *k) {
  Checker *c = k->c;
  const Value *pt = NULL;
  const Core *p = infer(c, k->args[0], &pt);
  if (p == NULL)
    return NULL;
  if (!val_is(pt, OP_PROD))
    return nul(FAIL(c, "TYPE_MISMATCH", "%s needs a pair, found a term of type %s", k->b->name, show(c, pt)));
  k->type = pt->args[k->b->part];
  return op3(c, k->b->op, 0, 1, p, NULL, NULL);
}

static const Core *rule_sigma_part(Call *k) {
  Checker *c = k->c;
  const Value *st = NULL;
  const Core *s = infer(c, k->args[0], &st);
  const Core *w;
  if (s == NULL)
    return NULL;
  if (st == NULL || st->kind != VAL_SIGMA)
    return nul(FAIL(c, "TYPE_MISMATCH", "%s needs a Sigma value, found a term of type %s", k->b->name, show(c, st)));
  w = op3(c, OP_WITNESS, 0, 1, s, NULL, NULL);
  k->type = k->b->part == 0u ? st->dom : closure_apply(c->m, st, here(c, w));
  return k->b->part == 0u ? w : op3(c, OP_PAYLOAD, 0, 1, s, NULL, NULL);
}

/* either f g s */
static const Core *rule_either(Call *k) {
  Checker *c = k->c;
  const Value *st = NULL;
  const Value *res = NULL;
  const Core *s = infer(c, k->args[2], &st);
  const Core *f;
  const Core *g;
  if (s == NULL)
    return NULL;
  if (!val_is(st, OP_SUM))
    return nul(FAIL(c, "TYPE_MISMATCH", "either needs a value of type Sum A B, found a term of type %s", show(c, st)));
  f = fn_into(c, k->args[0], st->args[0], k->hint, &res);
  g = f == NULL ? NULL : check(c, k->args[1], val_arrow(c->m, st->args[1], res));
  k->type = res;
  return op3(c, OP_EITHER, 0, 3, f, g, s);
}

/* option z f o */
static const Core *rule_option(Call *k) {
  Checker *c = k->c;
  const Value *ot = NULL;
  const Value *res = k->hint;
  const Core *o = infer(c, k->args[2], &ot);
  const Core *z;
  const Core *f;
  if (o == NULL)
    return NULL;
  if (!val_is(ot, OP_OPTION))
    return nul(FAIL(c, "TYPE_MISMATCH", "option needs a value of type Option A, found a term of type %s", show(c, ot)));
  z = res != NULL ? check(c, k->args[0], res) : infer(c, k->args[0], &res);
  f = z == NULL ? NULL : check(c, k->args[1], val_arrow(c->m, ot->args[0], res));
  k->type = res;
  return op3(c, OP_OPTION_ELIM, 0, 3, z, f, o);
}

/* entry f r u e */
static const Core *rule_entry(Call *k) {
  Checker *c = k->c;
  const Value *et = NULL;
  const Value *res = NULL;
  const Core *args[4] = {NULL, NULL, NULL, NULL};
  args[3] = infer(c, k->args[3], &et);
  if (args[3] == NULL)
    return NULL;
  if (!val_is(et, OP_ENTRY))
    return nul(FAIL(c, "TYPE_MISMATCH", "entry needs a value of type Entry A, found a term of type %s", show(c, et)));
  args[0] = fn_into(c, k->args[0], et->args[0], k->hint, &res);
  args[1] = args[0] == NULL ? NULL : check(c, k->args[1], val_arrow(c->m, nat_type(c), res));
  args[2] = args[1] == NULL ? NULL : check(c, k->args[2], val_arrow(c->m, nat_type(c), res));
  if (args[2] == NULL)
    return NULL;
  k->type = res;
  return core_op(c, OP_ENTRY_ELIM, 0, 0, args, 4);
}

/* bylaw-lang S1 U4a (restrict-lang S4): the type of case I of elim with
   the motive PV on a value of type ST: (a : A) -> P (inl a),
   (b : B) -> P (inr b), or P unit. */
static const Value *elim_case(Checker *c, const Value *pv, const Value *st, uint32_t i) {
  const Value *x = val_var(c->m, c->level);
  if (val_is(st, OP_UNIT))
    return apply_value(c->m, pv, tyop(c, OP_UNIT_VAL, 0, NULL, NULL, NULL));
  return here(c, core_bind(c, CORE_PI, i == 0u ? "a" : "b", quote_value(c->m, c->level, st->args[i]),
                           quote_value(c->m, c->level + 1u, apply_value(c->m, pv, tyop(c, i == 0u ? OP_INL : OP_INR, 1, x, NULL, NULL)))));
}

/* A printed motive has no binder annotation. Its domain can instead come
   from the scrutinee at the Unit or Sum argument position. */
static const Value *elim_domain(Checker *c, const Term *const *args, uint32_t argc) {
  const Value *dom = lam_domain(c, args[0]);
  uint32_t i;
  if (dom != NULL || args[0]->kind != TERM_LAM || args[0]->left != NULL)
    return dom;
  for (i = 2u; i < argc && i < 4u; i++) {
    if (try_infer(c, args[i], &dom) != NULL && val_is(dom, i == 2u ? OP_UNIT : OP_SUM))
      return dom;
  }
  return NULL;
}

/* The last domain S of the motive type PT = (x1 : X1) -> .. -> (s : S) ->
   Type k, with *D the number of domains before S. */
static const Value *motive_domain(Checker *c, const Value *pt, uint32_t *d) {
  const Value *v = pt;
  uint32_t n;
  for (n = 0; v != NULL && v->kind == VAL_PI; n++) {
    const Value *cod = closure_apply(c->m, v, val_var(c->m, c->level + n));
    if (cod != NULL && cod->kind == VAL_UNIV) {
      *d = n;
      return v->dom;
    }
    v = cod;
  }
  return vnul(FAIL(c, "TYPE_MISMATCH", "elim needs a motive of type X -> Type k, found a term of type %s", show(c, pt)));
}

/* S3 U7: check, but a failure leaves no diagnostic. */
static const Core *try_check(Checker *c, const Term *t, const Value *type) {
  Diag saved = *c->m->diag;
  const Core *k = check(c, t, type);
  if (k == NULL)
    *c->m->diag = saved;
  return k;
}

/* The count text of elim (S2 U6 R2, S3 U7). TAIL is "" or " and no
   scrutinee". */
static const Core *elim_count(Checker *c, const Value *st, uint32_t want, uint32_t found, const char *tail) {
  return nul(FAIL(c, "TYPE_MISMATCH", "elim: the motive is on %s, so it needs %u case%s before the scrutinee; found %u%s", show(c, st), want, want == 1u ? "" : "s", found, tail));
}

/* elim P c1 .. cn x (restrict-lang USER ruling S4, bylaw-lang S1 U4a):
   the dependent eliminator of Sum A B (two cases) and Unit (one case),
   with the motive P : X -> Type k and the type P x. Nat, List, Option,
   Eq or a family has no elim (the restrict S7 B1 family elim is not
   ported). */
static const Core *rule_elim(Call *k) {
  Checker *c = k->c;
  const Value *st = elim_domain(c, k->args, k->argc);
  const Value *pt = NULL;
  const Value *pv;
  const Value *at = NULL;
  const Core *cores[4] = {NULL, NULL, NULL, NULL};
  const Core *s;
  uint32_t want;
  uint32_t d = 0;
  uint32_t i;
  if (st != NULL && k->args[0]->kind == TERM_LAM && k->args[0]->left == NULL) {
    uint64_t level = 0;
    const Core *body;
    if (!push(c, k->args[0]->name, st))
      return NULL;
    body = check_type(c, k->args[0]->right, &level);
    pop(c);
    cores[0] = core_bind(c, CORE_LAM, k->args[0]->name, NULL, body);
    pt = val_arrow(c->m, st, val_univ(c->m, level));
  } else {
    cores[0] = infer(c, k->args[0], &pt);
  }
  if (cores[0] == NULL)
    return NULL;
  st = motive_domain(c, pt, &d);
  if (st == NULL)
    return NULL;
  if (d != 0u || (!val_is(st, OP_SUM) && !val_is(st, OP_UNIT)))
    return nul(FAIL(c, "TYPE_MISMATCH", "elim needs a motive on Sum A B or Unit, found a motive of type %s", show(c, pt)));
  want = val_is(st, OP_SUM) ? 2u : 1u;
  pv = here(c, cores[0]);
  if (k->argc < want + 2u) {
    /* S2 U6 R2: with too few arguments no extra one follows the scrutinee,
       so the last argument is the scrutinee; its type fault comes first.
       S3 U7 (S2 carry (c)): a last argument that does not check against
       the motive domain but checks as the case at its position shows that
       the call omits the scrutinee. */
    if (k->argc >= 2u && try_check(c, k->args[k->argc - 1u], st) == NULL &&
        try_check(c, k->args[k->argc - 1u], elim_case(c, pv, st, k->argc - 2u)) != NULL)
      return elim_count(c, st, want, k->argc - 1u, " and no scrutinee");
    if (k->argc >= 2u && check(c, k->args[k->argc - 1u], st) == NULL)
      return NULL;
    return elim_count(c, st, want, k->argc >= 2u ? k->argc - 2u : 0u, "");
  }
  /* S3 U7 (S2 carry (b)): extra arguments are legal, so with a motive on
     Unit the argument after the case is the scrutinee. When it is not a
     Unit and the next argument is a Sum, the count text names the motive
     domain. */
  if (want == 1u && k->argc >= 4u && try_check(c, k->args[2u], st) == NULL &&
      try_infer(c, k->args[3u], &at) != NULL && val_is(at, OP_SUM))
    return elim_count(c, st, want, 2u, "");
  s = check(c, k->args[want + 1u], st);
  if (s == NULL)
    return NULL;
  for (i = 0; i < want && cores[i] != NULL; i++)
    cores[i + 1u] = check(c, k->args[i + 1u], elim_case(c, pv, st, i));
  if (cores[want] == NULL)
    return NULL;
  cores[want + 1u] = s;
  k->type = apply_value(c->m, pv, here(c, s));
  k->used = want + 2u;
  return core_op(c, OP_ELIM, want, 0, cores, want + 2u);
}

static const Core *rule_pure(Call *k) {
  Carrier carrier = CARRIER_OPTION;
  const Value *a = NULL;
  if (!carrier_of(k->hint, &carrier, &a))
    return need_type(k, "Option A, List A or Sum E A");
  k->type = k->hint;
  return op3(k->c, OP_PURE, carrier, 1, check(k->c, k->args[0], a), NULL, NULL);
}

/* map f m */
static const Core *rule_map(Call *k) {
  Checker *c = k->c;
  Carrier carrier = CARRIER_OPTION;
  Carrier hint_carrier = CARRIER_OPTION;
  const Value *mt = NULL;
  const Value *a = NULL;
  const Value *b = NULL;
  const Value *hint_elem = NULL;
  const Core *x = carried_arg(k, k->args[1], k->args[0], &mt);
  const Core *f;
  if (x == NULL)
    return NULL;
  if (!carrier_of(mt, &carrier, &a))
    return not_carrier(k, mt);
  f = fn_into(c, k->args[0], a, carrier_of(k->hint, &hint_carrier, &hint_elem) ? hint_elem : NULL, &b);
  k->type = carried(c, mt, b);
  return op3(c, OP_MAP, carrier, 2, f, x, NULL);
}

/* bind m f */
static const Core *rule_bind(Call *k) {
  Checker *c = k->c;
  Carrier carrier = CARRIER_OPTION;
  Carrier result_carrier = CARRIER_OPTION;
  const Value *mt = NULL;
  const Value *a = NULL;
  const Value *b = NULL;
  const Value *res = NULL;
  const Core *x = carried_arg(k, k->args[0], k->args[1], &mt);
  const Core *f;
  if (x == NULL)
    return NULL;
  if (!carrier_of(mt, &carrier, &a))
    return not_carrier(k, mt);
  f = fn_into(c, k->args[1], a, k->hint, &res);
  if (f == NULL)
    return NULL;
  if (!carrier_of(res, &result_carrier, &b) || result_carrier != carrier)
    return nul(FAIL(c, "TYPE_MISMATCH", "bind needs a function into the carrier of %s, found one into %s", show(c, mt), show(c, res)));
  if (carrier == CARRIER_SUM && !conv_values(c->m, c->level, res->args[0], mt->args[0]))
    return nul(FAIL(c, "TYPE_MISMATCH", "bind must preserve the Sum error type %s, found %s", show(c, mt->args[0]), show(c, res->args[0])));
  k->type = res;
  return op3(c, OP_BIND, carrier, 2, x, f, NULL);
}

/* filter p m */
static const Core *rule_filter(Call *k) {
  Checker *c = k->c;
  Carrier carrier = CARRIER_OPTION;
  const Value *mt = NULL;
  const Value *a = NULL;
  const Core *x = carried_arg(k, k->args[1], k->args[0], &mt);
  const Core *p;
  if (x == NULL)
    return NULL;
  if (!carrier_of(mt, &carrier, &a) || carrier == CARRIER_SUM)
    return nul(FAIL(c, "TYPE_MISMATCH", "filter needs a value of type Option A or List A, found a term of type %s", show(c, mt)));
  p = check(c, k->args[0], val_arrow(c->m, a, flag_type(c)));
  k->type = mt;
  return op3(c, OP_FILTER, carrier, 2, p, x, NULL);
}

/* fold step z n (Nat) or fold f z xs (List A). */
static const Core *fold_simple(Call *k, const Core *s, const Value *st) {
  Checker *c = k->c;
  const Value *res = k->hint;
  const Core *z = res != NULL ? check(c, k->args[1], res) : infer(c, k->args[1], &res);
  int list = val_is(st, OP_LIST);
  const Value *step = list ? val_arrow(c->m, st->args[0], val_arrow(c->m, res, res)) : val_arrow(c->m, res, res);
  const Core *f = z == NULL ? NULL : check(c, k->args[0], step);
  k->used = 3u;
  k->type = res;
  return op3(c, list ? OP_FOLD_LIST : OP_FOLD_NAT, 0, 3, f, z, s);
}

/* The type of the fold case of CTOR: one argument for each field (a
   recursive field arrives folded, so its type is RES), then RES. */
static const Value *case_type(Checker *c, const CtorInfo *ctor, const Env *env, const Value *res) {
  const Value *t = res;
  uint32_t i = ctor->field_count;
  while (i > 0u && t != NULL) {
    const FieldInfo *field = &ctor->fields[--i];
    t = val_arrow(c->m, field->recursive ? res : eval_core(c->m, env, field->type), t);
  }
  return t;
}

/* fold case... x over a domain family: one case for each constructor. */
static const Core *fold_family(Call *k, const Core *s, const Value *st) {
  Checker *c = k->c;
  Machine *m = c->m;
  const FamilyInfo *f = &m->families[st->inst];
  const Env *env = env_of(c, st->args, st->argc);
  const Value *res = k->hint;
  const Core **cores = arena_alloc(m->arena, ((size_t)f->ctor_count + 2u) * sizeof *cores);
  uint32_t j;
  if (cores == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  if (res == NULL && m->ctors[f->first_ctor].field_count == 0u)
    cores[0] = infer(c, k->args[0], &res);
  if (res == NULL)
    return nul(FAIL(c, "TYPE_INFER", "fold over %s needs a declared result type here", f->name));
  for (j = 0; j < f->ctor_count; j++) {
    cores[j] = cores[j] != NULL ? cores[j] : check(c, k->args[j], case_type(c, &m->ctors[f->first_ctor + j], env, res));
    if (cores[j] == NULL)
      return NULL;
  }
  cores[f->ctor_count] = s;
  k->used = f->ctor_count + 1u;
  k->type = res;
  return core_op(c, OP_FOLD_FAMILY, st->inst, 0, cores, f->ctor_count + 1u);
}

static int simple_scrutinee(const Value *t) {
  return val_is(t, OP_NAT) || val_is(t, OP_LIST);
}

/* fold takes its scrutinee last, so the scrutinee type sets the arity. */
static const Core *rule_fold(Call *k) {
  Checker *c = k->c;
  const Value *st = NULL;
  const Core *s = try_infer(c, k->args[k->argc - 1u], &st);
  uint32_t fam = val_is(st, OP_FAMILY) ? st->inst : NO_FAMILY;
  if (s != NULL && fam != NO_FAMILY && c->m->families[fam].ctor_count + 1u == k->argc) {
    k->hint = k->outer;
    return fold_family(k, s, st);
  }
  if (s != NULL && k->argc == 3u && simple_scrutinee(st)) {
    k->hint = k->outer;
    return fold_simple(k, s, st);
  }
  s = k->argc > 3u ? try_infer(c, k->args[2], &st) : NULL;
  if (s != NULL && simple_scrutinee(st)) {
    k->hint = NULL;
    return fold_simple(k, s, st);
  }
  s = infer(c, k->args[k->argc - 1u], &st);
  return s == NULL ? NULL : nul(FAIL(c, "TYPE_MISMATCH", "fold needs a last argument of type Nat, List A or a domain family, and one case for each constructor; found %u arguments and a last argument of type %s", k->argc, show(c, st)));
}

/* unfold g limit seed, with g : S -> Option (Prod A S). */
static const Core *rule_unfold(Call *k) {
  Checker *c = k->c;
  const Value *st = NULL;
  const Value *a;
  const Core *seed;
  const Core *limit;
  const Core *g;
  if (!val_is(k->hint, OP_LIST))
    return need_type(k, "List A");
  a = k->hint->args[0];
  seed = infer(c, k->args[2], &st);
  limit = seed == NULL ? NULL : check(c, k->args[1], nat_type(c));
  g = limit == NULL ? NULL : check(c, k->args[0], val_arrow(c->m, st, tyop(c, OP_OPTION, 1, tyop(c, OP_PROD, 2, a, st, NULL), NULL, NULL)));
  k->type = k->hint;
  return op3(c, OP_UNFOLD, 0, 3, g, limit, seed);
}

static const Core *rule_symm(Call *k) {
  const Value *et = NULL;
  const Core *e = infer_eq(k, 0, &et);
  if (e == NULL)
    return NULL;
  k->type = tyop(k->c, OP_EQ, 3, et->args[0], et->args[2], et->args[1]);
  return op3(k->c, OP_SYMM, 0, 1, e, NULL, NULL);
}

static const Core *rule_trans(Call *k) {
  Checker *c = k->c;
  const Value *t1 = NULL;
  const Value *t2 = NULL;
  const Core *e1 = infer_eq(k, 0, &t1);
  const Core *e2 = e1 == NULL ? NULL : infer_eq(k, 1, &t2);
  if (e2 == NULL)
    return NULL;
  if (!conv_values(c->m, c->level, t1->args[0], t2->args[0]) || !conv_values(c->m, c->level, t1->args[2], t2->args[1]))
    return nul(FAIL(c, "TYPE_MISMATCH", "trans needs the right side of the first proof, %s, to equal the left side of the second, %s", show(c, t1->args[2]), show(c, t2->args[1])));
  k->type = tyop(c, OP_EQ, 3, t1->args[0], t1->args[1], t2->args[2]);
  return op3(c, OP_TRANS, 0, 2, e1, e2, NULL);
}

/* cong f e */
static const Core *rule_cong(Call *k) {
  Checker *c = k->c;
  const Value *et = NULL;
  const Value *bt = NULL;
  const Value *fv;
  const Value *hint_type = val_is(k->hint, OP_EQ) ? k->hint->args[0] : NULL;
  const Core *e = infer_eq(k, 1, &et);
  const Core *f = e == NULL ? NULL : fn_into(c, k->args[0], et->args[0], hint_type, &bt);
  if (f == NULL)
    return NULL;
  fv = here(c, f);
  k->type = tyop(c, OP_EQ, 3, bt, apply_value(c->m, fv, et->args[1]), apply_value(c->m, fv, et->args[2]));
  return op3(c, OP_CONG, 0, 2, f, e, NULL);
}

/* transport P e u */
static const Core *rule_transport(Call *k) {
  Checker *c = k->c;
  const Value *et = NULL;
  const Value *pt = NULL;
  const Value *cod;
  const Value *pv;
  const Core *e = infer_eq(k, 1, &et);
  const Core *p = e == NULL ? NULL : infer(c, k->args[0], &pt);
  const Core *u;
  if (p == NULL)
    return NULL;
  cod = pt != NULL && pt->kind == VAL_PI ? closure_apply(c->m, pt, val_var(c->m, c->level)) : NULL;
  if (cod == NULL || cod->kind != VAL_UNIV || !conv_values(c->m, c->level, pt->dom, et->args[0]))
    return nul(FAIL(c, "TYPE_MISMATCH", "transport needs a family of types over %s, found a term of type %s", show(c, et->args[0]), show(c, pt)));
  pv = here(c, p);
  u = check(c, k->args[2], apply_value(c->m, pv, et->args[1]));
  k->type = apply_value(c->m, pv, et->args[2]);
  return op3(c, OP_TRANSPORT, 0, 3, p, e, u);
}

static const Core *rule_nat2(Call *k) {
  Checker *c = k->c;
  const Core *x = check(c, k->args[0], nat_type(c));
  const Core *y = x == NULL ? NULL : check(c, k->args[1], nat_type(c));
  k->type = tyop(c, k->b->result, 0, NULL, NULL, NULL);
  return op3(c, k->b->op, 0, 2, x, y, NULL);
}

/* ecAdd and ecMul (U6), zkKey, zkHpAt, zkSignAt and zkVerifyAt (U7;
   restrict-lang rule_fixed, S2 R17 and S8 B2a) and g1Of, g1X, g1Y and g1Gen
   (S2 U3): fixed signatures over U256, Nat, the base type G1, a ring List
   G1 and a word list List U256. The result type is the res column. */
static const Core *rule_fixed(Call *k) {
  enum { SHAPE_U256, SHAPE_G1, SHAPE_NAT, SHAPE_RING, SHAPE_WORDS, SHAPE_OPT_G1, SHAPE_OPT_WORDS, SHAPE_FLAG, SHAPE_COUNT };
  enum { ROW_COUNT = 10 };
  static const struct {
    Op op;
    unsigned char arg[4];
    unsigned char res;
  } ROWS[ROW_COUNT] = {
    {OP_EC_ADD, {SHAPE_G1, SHAPE_G1, SHAPE_U256, SHAPE_U256}, SHAPE_G1},
    {OP_EC_MUL, {SHAPE_G1, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_G1},
    {OP_ZK_KEY, {SHAPE_NAT, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_U256},
    {OP_ZK_HP_AT, {SHAPE_G1, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_G1},
    {OP_ZK_SIGN_AT, {SHAPE_RING, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_OPT_WORDS},
    {OP_ZK_VERIFY_AT, {SHAPE_RING, SHAPE_U256, SHAPE_U256, SHAPE_WORDS}, SHAPE_FLAG},
    {OP_G1_OF, {SHAPE_U256, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_OPT_G1},
    {OP_G1_X, {SHAPE_G1, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_U256},
    {OP_G1_Y, {SHAPE_G1, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_U256},
    {OP_G1_GEN, {SHAPE_U256, SHAPE_U256, SHAPE_U256, SHAPE_U256}, SHAPE_G1},
  };
  Checker *c = k->c;
  const Value *u = tyop(c, OP_U256, 0, NULL, NULL, NULL);
  const Value *g1 = tyop(c, OP_G1, 0, NULL, NULL, NULL);
  const Value *words = tyop(c, OP_LIST, 1, u, NULL, NULL);
  const Value *shape[SHAPE_COUNT] = {u, g1, nat_type(c), tyop(c, OP_LIST, 1, g1, NULL, NULL), words,
                                     tyop(c, OP_OPTION, 1, g1, NULL, NULL), tyop(c, OP_OPTION, 1, words, NULL, NULL),
                                     tyop(c, OP_FLAG, 0, NULL, NULL, NULL)};
  const Core *args[4] = {NULL, NULL, NULL, NULL};
  uint32_t row = 0;
  while (row < ROW_COUNT && ROWS[row].op != k->b->op)
    row++;
  if (row == ROW_COUNT || k->b->arity > 4u)
    return NULL;
  for (uint32_t i = 0; i < k->b->arity; i++) {
    args[i] = check(c, k->args[i], shape[ROWS[row].arg[i]]);
    if (args[i] == NULL)
      return NULL;
  }
  k->type = shape[ROWS[row].res];
  return core_op(c, k->b->op, 0, 0, args, k->b->arity);
}

/* u256Add, addrEq, toU256 and the like: each argument has the type former
   ARG (restrict-lang rule_prim). */
static const Core *rule_prim(Call *k, Op arg) {
  Checker *c = k->c;
  const Value *t = tyop(c, arg, 0, NULL, NULL, NULL);
  const Core *x = check(c, k->args[0], t);
  const Core *y = x == NULL || k->b->arity < 2u ? NULL : check(c, k->args[1], t);
  k->type = tyop(c, k->b->result, 0, NULL, NULL, NULL);
  return k->b->arity < 2u ? op3(c, k->b->op, 0, 1, x, NULL, NULL) : op3(c, k->b->op, 0, 2, x, y, NULL);
}

/* flagIf b yes no */
static const Core *rule_flag_if(Call *k) {
  Checker *c = k->c;
  const Value *res = k->hint;
  const Core *b = check(c, k->args[0], flag_type(c));
  const Core *yes = b == NULL ? NULL : (res != NULL ? check(c, k->args[1], res) : infer(c, k->args[1], &res));
  const Core *no = yes == NULL ? NULL : check(c, k->args[2], res);
  k->type = res;
  return op3(c, OP_FLAG_IF, 0, 3, b, yes, no);
}

static int kmap_word(const Value *t, int flag_ok) {
  return val_is(t, OP_NAT) || val_is(t, OP_U256) || val_is(t, OP_ADDR) || (flag_ok && val_is(t, OP_FLAG));
}

/* Map K V (slice K4a0): K is Nat, U256 or Addr. V is Nat, Flag, U256 or Addr. */
static const Core *rule_kmap(Call *k) {
  const Core *t = rule_type2(k);
  const Value *v = here(k->c, t);
  if (v == NULL)
    return NULL;
  if (!kmap_word(v->args[0], 0))
    return nul(FAIL(k->c, "REFUSE_MAP", "the key type of a Map must be Nat, U256 or Addr, found %s", show(k->c, v->args[0])));
  if (!kmap_word(v->args[1], 1))
    return nul(FAIL(k->c, "REFUSE_MAP", "the value type of a Map must be Nat, Flag, U256 or Addr, found %s", show(k->c, v->args[1])));
  return t;
}

/* mapGet m k and mapSet m k v (slice K4a0). The core puts V first, so the
   evaluator can make the zero value of V. */
static const Core *kmap_access(Call *k, int set) {
  Checker *c = k->c;
  const Value *t = set && val_is(k->hint, OP_KMAP) ? k->hint : NULL;
  const Core *map = t != NULL ? check(c, k->args[0], t) : infer(c, k->args[0], &t);
  const Core *key;
  const Core *args[4];
  uint32_t ksort;
  if (map == NULL)
    return NULL;
  if (!val_is(t, OP_KMAP))
    return nul(FAIL(c, "TYPE_MISMATCH", "%s needs a Map K V, found %s", k->b->name, show(c, t)));
  key = check(c, k->args[1], t->args[0]);
  ksort = val_is(t->args[0], OP_U256) || val_is(t->args[0], OP_ADDR) ? KMAP_KEY_WORD : KMAP_KEY_SCALAR;
  args[0] = op3(c, t->args[1]->op, 0, 0, NULL, NULL, NULL);
  args[1] = map;
  args[2] = key;
  args[3] = set && key != NULL ? check(c, k->args[2], t->args[1]) : NULL;
  k->type = set ? t : t->args[1];
  return core_op(c, k->b->op, ksort, 0, args, set ? 4u : 3u);
}

/* S5 U3b: a governance reader needs a constitution. resolve_head and rule_gov
   both refuse with this one diagnostic. */
static int gov_refuse(Checker *c, const char *name) {
  return FAIL(c, "REFUSE_GOV", "%s requires a constitution; add a constitution declaration", name);
}

/* S5 U3b (Q-S5-3 (a)): govEpoch : Nat, govRuleset : Nat, govParam : Nat -> U256. */
static const Core *rule_gov(Call *k) {
  Checker *c = k->c;
  if (!c->m->gov.governed)
    return nul(gov_refuse(c, k->b->name));
  k->type = tyop(c, k->b->result, 0, NULL, NULL, NULL);
  if (k->b->arity == 0u)
    return op3(c, k->b->op, 0, 0, NULL, NULL, NULL);
  const Core *idx = check(c, k->args[0], nat_type(c));
  return op3(c, k->b->op, 0, 1, idx, NULL, NULL);
}

static const Core *rule(Call *k) {
  switch (k->b->rule) {
  case RULE_TYPE0:
    k->type = val_univ(k->c->m, 0);
    return op3(k->c, k->b->op, 0, 0, NULL, NULL, NULL);
  case RULE_VALUE0:
    k->type = tyop(k->c, k->b->result, 0, NULL, NULL, NULL);
    return op3(k->c, k->b->op, 0, 0, NULL, NULL, NULL);
  case RULE_TYPE1:
    return rule_type1(k);
  case RULE_TYPE2:
    return rule_type2(k);
  case RULE_EQ:
    return rule_eq(k);
  case RULE_PAIR:
    return rule_pair(k);
  case RULE_INJ:
    return rule_inj(k);
  case RULE_EMPTY:
    return rule_empty(k);
  case RULE_SOME:
    return rule_some(k);
  case RULE_CONS:
    return rule_cons(k);
  case RULE_PACK:
    return rule_pack(k);
  case RULE_REFL:
    return rule_refl(k);
  case RULE_PART:
    return rule_part(k);
  case RULE_SIGMA_PART:
    return rule_sigma_part(k);
  case RULE_EITHER:
    return rule_either(k);
  case RULE_OPTION:
    return rule_option(k);
  case RULE_ELIM:
    return rule_elim(k);
  case RULE_PURE:
    return rule_pure(k);
  case RULE_MAP:
    return rule_map(k);
  case RULE_BIND:
    return rule_bind(k);
  case RULE_FILTER:
    return rule_filter(k);
  case RULE_FOLD:
    return rule_fold(k);
  case RULE_UNFOLD:
    return rule_unfold(k);
  case RULE_SYMM:
    return rule_symm(k);
  case RULE_TRANS:
    return rule_trans(k);
  case RULE_CONG:
    return rule_cong(k);
  case RULE_TRANSPORT:
    return rule_transport(k);
  case RULE_NAT2:
    return rule_nat2(k);
  case RULE_TO_U256:
    return rule_prim(k, OP_NAT);
  case RULE_U256_2:
    return rule_prim(k, OP_U256);
  case RULE_FIXED:
    return rule_fixed(k);
  case RULE_ADDR2:
    return rule_prim(k, OP_ADDR);
  case RULE_FLAG_IF:
    return rule_flag_if(k);
  case RULE_KMAP:
    return rule_kmap(k);
  case RULE_KMAP_GET:
    return kmap_access(k, 0);
  case RULE_KMAP_SET:
    return kmap_access(k, 1);
  case RULE_CODE:
    return rule_code(k);
  case RULE_ENTRY:
    return rule_entry(k);
  case RULE_GOV:
    return rule_gov(k);
  }
  return NULL;
}

/* Checks the family parameters ARGS. VALS gets their values. */
static int check_params(Checker *c, const FamilyInfo *f, const Term *const *args, const Core **cores, const Value **vals) {
  uint32_t i;
  for (i = 0; i < f->param_count; i++) {
    cores[i] = check(c, args[i], eval_core(c->m, env_of(c, vals, i), f->param_types[i]));
    vals[i] = here(c, cores[i]);
    if (vals[i] == NULL)
      return 0;
  }
  return 1;
}

static const Core *family_app(Call *k, uint32_t fam) {
  Checker *c = k->c;
  const FamilyInfo *f = &c->m->families[fam];
  const Core **cores = arena_alloc(c->m->arena, ((size_t)f->param_count + 1u) * sizeof *cores);
  const Value **vals = arena_alloc(c->m->arena, ((size_t)f->param_count + 1u) * sizeof *vals);
  if (cores == NULL || vals == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  if (!check_params(c, f, k->args, cores, vals))
    return NULL;
  k->type = val_univ(c->m, f->universe);
  return core_op(c, OP_FAMILY, fam, 0, cores, f->param_count);
}

/* A constructor takes the family parameters (the indices), then its fields. */
static const Core *ctor_app(Call *k, uint32_t ctor) {
  Checker *c = k->c;
  const CtorInfo *ci = &c->m->ctors[ctor];
  const FamilyInfo *f = &c->m->families[ci->family];
  uint32_t p = f->param_count;
  uint32_t n = p + ci->field_count;
  const Core **cores = arena_alloc(c->m->arena, ((size_t)n + 1u) * sizeof *cores);
  const Value **vals = arena_alloc(c->m->arena, ((size_t)p + 1u) * sizeof *vals);
  const Env *env;
  uint32_t j;
  if (cores == NULL || vals == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  if (!check_params(c, f, k->args, cores, vals))
    return NULL;
  env = env_of(c, vals, p);
  for (j = 0; j < ci->field_count; j++) {
    cores[p + j] = check(c, k->args[p + j], eval_core(c->m, env, ci->fields[j].type));
    if (cores[p + j] == NULL)
      return NULL;
  }
  k->type = val_op(c->m, VAL_OP, OP_FAMILY, ci->family, 0, vals, p);
  return core_op(c, OP_CTOR, ctor, 0, cores, n);
}

/* A field of a one-constructor family is a projection. */
static const Core *proj_app(Call *k, uint32_t ctor, uint32_t field) {
  Checker *c = k->c;
  const CtorInfo *ci = &c->m->ctors[ctor];
  const Value *xt = NULL;
  const Core *x = infer(c, k->args[0], &xt);
  if (x == NULL)
    return NULL;
  if (!val_is(xt, OP_FAMILY) || xt->inst != ci->family)
    return nul(FAIL(c, "TYPE_MISMATCH", "%s needs a value of the family %s, found a term of type %s", ci->fields[field].name, c->m->families[ci->family].name, show(c, xt)));
  k->type = eval_core(c->m, env_of(c, xt->args, xt->argc), ci->fields[field].type);
  return core_op(c, OP_PROJ, ctor, field, &x, 1);
}

static int find_known(Checker *c, const char *name, Head *h) {
  const Machine *m = c->m;
  uint32_t i;
  uint32_t j;
  for (i = 0; i < m->family_count; i++) {
    if (strcmp(m->families[i].name, name) == 0) {
      h->kind = HEAD_FAMILY;
      h->index = i;
      c->self_uses += i == c->self;
      return 1;
    }
  }
  for (i = 0; i < m->ctor_count; i++) {
    if (strcmp(m->ctors[i].name, name) == 0) {
      h->kind = HEAD_CTOR;
      h->index = i;
      return 1;
    }
  }
  for (i = 0; i < m->ctor_count; i++) {
    for (j = 0; m->families[m->ctors[i].family].ctor_count == 1u && j < m->ctors[i].field_count; j++) {
      if (strcmp(m->ctors[i].fields[j].name, name) == 0) {
        h->kind = HEAD_PROJ;
        h->index = i;
        h->field = j;
        return 1;
      }
    }
  }
  for (i = 0; i < BUILTIN_COUNT; i++) {
    if (strcmp(BUILTINS[i].name, name) == 0) {
      h->kind = HEAD_BUILTIN;
      h->builtin = &BUILTINS[i];
      return 1;
    }
  }
  return 0;
}

/* An unknown name. When it names this declaration or a later one, the use
   is recursion (rule R3). */
static int unknown_name(Checker *c, const char *name) {
  size_t i;
  for (i = c->decl_index; i < c->decls->count; i++) {
    if (strcmp(c->decls->items[i].name, name) == 0)
      return FAIL(c, "REFUSE_REC", "%s is this definition or a later one; a definition can use only earlier ones (rule R3)", name);
  }
  return FAIL(c, "NAME_UNKNOWN", "unknown name %s", name);
}

/* Name resolution order: locals (the innermost first), definitions,
   families, constructors, projections, core names. */
static int resolve_head(Checker *c, const Term *head, Head *h) {
  memset(h, 0, sizeof *h);
  h->kind = HEAD_TERM;
  if (head->kind != TERM_VAR || find_local(c, head->name) != NULL || find_def(c->m, head->name) != NO_DEF)
    return 1;
  if (!find_known(c, head->name, h))
    return unknown_name(c, head->name);
  if (h->kind == HEAD_BUILTIN && h->builtin->rule == RULE_GOV && !c->m->gov.governed)
    return gov_refuse(c, h->builtin->name);
  return 1;
}

static uint32_t known_arity(const Checker *c, const Head *h) {
  const CtorInfo *ci = h->kind == HEAD_CTOR ? &c->m->ctors[h->index] : NULL;
  switch (h->kind) {
  case HEAD_TERM:
    return 0u;
  case HEAD_FAMILY:
    return c->m->families[h->index].param_count;
  case HEAD_CTOR:
    return ci == NULL ? 0u : c->m->families[ci->family].param_count + ci->field_count;
  case HEAD_PROJ:
    return 1u;
  case HEAD_BUILTIN:
    return h->builtin->arity;
  }
  return 0u;
}

static const char *known_name(const Checker *c, const Head *h) {
  switch (h->kind) {
  case HEAD_TERM:
    return "?";
  case HEAD_FAMILY:
    return c->m->families[h->index].name;
  case HEAD_CTOR:
    return c->m->ctors[h->index].name;
  case HEAD_PROJ:
    return c->m->ctors[h->index].fields[h->field].name;
  case HEAD_BUILTIN:
    return h->builtin->name;
  }
  return "?";
}

static const Core *known_core(Call *k, const Head *h) {
  switch (h->kind) {
  case HEAD_TERM:
    return nul(FAIL(k->c, "INTERNAL", "a plain term reached the core name rules"));
  case HEAD_FAMILY:
    return family_app(k, h->index);
  case HEAD_CTOR:
    return ctor_app(k, h->index);
  case HEAD_PROJ:
    return proj_app(k, h->index, h->field);
  case HEAD_BUILTIN:
    return rule(k);
  }
  return NULL;
}

/* An under-applied core name checked against a function type: WHOLE becomes
   `fun x => WHOLE x`, with a name that the lexer cannot make. */
static const Core *eta(Checker *c, const Term *whole, const Value *hint, const Value **type) {
  char *name = arena_alloc(c->m->arena, 24);
  Term *x = arena_alloc(c->m->arena, sizeof *x);
  Term *app = arena_alloc(c->m->arena, sizeof *app);
  Term *lam = arena_alloc(c->m->arena, sizeof *lam);
  if (name == NULL || x == NULL || app == NULL || lam == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  c->eta_count++;
  snprintf(name, 24, "%%eta%u", c->eta_count);
  x->kind = TERM_VAR;
  x->name = name;
  app->kind = TERM_APP;
  app->left = whole;
  app->right = x;
  lam->kind = TERM_LAM;
  lam->name = name;
  lam->right = app;
  return check_lam(c, lam, hint, type);
}

/* Applies K of type TY to ARGS, one by one. */
static const Core *apply_rest(Checker *c, const Core *k, const Value *ty, const Term *const *args, uint32_t argc, const Value *hint, const Value **type) {
  uint32_t i;
  for (i = 0; i < argc && k != NULL; i++) {
    const Core *a;
    if (ty == NULL || ty->kind != VAL_PI)
      return nul(FAIL(c, "TYPE_NOT_FUNCTION", "a term of type %s is applied to an argument", show(c, ty)));
    a = check(c, args[i], ty->dom);
    ty = closure_apply(c->m, ty, here(c, a));
    k = core_app(c, k, a);
  }
  *type = ty;
  return finish(c, k, hint, type);
}

static const Core *var_core(Checker *c, const char *name, const Value **type) {
  const Scope *s = find_local(c, name);
  uint32_t d = find_def(c->m, name);
  if (s != NULL) {
    *type = s->type;
    return core_index(c, CORE_VAR, c->level - 1u - s->level);
  }
  if (d != NO_DEF) {
    *type = c->m->defs[d].type;
    return core_index(c, CORE_GLOBAL, d);
  }
  return nul(FAIL(c, "NAME_UNKNOWN", "unknown name %s", name));
}

static const Core *apply_term(Checker *c, const Term *head, const Term *const *args, uint32_t argc, const Value *hint, const Value **type) {
  const Value *ty = NULL;
  const Core *k = head->kind == TERM_VAR ? var_core(c, head->name, &ty) : infer(c, head, &ty);
  return apply_rest(c, k, ty, args, argc, hint, type);
}

static const Core *apply_known(Checker *c, const Term *whole, const Head *h, const Term *const *args, uint32_t argc, const Value *hint, const Value **type) {
  uint32_t arity = known_arity(c, h);
  Call k;
  const Core *core;
  /* bylaw-lang S1 U4a (restrict-lang S4): elim on Sum takes 4 arguments
     and on Unit 3; under a Pi hint the motive fixes the count before eta. */
  if (h->kind == HEAD_BUILTIN && h->builtin->rule == RULE_ELIM && argc >= 3u &&
      hint != NULL && hint->kind == VAL_PI) {
    const Value *pt = NULL;
    const Value *dom = NULL;
    uint32_t d = 0;
    if (try_infer(c, args[0], &pt) != NULL) {
      Diag saved = *c->m->diag;
      dom = motive_domain(c, pt, &d);
      *c->m->diag = saved;
    }
    if (dom == NULL)
      dom = elim_domain(c, args, argc);
    /* A bare motive can acquire its domain from the scrutinee after eta. */
    if (dom == NULL)
      return eta(c, whole, hint, type);
    if (val_is(dom, OP_SUM))
      arity = 4u;
  }
  if (argc < arity && hint != NULL && hint->kind == VAL_PI)
    return eta(c, whole, hint, type);
  if (argc < arity)
    return nul(FAIL(c, "TYPE_ARITY", "%s needs %u arguments, found %u", known_name(c, h), arity, argc));
  memset(&k, 0, sizeof k);
  k.c = c;
  k.b = h->builtin;
  k.args = args;
  k.argc = argc;
  k.hint = argc == arity ? hint : NULL;
  k.outer = hint;
  k.used = arity;
  core = known_core(&k, h);
  return apply_rest(c, core, k.type, args + k.used, argc - k.used, hint, type);
}

static const Core *elab_spine(Checker *c, const Term *t, const Value *hint, const Value **type) {
  const Term **args;
  const Term *head = t;
  uint32_t argc = 0;
  uint32_t i;
  Head h;
  while (head->kind == TERM_APP) {
    argc++;
    head = head->left;
  }
  if (argc > SPINE_MAX)
    return nul(FAIL(c, "TYPE_ARITY", "an application has more than %u arguments", SPINE_MAX));
  args = arena_alloc(c->m->arena, ((size_t)argc + 1u) * sizeof *args);
  if (args == NULL)
    return nul(FAIL(c, "OOM", "out of memory"));
  for (head = t, i = argc; head->kind == TERM_APP; head = head->left)
    args[--i] = head->right;
  if (!resolve_head(c, head, &h))
    return NULL;
  return h.kind == HEAD_TERM ? apply_term(c, head, args, argc, hint, type) : apply_known(c, t, &h, args, argc, hint, type);
}

static const Core *check_annotation(Checker *c, const Term *ann, const Value *dom) {
  uint64_t level = 0;
  const Core *type = check_type(c, ann, &level);
  const Value *v = here(c, type);
  if (v == NULL)
    return NULL;
  if (!conv_values(c->m, c->level, v, dom))
    return nul(FAIL(c, "TYPE_MISMATCH", "the binder type %s differs from the expected type %s", show(c, v), show(c, dom)));
  return type;
}

static const Core *check_lam(Checker *c, const Term *t, const Value *hint, const Value **type) {
  const Core *ann = NULL;
  const Core *body;
  if (hint->kind != VAL_PI)
    return nul(FAIL(c, "TYPE_MISMATCH", "a function is not a term of type %s", show(c, hint)));
  if (t->left != NULL) {
    ann = check_annotation(c, t->left, hint->dom);
    if (ann == NULL)
      return NULL;
  }
  if (!push(c, t->name, hint->dom))
    return NULL;
  body = check(c, t->right, closure_apply(c->m, hint, c->env->value));
  pop(c);
  *type = hint;
  return core_bind(c, CORE_LAM, t->name, ann, body);
}

static const Core *infer_lam(Checker *c, const Term *t, const Value **type) {
  uint64_t level = 0;
  const Core *ann;
  const Value *dom;
  const Value *bt = NULL;
  const Core *body;
  const Core *quoted;
  if (t->left == NULL)
    return nul(FAIL(c, "TYPE_INFER", "fun %s => ... needs a binder type here", t->name));
  ann = check_type(c, t->left, &level);
  dom = here(c, ann);
  if (!push(c, t->name, dom))
    return NULL;
  body = infer(c, t->right, &bt);
  quoted = body == NULL ? NULL : quote_value(c->m, c->level, bt);
  pop(c);
  *type = val_closure(c->m, VAL_PI, t->name, dom, c->env, quoted);
  return core_bind(c, CORE_LAM, t->name, ann, body);
}

/* (x : A) -> B and Sigma (x : A) B. */
static const Core *elab_binder(Checker *c, const Term *t, CoreKind kind, const Value *hint, const Value **type) {
  uint64_t la = 0;
  uint64_t lb = 0;
  const Core *a = check_type(c, t->left, &la);
  const Core *b;
  if (a == NULL || !push(c, t->name, here(c, a)))
    return NULL;
  b = check_type(c, t->right, &lb);
  pop(c);
  *type = val_univ(c->m, la > lb ? la : lb);
  return finish(c, core_bind(c, kind, t->name, a, b), hint, type);
}

static const Core *elab_inner(Checker *c, const Term *t, const Value *hint, const Value **type) {
  switch (t->kind) {
  case TERM_VAR:
  case TERM_APP:
    return elab_spine(c, t, hint, type);
  case TERM_NAT:
    *type = nat_type(c);
    return finish(c, core_leaf(c, CORE_NAT, t->nat), hint, type);
  case TERM_WORD:
    *type = tyop(c, t->nat == WORD_ADDR ? OP_ADDR : OP_U256, 0, NULL, NULL, NULL);
    return finish(c, core_word(c, t->nat, t->word), hint, type);
  case TERM_LAM:
    return hint != NULL ? check_lam(c, t, hint, type) : infer_lam(c, t, type);
  case TERM_PI:
    return elab_binder(c, t, CORE_PI, hint, type);
  case TERM_SIGMA:
    return elab_binder(c, t, CORE_SIGMA, hint, type);
  case TERM_UNIV:
    if (t->nat >= UNIVERSE_MAX)
      return nul(FAIL(c, "TYPE_UNIVERSE", "Type %llu is above the largest universe Type %u", (unsigned long long)t->nat, UNIVERSE_MAX - 1u));
    *type = val_univ(c->m, t->nat + 1u);
    return finish(c, core_leaf(c, CORE_UNIV, t->nat), hint, type);
  }
  return NULL;
}

static const Core *elab(Checker *c, const Term *t, const Value *hint, const Value **type) {
  const Core *k;
  if (c->depth >= CHECK_DEPTH_LIMIT)
    return nul(FAIL(c, "CHECK_DEPTH", "the term is nested deeper than %u levels", CHECK_DEPTH_LIMIT));
  c->depth++;
  k = elab_inner(c, t, hint, type);
  c->depth--;
  return k;
}

/* NULL when NAME is free, else the reason it is taken (rule R4). */
static const char *name_owner(const Checker *c, const char *name) {
  const Machine *m = c->m;
  uint32_t i;
  uint32_t j;
  for (i = 0; i < sizeof RESERVED / sizeof RESERVED[0]; i++) {
    if (strcmp(RESERVED[i], name) == 0)
      return "a reserved name";
  }
  for (i = 0; i < BUILTIN_COUNT; i++) {
    if (BUILTINS[i].rule == RULE_GOV && !m->gov.governed)
      continue;
    if (strcmp(BUILTINS[i].name, name) == 0)
      return "a core name";
  }
  for (i = 0; i < m->family_count; i++) {
    if (strcmp(m->families[i].name, name) == 0)
      return "a domain family";
  }
  for (i = 0; i < m->ctor_count; i++) {
    for (j = 0; j < m->ctors[i].field_count; j++) {
      if (strcmp(m->ctors[i].fields[j].name, name) == 0)
        return m->ctors[i].is_event ? "an event field" : "a domain field";
    }
    if (strcmp(m->ctors[i].name, name) == 0)
      return m->ctors[i].is_event ? "an event" : "a domain constructor";
  }
  i = find_def(m, name);
  if (i == NO_DEF)
    return NULL;
  return m->defs[i].origin == ORIGIN_DOMAIN ? "a domain definition" : "already defined";
}

static int name_free(Checker *c, const char *name) {
  const char *why = name_owner(c, name);
  return why == NULL ? 1 : FAIL(c, "REFUSE_NAME", "%s is %s (rule R4)", name, why);
}

/* A recursive field must be the whole field type, in a family with no
   parameters. */
static int check_field(Checker *c, uint32_t fam, const Field *field, FieldInfo *out) {
  uint64_t level = 0;
  const Core *t;
  int whole;
  if (!name_free(c, field->name))
    return 0;
  c->self_uses = 0;
  t = check_type(c, field->type, &level);
  if (t == NULL)
    return 0;
  if (level > c->m->families[fam].universe)
    c->m->families[fam].universe = level;
  whole = t->kind == CORE_OP && t->op == OP_FAMILY && t->inst == fam && c->m->families[fam].param_count == 0u;
  out->name = field->name;
  out->type = t;
  out->recursive = c->self_uses > 0u;
  if (out->recursive && !whole)
    return FAIL(c, "DOMAIN_FAMILY", "the recursive field %s must have the type %s itself, in a family with no parameters", field->name, c->m->families[fam].name);
  return 1;
}

static int check_ctor(Checker *c, uint32_t fam, const Ctor *ctor) {
  Machine *m = c->m;
  FieldInfo *fields = arena_alloc(m->arena, (ctor->field_count + 1u) * sizeof *fields);
  CtorInfo *ci = &m->ctors[m->ctor_count];
  size_t j;
  if (fields == NULL)
    return FAIL(c, "OOM", "out of memory");
  if (!name_free(c, ctor->name))
    return 0;
  for (j = 0; j < ctor->field_count; j++) {
    size_t earlier;
    const char *name = ctor->fields[j].name;
    if (strcmp(name, ctor->name) == 0)
      return FAIL(c, "REFUSE_NAME", "%s is the constructor name (rule R4)", name);
    for (earlier = 0; earlier < j; earlier++)
      if (strcmp(name, ctor->fields[earlier].name) == 0)
        return FAIL(c, "REFUSE_NAME", "%s is already a field of this constructor (rule R4)", name);
    if (!check_field(c, fam, &ctor->fields[j], &fields[j]))
      return 0;
  }
  ci->name = ctor->name;
  ci->is_event = 0; /* S2 U6 R1: the arena is not zeroed */
  ci->family = fam;
  ci->fields = fields;
  ci->field_count = (uint32_t)ctor->field_count;
  m->ctor_count++;
  return 1;
}

/* An ABI word type: Nat, Flag, U256 or Addr (U3). */
static int word_type(const Value *v) {
  return v != NULL && v->kind == VAL_OP && (v->op == OP_NAT || v->op == OP_FLAG || v->op == OP_U256 || v->op == OP_ADDR);
}

/* An event (U3, from restrict-lang K4a1): a constructor of Out with fields
   of the ABI word types. The field names are local to the event. */
static int check_event(Checker *c, uint32_t fam, const Decl *d) {
  Machine *m = c->m;
  const Ctor *ctor = &d->ctors[0];
  FieldInfo *fields = arena_alloc(m->arena, (ctor->field_count + 1u) * sizeof *fields);
  CtorInfo *ci = &m->ctors[m->ctor_count];
  size_t j;
  m->def = d->name;
  if (fields == NULL)
    return FAIL(c, "OOM", "out of memory");
  if (!name_free(c, d->name))
    return 0;
  if (ctor->field_count > ENTRY_PARAMS_MAX)
    return FAIL(c, "REFUSE_EVENT", "the event %s has %u fields, the limit is %u", d->name, (unsigned)ctor->field_count, ENTRY_PARAMS_MAX);
  for (j = 0; j < ctor->field_count; j++) {
    uint64_t level = 0;
    size_t k;
    const Core *t = check_type(c, ctor->fields[j].type, &level);
    const Value *v = t == NULL ? NULL : here(c, t);
    if (v == NULL)
      return 0;
    if (!word_type(v))
      return FAIL(c, "REFUSE_EVENT", "the event field %s must have an ABI word type: Nat, Flag, U256 or Addr, found %s", ctor->fields[j].name, show(c, v));
    for (k = 0; k < j; k++)
      if (strcmp(ctor->fields[j].name, ctor->fields[k].name) == 0)
        return FAIL(c, "REFUSE_EVENT", "%s is already a field of the event %s", ctor->fields[j].name, d->name);
    fields[j].name = ctor->fields[j].name;
    fields[j].type = t;
    fields[j].recursive = 0;
  }
  ci->name = d->name;
  ci->is_event = 1; /* S2 U6 R1 */
  ci->family = fam;
  ci->fields = fields;
  ci->field_count = (uint32_t)ctor->field_count;
  m->ctor_count++;
  m->families[fam].ctor_count++;
  return 1;
}

/* The events of the program join the family Out of the domain, in the order
   of the program (U3). Thus a definition can use an event that the program
   declares after it. */
static int check_events(Checker *c, uint32_t fam) {
  const char *def = c->m->def;
  size_t i;
  for (i = 0; i < c->decls->count; i++)
    if (c->decls->items[i].is_event && !check_event(c, fam, &c->decls->items[i]))
      return 0;
  c->m->def = def;
  return 1;
}

/* A family is in scope in its own fields, so a field can be recursive. */
static int check_family(Checker *c, const Decl *d) {
  Machine *m = c->m;
  uint32_t fam = m->family_count;
  FamilyInfo *f = &m->families[fam];
  const Core **params = arena_alloc(m->arena, (d->param_count + 1u) * sizeof *params);
  size_t i;
  if (params == NULL)
    return FAIL(c, "OOM", "out of memory");
  for (i = 0; i < d->param_count; i++) {
    uint64_t level = 0;
    params[i] = check_type(c, d->params[i].type, &level);
    if (!push(c, d->params[i].name, here(c, params[i])))
      return 0;
  }
  f->name = d->name;
  f->param_types = params;
  f->param_count = (uint32_t)d->param_count;
  f->first_ctor = m->ctor_count;
  f->ctor_count = (uint32_t)d->ctor_count;
  m->family_count++;
  c->self = fam;
  for (i = 0; i < d->ctor_count; i++) {
    if (!check_ctor(c, fam, &d->ctors[i]))
      return 0;
  }
  return d->origin != ORIGIN_PROGRAM && strcmp(d->name, "Out") == 0 ? check_events(c, fam) : 1;
}

static int check_def(Checker *c, const Decl *d) {
  Machine *m = c->m;
  uint64_t level = 0;
  const Core *t = check_type(c, d->type, &level);
  const Value *tv = here(c, t);
  const Core *body = check(c, d->body, tv);
  DefInfo *info = &m->defs[m->def_count];
  if (body == NULL)
    return 0;
  info->name = d->name;
  info->origin = d->origin;
  info->body = body;
  info->signature = t;
  info->type = tv;
  info->value = NULL;
  m->def_count++;
  return 1;
}

/* A first-order type (U3, from restrict-lang K3a): an ABI word type, or
   Option, Prod or List of first-order types. */
static int first_order(const Value *t) {
  uint32_t i;
  if (word_type(t))
    return 1;
  if (t == NULL || t->kind != VAL_OP || (t->op != OP_OPTION && t->op != OP_PROD && t->op != OP_LIST))
    return 0;
  for (i = 0; i < t->argc; i++)
    if (!first_order(t->args[i]))
      return 0;
  return 1;
}

/* The state of a program (U3, from restrict-lang K3a): one family State with
   no parameters and one constructor whose fields have first-order types or
   a Map K V. The field types are read again in their own scope. */
static int check_state(Checker *c, const Decl *d) {
  Machine *m = c->m;
  const CtorInfo *ci;
  uint32_t i;
  for (i = 0; i < m->family_count; i++)
    if (strcmp(m->families[i].name, "State") == 0)
      return FAIL(c, "REFUSE_STATE", "a program can declare one state only");
  if (strcmp(d->name, "State") != 0)
    return FAIL(c, "REFUSE_STATE", "the state type must have the name State, found %s", d->name);
  if (d->param_count != 0u || d->ctor_count != 1u)
    return FAIL(c, "REFUSE_STATE", "the state must have no parameters and one constructor");
  if (!name_free(c, d->name) || !check_family(c, d))
    return 0;
  ci = &m->ctors[m->families[m->family_count - 1u].first_ctor];
  c->scope = NULL;
  c->env = NULL;
  c->level = 0;
  for (i = 0; i < ci->field_count; i++) {
    const Value *t = ci->fields[i].recursive ? NULL : here(c, ci->fields[i].type);
    if (t == NULL || (!first_order(t) && !(t->kind == VAL_OP && t->op == OP_KMAP)))
      return FAIL(c, "REFUSE_STATE", "the state field %s must have a first-order type: Nat, Flag, U256, Addr, Option, Prod or List of them, or a Map K V", ci->fields[i].name);
    if (!push(c, ci->fields[i].name, t))
      return 0;
  }
  return 1;
}

/* The text of the declarations of a rules form (restrict-lang S4): a
   two-pass appender. With TEXT NULL it only measures; then it writes into
   CAP bytes. */
typedef struct {
  char *text;
  size_t len;
  size_t cap;
} Text;

static void text_add(Text *t, const char *format, ...) {
  va_list ap;
  int n;
  va_start(ap, format);
  n = vsnprintf(t->text == NULL ? NULL : t->text + t->len, t->text == NULL ? 0u : t->cap - t->len, format, ap);
  va_end(ap);
  t->len += n > 0 ? (size_t)n : 0u;
}

/* The number of helper definitions of a rules form (PLAN section 13). */
#define RULES_HELPERS 10u

/* The helpers of a rules form: `$` is the name of the form. R.B and R.lift
   lift a Flag test to Sum Unit Unit, R.no gives the disjointness by
   transport, R.decide decides R.Holds, R.both decides a product and R.bitOf
   takes the first bit of a Dec term. bylaw writes Eq in place of Path,
   transport in place of transp and either in place of the large elim of
   R.Code. R.decide uses the dependent elim of U4a (Q-S1-10 (a)). */
static const char RULES_HELPER_TEXT[] =
  "def $.B : Type 0 := Sum Unit Unit\n"
  "def $.yes : $.B := inl unit\n"
  "def $.lift : Flag -> $.B := fun (.b : Flag) => flagIf .b (inl unit) (inr unit)\n"
  "def $.Holds : $.B -> Type 0 := fun (.x : $.B) => Eq $.B .x $.yes\n"
  "def $.Dec : Type 0 -> Type 0 := fun (.P : Type 0) => Sum .P (.P -> Empty)\n"
  "def $.Code : $.B -> Type 0 := fun (.x : $.B) => either (fun (.u : Unit) => Empty) (fun (.u : Unit) => Unit) .x\n"
  "def $.no : (.u : Unit) -> Eq $.B (inr .u) $.yes -> Empty :=\n"
  "  fun (.u : Unit) (.p : Eq $.B (inr .u) $.yes) => transport $.Code .p unit\n"
  "def $.decide : (.x : $.B) -> $.Dec ($.Holds .x) :=\n"
  "  fun (.x : $.B) => elim (fun (.y : $.B) => $.Dec ($.Holds .y))\n"
  "    (fun (.u : Unit) => elim (fun (.v : Unit) => $.Dec ($.Holds (inl .v))) (inl refl) .u)\n"
  "    (fun (.u : Unit) => inr ($.no .u)) .x\n"
  "def $.both : (.P : Type 0) -> (.Q : Type 0) -> $.Dec .P -> $.Dec .Q -> $.Dec (Prod .P .Q) :=\n"
  "  fun (.P : Type 0) (.Q : Type 0) (.dp : $.Dec .P) (.dq : $.Dec .Q) =>\n"
  "    either (fun (.p : .P) => either (fun (.q : .Q) => inl (pair .p .q)) (fun (.nq : .Q -> Empty) => inr (fun (.r : Prod .P .Q) => .nq (second .r))) .dq)\n"
  "      (fun (.np : .P -> Empty) => inr (fun (.r : Prod .P .Q) => .np (first .r))) .dp\n"
  "def $.bitOf : (.P : Type 0) -> $.Dec .P -> Flag :=\n"
  "  fun (.P : Type 0) (.d : $.Dec .P) => either (fun (.p : .P) => flagYes) (fun (.q : .P -> Empty) => flagNo) .d\n";

/* Append TEMPLATE with each `$` replaced by the name RN. */
static void text_named(Text *t, const char *rn, const char *template) {
  const char *p = template;
  const char *q;
  while ((q = strchr(p, '$')) != NULL) {
    text_add(t, "%.*s%s", (int)(q - p), p, rn);
    p = q + 1;
  }
  text_add(t, "%s", p);
}

/* The product of the rules of D from rule I on, at .s .e .m, right nested. */
static void rules_prod(Text *t, const Decl *d, size_t i) {
  size_t j;
  for (j = i; j + 1u < d->ctor_count; j++)
    text_add(t, "Prod (%s.rule.%s.holds .s .e .m) (", d->name, d->ctors[j].name);
  text_add(t, "%s.rule.%s.holds .s .e .m", d->name, d->ctors[d->ctor_count - 1u].name);
  for (j = i; j + 1u < d->ctor_count; j++)
    text_add(t, ")");
}

/* The dec term of the product from rule I on: R.both, right nested. */
static void rules_dec(Text *t, const Decl *d, size_t i) {
  const char *rn = d->name;
  size_t j;
  for (j = i; j + 1u < d->ctor_count; j++) {
    text_add(t, "%s.both (%s.rule.%s.holds .s .e .m) (", rn, rn, d->ctors[j].name);
    rules_prod(t, d, j + 1u);
    text_add(t, ") (%s.rule.%s.dec .s .e .m) (", rn, d->ctors[j].name);
  }
  text_add(t, "%s.rule.%s.dec .s .e .m", rn, d->ctors[d->ctor_count - 1u].name);
  for (j = i; j + 1u < d->ctor_count; j++)
    text_add(t, ")");
}

/* The bit of the rules of D: the Flag tests in a right-nested flagIf, with
   no either over a Dec, so K4c lowers it (restrict-lang S7, Q-S7-2 (a)). */
static void rules_bit(Text *t, const Decl *d) {
  size_t j;
  for (j = 0; j + 1u < d->ctor_count; j++)
    text_add(t, "flagIf (%s .s .e .m) (", d->ctors[j].name);
  text_add(t, "%s .s .e .m", d->ctors[d->ctor_count - 1u].name);
  for (j = 0; j + 1u < d->ctor_count; j++)
    text_add(t, ") flagNo");
}

/* The elaboration of `rules R S M T := r1 | ... | rk` (restrict-lang S4,
   PLAN section 13): the helpers, then for each rule R.rule.ri.holds and
   R.rule.ri.dec, then the product R, its dec term R.dec, the bit R.bit (the
   flagIf of the tests; the L1 rows tie it to the first bit of R.dec, S7)
   and the view canTransfer. The per-rule names
   cannot collide with helpers, even when ri is a qualified name.
   Generated binders start with `.`, so they never capture a user name. */
static void rules_text(Text *t, const Decl *d) {
  const char *rn = d->name;
  const char *sn = d->params[0].name;
  const char *mn = d->params[1].name;
  const char *tn = d->params[2].name;
  size_t i;
  text_named(t, rn, RULES_HELPER_TEXT);
  for (i = 0; i < d->ctor_count; i++) {
    const char *r = d->ctors[i].name;
    text_add(t, "def %s.rule.%s.holds : %s -> Env -> %s -> Type 0 := fun (.s : %s) (.e : Env) (.m : %s) => %s.Holds (%s.lift (%s .s .e .m))\n", rn, r, sn, mn, sn, mn, rn, rn, r);
    text_add(t, "def %s.rule.%s.dec : (.s : %s) -> (.e : Env) -> (.m : %s) -> %s.Dec (%s.rule.%s.holds .s .e .m) :=\n  fun (.s : %s) (.e : Env) (.m : %s) => %s.decide (%s.lift (%s .s .e .m))\n", rn, r, sn, mn, rn, rn, r, sn, mn, rn, rn, r);
  }
  text_add(t, "def %s : %s -> Env -> %s -> Type 0 := fun (.s : %s) (.e : Env) (.m : %s) => ", rn, sn, mn, sn, mn);
  rules_prod(t, d, 0u);
  text_add(t, "\ndef %s.dec : (.s : %s) -> (.e : Env) -> (.m : %s) -> %s.Dec (%s .s .e .m) :=\n  fun (.s : %s) (.e : Env) (.m : %s) => ", rn, sn, mn, rn, rn, sn, mn);
  rules_dec(t, d, 0u);
  text_add(t, "\ndef %s.bit : %s -> Env -> %s -> Flag := fun (.s : %s) (.e : Env) (.m : %s) => ", rn, sn, mn, sn, mn);
  rules_bit(t, d);
  text_add(t, "\n");
  text_add(t, "def canTransfer : (env : Env) -> (s : %s) -> (f t : Addr) -> (x : U256) -> Flag :=\n  fun (.env : Env) (.s : %s) (.f : Addr) (.t : Addr) (.x : U256) => %s.bit .s .env (%s .f .t .x)\n", sn, sn, rn, tn);
}

/* A declaration that a rules form elaborates to: a fresh context (the
   resets of check_program), then rule R4 on its name (check_def does not
   check it). */
static int check_generated(Checker *c, const Decl *d) {
  c->scope = NULL;
  c->env = NULL;
  c->level = 0;
  c->depth = 0;
  c->self = NO_FAMILY;
  c->m->def = d->name;
  if (!name_free(c, d->name))
    return 0;
  return d->kind == DECL_FAMILY ? check_family(c, d) : check_def(c, d);
}

/* The rules form (restrict-lang S4, Q-S4-1 (a)): a kit form. The generated
   text is lexed with `.` as a name character, parsed as program text and
   checked declaration by declaration. A rule that is not a test of type
   S -> Env -> M -> Flag fails in R.rule.ri.holds (TYPE_MISMATCH, O5). */
static int check_rules(Checker *c, const Decl *d) {
  Machine *m = c->m;
  size_t size = strlen(d->name) + 7u;
  char *source;
  Text t = {NULL, 0, 0};
  TokenList toks = {0};
  DeclList list = {NULL, 0, 0, NULL, 0, 0};
  size_t i;
  source = arena_alloc(m->arena, size);
  if (source == NULL)
    return FAIL(c, "OOM", "out of memory");
  snprintf(source, size, "rules %s", d->name);
  rules_text(&t, d);
  t.cap = t.len + 1u;
  t.len = 0;
  t.text = arena_alloc(m->arena, t.cap);
  if (t.text == NULL)
    return FAIL(c, "OOM", "out of memory");
  rules_text(&t, d);
  if (!lex_internal(m->arena, source, t.text, t.len, &toks, m->diag) || !parse_source(m->arena, source, ORIGIN_PROGRAM, &toks, &list, m->diag))
    return 0;
  for (i = 0; i < list.count; i++)
    if (!check_generated(c, &list.items[i]))
      return 0;
  return 1;
}

static int check_decl(Checker *c, const Decl *d) {
  if (d->is_event)
    return 1;
  if (d->is_state)
    return check_state(c, d);
  if (d->kind == DECL_FAMILY && d->origin == ORIGIN_PROGRAM)
    return FAIL(c, "REFUSE_DATA", "a program cannot declare a family (rule R1); only domain/domain.lang can");
  if (d->kind == DECL_AXIOM)
    return FAIL(c, "REFUSE_AXIOM", "an axiom has no proof (rule R2)");
  if (d->is_rec)
    return FAIL(c, "REFUSE_REC", "def rec is refused (rule R3); use fold or unfold");
  if (!name_free(c, d->name))
    return 0;
  switch (d->kind) {
  case DECL_FAMILY:
    return check_family(c, d);
  case DECL_RULES:
    return check_rules(c, d);
  case DECL_DEF:
  case DECL_AXIOM:
    break;
  }
  return check_def(c, d);
}

int check_program(Arena *arena, const DeclList *decls, Machine *m, Diag *diag) {
  Checker c;
  size_t ctors = 0;
  size_t extra = 0;
  size_t i;
  memset(m, 0, sizeof *m);
  m->arena = arena;
  m->diag = diag;
  m->fuel = EVAL_FUEL_STEPS;
  if (decls->gov_count > 0u && !gov_check(decls->gov, decls->gov_count, &m->gov, diag))
    return 0;
  /* A rules form with K rules elaborates to RULES_HELPERS + 2K + 4
     definitions (restrict-lang S4). */
  for (i = 0; i < decls->count; i++) {
    ctors += decls->items[i].ctor_count;
    extra += decls->items[i].kind == DECL_RULES ? RULES_HELPERS + 2u * decls->items[i].ctor_count + 4u : 0u;
  }
  m->defs = arena_alloc(arena, (decls->count + extra + 1u) * sizeof *m->defs);
  m->families = arena_alloc(arena, (decls->count + extra + 1u) * sizeof *m->families);
  m->ctors = arena_alloc(arena, (ctors + 1u) * sizeof *m->ctors);
  if (m->defs == NULL || m->families == NULL || m->ctors == NULL)
    return diag_fail(diag, "OOM", NULL, "out of memory");
  m->def_cap = (uint32_t)(decls->count + extra);
  m->family_cap = (uint32_t)(decls->count + extra);
  m->ctor_cap = (uint32_t)ctors;
  memset(&c, 0, sizeof c);
  c.m = m;
  c.decls = decls;
  for (i = 0; i < decls->count; i++) {
    c.decl_index = i;
    c.scope = NULL;
    c.env = NULL;
    c.level = 0;
    c.depth = 0;
    c.self = NO_FAMILY;
    m->def = decls->items[i].name;
    if (!check_decl(&c, &decls->items[i]))
      return 0;
  }
  m->def = NULL;
  return 1;
}

/* S3 U6a part c: the entry kind of the type T into *OUT. Returns 1, or 0 when
   T is not Nat, Flag, U256 or Addr. */
static int entry_kind(const Value *t, EntryKind *out) {
  static const Op ops[4] = {OP_NAT, OP_FLAG, OP_U256, OP_ADDR};
  static const EntryKind kinds[4] = {ENTRY_NAT, ENTRY_FLAG, ENTRY_U256, ENTRY_ADDR};
  size_t i;
  for (i = 0; i < 4u; i++) {
    if (val_is(t, ops[i])) {
      *out = kinds[i];
      return 1;
    }
  }
  return 0;
}

/* S3 U6a part c: 1 for a U256 or Addr kind. */
static int kind_is_word(EntryKind kind) {
  switch (kind) {
  case ENTRY_NAT:
  case ENTRY_FLAG:
    return 0;
  case ENTRY_U256:
  case ENTRY_ADDR:
    return 1;
  }
  return 0;
}

/* S6 U5 (Q-S6-4 (a), D2, V8): 1 when T is the 0-parameter family NAME. */
static int val_is_family(const Machine *m, const Value *t, const char *name) {
  return t != NULL && t->kind == VAL_OP && t->op == OP_FAMILY && t->argc == 0u &&
         t->inst < m->family_count && strcmp(m->families[t->inst].name, name) == 0;
}

/* S6 U5 (D1): 1 when M declares `state State` and program `def init : State`. */
static int program_stateful(const Machine *m) {
  uint32_t i;
  int has_state = 0;
  for (i = 0; i < m->family_count; i++) {
    if (strcmp(m->families[i].name, "State") == 0 &&
        m->families[i].param_count == 0u && m->families[i].ctor_count == 1u) {
      has_state = 1;
      break;
    }
  }
  if (!has_state)
    return 0;
  for (i = 0; i < m->def_count; i++) {
    if (m->defs[i].origin == ORIGIN_PROGRAM && strcmp(m->defs[i].name, "init") == 0 &&
        val_is_family(m, m->defs[i].type, "State"))
      return 1;
  }
  return 0;
}

/* S6 U5 (D2): 1 when T is `Prod State (List Out)`. */
static int is_hook_payload(const Machine *m, const Value *t) {
  return t != NULL && val_is(t, OP_PROD) && t->argc == 2u &&
         val_is_family(m, t->args[0], "State") &&
         val_is(t->args[1], OP_LIST) && t->args[1]->argc == 1u &&
         val_is_family(m, t->args[1]->args[0], "Out");
}

int entry_of(Machine *m, const Value *type, Entry *out) {
  const Value *t = type;
  memset(out, 0, sizeof *out);
  if (program_stateful(m) && t != NULL && t->kind == VAL_PI && val_is_family(m, t->dom, "Env")) {
    t = closure_apply(m, t, val_var(m, 0u));
    if (t == NULL || t->kind != VAL_PI || !val_is_family(m, t->dom, "State"))
      return 0;
    t = closure_apply(m, t, val_var(m, 1u));
    while (t != NULL && t->kind == VAL_PI && out->param_count < ENTRY_PARAMS_MAX) {
      if (!entry_kind(t->dom, &out->param_kind[out->param_count]))
        return 0;
      t = closure_apply(m, t, val_var(m, 2u + out->param_count));
      out->param_count++;
    }
    if (t != NULL && val_is(t, OP_ENTRY) && t->argc == 1u) {
      if (is_hook_payload(m, t->args[0])) {
        out->contract = CONTRACT_HOOK;
        out->result_form = RESULT_HOOK;
        out->result_kind = ENTRY_NAT;
        return 1;
      }
      if (entry_kind(t->args[0], &out->result_kind)) {
        out->contract = CONTRACT_VIEW;
        out->result_form = RESULT_ENTRY;
        return 1;
      }
      return 0;
    }
    if (entry_kind(t, &out->result_kind)) {
      out->contract = CONTRACT_VIEW;
      out->result_form = RESULT_VALUE;
      return 1;
    }
    return 0;
  }
  while (t != NULL && t->kind == VAL_PI && out->param_count < ENTRY_PARAMS_MAX) {
    if (!entry_kind(t->dom, &out->param_kind[out->param_count]))
      return 0;
    t = closure_apply(m, t, val_var(m, out->param_count));
    out->param_count++;
  }
  if (t != NULL && val_is(t, OP_ENTRY)) {
    out->result_form = RESULT_ENTRY;
    return entry_kind(t->args[0], &out->result_kind);
  }
  return entry_kind(t, &out->result_kind);
}

static int parse_u64(const char *s, uint64_t *out) {
  uint64_t n = 0;
  size_t i;
  if (s[0] == '\0')
    return 0;
  for (i = 0; s[i] != '\0'; i++) {
    unsigned d = (unsigned)(unsigned char)s[i] - (unsigned)'0';
    if (d > 9u || n > (UINT64_MAX - d) / 10u)
      return 0;
    n = n * 10u + d;
  }
  *out = n;
  return 1;
}

/* S3 U6a part c (c1): the value of the digit C in BASE, or -1. */
static int arg_digit(char c, uint32_t base) {
  static const char digits[] = "0123456789abcdef";
  if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
  const char *p = c == '\0' ? NULL : strchr(digits, c);
  return p != NULL && (uint32_t)(p - digits) < base ? (int)(p - digits) : -1;
}

/* S3 U6a part c (c1): a U256 argument is the text of a U256 literal (decimal
   digits and u, or 0x, 1 to 64 hex digits and u). An Addr argument is 0x and
   40 hex digits. Else EVAL_ARGS. */
static const Value *word_arg(Machine *m, const char *text, EntryKind kind) {
  size_t len = strlen(text);
  int hex = len > 2u && text[0] == '0' && text[1] == 'x';
  int tail = len > 0u && text[len - 1u] == 'u';
  size_t start = hex ? 2u : 0u;
  size_t end = len - (tail ? 1u : 0u);
  uint32_t base = hex ? 16u : 10u;
  int ok = kind == ENTRY_ADDR ? (hex && !tail && end - start == 40u) : (tail && end > start && (!hex || end - start <= 64u));
  U256 *w = arena_alloc(m->arena, sizeof *w);
  size_t i;
  if (w == NULL) {
    diag_fail(m->diag, "OOM", m->def, "out of memory");
    return NULL;
  }
  u256_from_u64(w, 0);
  for (i = start; i < end && ok; i++)
    ok = arg_digit(text[i], base) >= 0 && u256_scale_add(w, base, (uint32_t)arg_digit(text[i], base));
  if (!ok) {
    diag_fail(m->diag, "EVAL_ARGS", m->def, "'%s' is not a %s", text,
              kind == ENTRY_ADDR ? "Addr (0x and 40 hex digits)" : "U256 (digits and u, or 0x, 1 to 64 hex digits and u)");
    return NULL;
  }
  return val_word(m, kind == ENTRY_ADDR ? WORD_ADDR : WORD_U256, w);
}

/* An entry argument: a Nat in decimal, or a Flag as 0 or 1. */
static const Value *entry_arg(Machine *m, const char *text, EntryKind kind) {
  uint64_t n = 0;
  int is_flag = kind == ENTRY_FLAG;
  if (kind_is_word(kind))
    return word_arg(m, text, kind);
  if (!parse_u64(text, &n) || (is_flag && n > 1u)) {
    diag_fail(m->diag, "EVAL_ARGS", m->def, "'%s' is not a %s", text, is_flag ? "Flag (0 or 1)" : "Nat (0 to 2^64-1)");
    return NULL;
  }
  return is_flag ? val_make(m, n == 1u ? OP_FLAG_YES : OP_FLAG_NO, 0, 0, NULL, NULL, NULL) : val_nat(m, n);
}

/* Prints the normal form of V: a definition that is not an entry, or an entry
   with a U256 or Addr result (S3 U6a part c: the text `...u` or `0x...`).
   Returns 0, or 1 after a diagnostic. */
static int print_normal(Machine *m, const char *name, const Value *v, FILE *out) {
  char *buf = arena_alloc(m->arena, PRINT_MAX);
  if (buf == NULL)
    return diag_fail(m->diag, "OOM", name, "out of memory") + 1;
  if (!value_print(m, NULL, 0, v, buf, PRINT_MAX)) {
    diag_fail(m->diag, "EVAL_PRINT", name, "the normal form exceeds the printer limits");
    return 1;
  }
  fprintf(out, "%s\n", buf);
  return 0;
}

static int print_result(Machine *m, const char *name, const Value *v, FILE *out, FILE *err) {
  (void)err; /* S2 U5: the EVAL_OVERFLOW line was its only use */
  switch (v->kind) {
  case VAL_NAT:
    fprintf(out, "%llu\n", (unsigned long long)v->nat);
    return 0;
  case VAL_OP:
    if (val_is(v, OP_FLAG_YES) || val_is(v, OP_FLAG_NO)) {
      fprintf(out, "%d\n", val_is(v, OP_FLAG_YES));
      return 0;
    }
    break;
  case VAL_WORD:
  case VAL_UNIV:
  case VAL_LAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_VAR:
  case VAL_APP:
  case VAL_STUCK:
    break;
  }
  diag_fail(m->diag, "EVAL_ENTRY", name, "the entry did not compute a number");
  return 1;
}

int eval_command(Machine *m, const char *name, char *const *args, int arg_count, FILE *out, FILE *err) {
  uint32_t d = find_def(m, name);
  Entry entry;
  const Value *v;
  uint32_t i;
  m->def = name;
  if (d == NO_DEF) {
    diag_fail(m->diag, "EVAL_ENTRY", name, "no definition has this name");
    return 1;
  }
  int is_entry = entry_of(m, m->defs[d].type, &entry) && entry.contract == CONTRACT_NONE;
  /* Type checking leaves governance reads symbolic. Recompute cached definitions for eval. */
  if (m->gov.governed && !m->gov_snapshot) {
    for (i = 0; i < m->def_count; i++)
      m->defs[i].value = NULL;
    m->gov_snapshot = 1;
  }
  v = def_value(m, d);
  if (v == NULL)
    return 1;
  if (!is_entry && arg_count != 0) {
    diag_fail(m->diag, "EVAL_ARGS", name, "the definition is not an entry, so it takes no arguments");
    return 2;
  }
  if (!is_entry)
    return print_normal(m, name, v, out);
  if ((uint32_t)arg_count != entry.param_count) {
    diag_fail(m->diag, "EVAL_ARGS", name, "the entry takes %u arguments, found %d", entry.param_count, arg_count);
    return 2;
  }
  for (i = 0; i < entry.param_count && v != NULL; i++) {
    const Value *arg = entry_arg(m, args[i], entry.param_kind[i]);
    v = arg == NULL ? NULL : apply_value(m, v, arg);
  }
  if (v == NULL)
    return strcmp(m->diag->code != NULL ? m->diag->code : "", "EVAL_ARGS") == 0 ? 2 : 1;
  return (entry.result_form == RESULT_ENTRY || kind_is_word(entry.result_kind)) ? print_normal(m, name, v, out) : print_result(m, name, v, out, err);
}

/* bylaw-lang S2 U1b: the interval pass (bylaw-lang-work/s2/u1/DESIGN.md
   sections 2 to 7). Each definition alone (Q-S2-2): a parameter, a binder,
   an application and a state word get the full range of their sort. The
   kind IV_NONE means no record: a reader takes the full range of the sort
   that it needs. The pass reports each open obligation of natAdd, natMul,
   u256Add, u256Mul and toNat as `DEF: OP: open: HINT`. */
typedef enum { IV_NONE, IV_NAT, IV_U256 } IvKind;

typedef struct {
  IvKind kind;
  U256 lo;
  U256 hi;
} Ival;

/* A bound fact (the term A has the interval IV) or a fit fact (the fit test
   OP of A and B gave flagYes). DEPTH is the depth of A and B. */
typedef enum { OBL_BOUND, OBL_FIT } OblFactKind;

typedef struct OblFact OblFact;
struct OblFact {
  OblFactKind kind;
  Op op;
  const Core *a;
  const Core *b;
  uint32_t depth;
  Ival iv;
  const OblFact *next;
};

typedef struct {
  Machine *m;
  FILE *out;
  const char *def;
  int quiet;
  int refuse; /* S2 U5 R2: 1 = the first open obligation is REFUSE_TRAP */
  Ival *memo;
  unsigned char *done;
} Obl;

typedef int (*OblWordOp)(U256 *out, const U256 *a, const U256 *b);

#define OBL_HINT_NAT_ADD "put the natAdd in the true branch of natAddOk on the same operands, or bound an operand with natLe"
#define OBL_HINT_NAT_MUL "put the natMul in the true branch of natMulOk on the same operands, or bound an operand with natLe"
#define OBL_HINT_U256_ADD "put the u256Add in the true branch of u256AddOk on the same operands, or bound an operand with u256Le"
#define OBL_HINT_U256_MUL "put the u256Mul in the true branch of u256MulOk on the same operands, or bound an operand with u256Le"
#define OBL_HINT_TO_NAT "bound the operand with u256Le against 18446744073709551615u"

static Ival ivl_none(void) {
  Ival v;
  memset(&v, 0, sizeof v);
  v.kind = IV_NONE;
  return v;
}

/* The largest number of KIND: 2^64 - 1 or 2^256 - 1. */
static void ivl_top(IvKind kind, U256 *out) {
  u256_from_u64(out, UINT64_MAX);
  if (kind == IV_U256) out->limb[1] = out->limb[2] = out->limb[3] = UINT64_MAX;
}

static Ival ivl_point(IvKind kind, const U256 *x) {
  Ival v;
  v.kind = kind;
  v.lo = *x;
  v.hi = *x;
  return v;
}

static Ival ivl_full(IvKind kind) {
  Ival v = ivl_none();
  v.kind = kind;
  ivl_top(kind, &v.hi);
  return v;
}

/* V as an interval of KIND: no record is the full range. */
static Ival ivl_as(IvKind kind, Ival v) {
  return v.kind == IV_NONE ? ivl_full(kind) : v;
}

static int ivl_empty(const Ival *v) {
  return v->kind != IV_NONE && u256_cmp(&v->lo, &v->hi) > 0;
}

static Ival ivl_meet(Ival a, Ival b) {
  if (a.kind == IV_NONE) return b;
  if (b.kind == IV_NONE) return a;
  if (u256_cmp(&b.lo, &a.lo) > 0) a.lo = b.lo;
  if (u256_cmp(&b.hi, &a.hi) < 0) a.hi = b.hi;
  return a;
}

static Ival ivl_join(Ival a, Ival b) {
  if (a.kind == IV_NONE || a.kind != b.kind) return ivl_none();
  if (u256_cmp(&b.lo, &a.lo) < 0) a.lo = b.lo;
  if (u256_cmp(&b.hi, &a.hi) > 0) a.hi = b.hi;
  return a;
}

/* Structural equality of X at depth DX and Y at depth DY. INNER counts the
   binders inside the compared terms: a variable below INNER compares its
   index, a free variable compares its de Bruijn level. */
static int obl_eq(const Core *x, uint32_t dx, const Core *y, uint32_t dy, uint32_t inner) {
  if (x == NULL || y == NULL) return x == y;
  if (x->kind != y->kind) return 0;
  switch (x->kind) {
    case CORE_VAR:
      if (x->index < inner || y->index < inner) return x->index == y->index;
      return dx + inner - 1 - x->index == dy + inner - 1 - y->index;
    case CORE_GLOBAL:
      return x->index == y->index;
    case CORE_NAT:
    case CORE_UNIV:
      return x->nat == y->nat;
    case CORE_WORD:
      return x->nat == y->nat && x->word != NULL && y->word != NULL && u256_cmp(x->word, y->word) == 0;
    case CORE_LAM:
      return obl_eq(x->b, dx, y->b, dy, inner + 1);
    case CORE_PI:
    case CORE_SIGMA:
      return obl_eq(x->a, dx, y->a, dy, inner) && obl_eq(x->b, dx, y->b, dy, inner + 1);
    case CORE_APP:
      return obl_eq(x->a, dx, y->a, dy, inner) && obl_eq(x->b, dx, y->b, dy, inner);
    case CORE_OP:
      if (x->op != y->op || x->inst != y->inst || x->field != y->field || x->argc != y->argc) return 0;
      for (uint32_t i = 0; i < x->argc; i++) {
        if (!obl_eq(x->args[i], dx, y->args[i], dy, inner)) return 0;
      }
      return 1;
  }
  return 0;
}

/* V met with each bound fact on a term equal to K. */
static Ival obl_bound(const OblFact *f, const Core *k, uint32_t depth, Ival v) {
  for (; f != NULL; f = f->next) {
    if (f->kind == OBL_BOUND && obl_eq(f->a, f->depth, k, depth, 0)) v = ivl_meet(v, f->iv);
  }
  return v;
}

/* 1 when a fit fact OP holds for A and B in either order. */
static int obl_fit(const OblFact *f, Op op, const Core *a, const Core *b, uint32_t depth) {
  for (; f != NULL; f = f->next) {
    int same = f->kind == OBL_FIT && f->op == op;
    if (same && obl_eq(f->a, f->depth, a, depth, 0) && obl_eq(f->b, f->depth, b, depth, 0)) return 1;
    if (same && obl_eq(f->a, f->depth, b, depth, 0) && obl_eq(f->b, f->depth, a, depth, 0)) return 1;
  }
  return 0;
}

static const OblFact *obl_push(OblFact *slot, OblFactKind kind, Op op, const Core *a, const Core *b, uint32_t depth, Ival iv, const OblFact *next) {
  slot->kind = kind;
  slot->op = op;
  slot->a = a;
  slot->b = b;
  slot->depth = depth;
  slot->iv = iv;
  slot->next = next;
  return slot;
}

/* Report mode prints the line on OUT. Refuse mode (S2 U5 R2) gives the same
   text as a REFUSE_TRAP diagnostic; the first one wins. Quiet mode does
   neither. */
static void obl_open(Obl *o, const char *op, const char *hint) {
  if (o->quiet) return;
  if (o->refuse) {
    diag_fail(o->m->diag, "REFUSE_TRAP", o->def, "%s: open: %s", op, hint);
  } else {
    fprintf(o->out, "%s: %s: open: %s\n", o->def, op, hint);
  }
}

static Ival obl_walk(Obl *o, const Core *k, uint32_t depth, const OblFact *facts);

/* The interval of K without a report. */
static Ival obl_ival(Obl *o, const Core *k, uint32_t depth, const OblFact *facts) {
  int quiet = o->quiet;
  o->quiet = 1;
  Ival v = obl_walk(o, k, depth, facts);
  o->quiet = quiet;
  return v;
}

/* A global of sort Nat or U256: the interval of its body (section 3.3). A
   body names earlier definitions only. */
static Ival obl_global(Obl *o, uint32_t index) {
  if (index >= o->m->def_count) return ivl_none();
  const DefInfo *d = &o->m->defs[index];
  IvKind kind = val_is(d->type, OP_NAT) ? IV_NAT : val_is(d->type, OP_U256) ? IV_U256 : IV_NONE;
  if (kind == IV_NONE || d->body == NULL) return ivl_none();
  if (o->done != NULL && o->done[index]) return o->memo[index];
  Ival v = ivl_as(kind, obl_ival(o, d->body, 0, NULL));
  if (o->done != NULL) {
    o->memo[index] = v;
    o->done[index] = 1;
  }
  return v;
}

/* natAdd, natMul, u256Add (section 5): discharged when the largest result
   fits, or by a fit fact on the same operands. */
static Ival obl_arith(Obl *o, const Core *k, uint32_t depth, const OblFact *facts, IvKind kind, OblWordOp f, Op fit, const char *name, const char *hint, Ival a, Ival b) {
  Ival x = ivl_as(kind, a);
  Ival y = ivl_as(kind, b);
  Ival r = ivl_full(kind);
  U256 top;
  U256 lo;
  U256 hi;
  ivl_top(kind, &top);
  int lo_fits = f(&lo, &x.lo, &y.lo) && u256_cmp(&lo, &top) <= 0;
  if (f(&hi, &x.hi, &y.hi) && u256_cmp(&hi, &top) <= 0) {
    r.lo = lo;
    r.hi = hi;
    return r;
  }
  if (obl_fit(facts, fit, k->args[0], k->args[1], depth)) {
    if (lo_fits) r.lo = lo;
    return r;
  }
  obl_open(o, name, hint);
  return r;
}

/* natSub, u256Sub: monus, [lo_a monus hi_b, hi_a monus lo_b]. */
static Ival obl_sub(IvKind kind, Ival a, Ival b) {
  Ival x = ivl_as(kind, a);
  Ival y = ivl_as(kind, b);
  Ival r = x;
  u256_sub(&r.lo, &x.lo, &y.hi);
  u256_sub(&r.hi, &x.hi, &y.lo);
  return r;
}

static Ival obl_to_nat(Obl *o, Ival a) {
  Ival x = ivl_as(IV_U256, a);
  U256 top;
  ivl_top(IV_NAT, &top);
  if (u256_cmp(&x.hi, &top) <= 0) {
    x.kind = IV_NAT;
    return x;
  }
  obl_open(o, "toNat", OBL_HINT_TO_NAT);
  return ivl_full(IV_NAT);
}

/* flagIf c t e (sections 3.5 and 4): the true facts of c go to t, the false
   facts to e. A branch with an empty bound is dead: it has no obligation. */
static Ival obl_flag_if(Obl *o, const Core *k, uint32_t depth, const OblFact *facts) {
  const Core *c = k->args[0];
  OblFact tf[2];
  OblFact ef[2];
  const OblFact *tfacts = facts;
  const OblFact *efacts = facts;
  int t_live = 1;
  int e_live = 1;
  obl_walk(o, c, depth, facts);
  if (c != NULL && c->kind == CORE_OP && c->argc == 2) {
    Op op = c->op;
    const Core *a = c->args[0];
    const Core *b = c->args[1];
    int le = op == OP_NAT_LE || op == OP_U256_LE;
    int eq = op == OP_NAT_EQ || op == OP_U256_EQ;
    int fit = op == OP_NAT_ADD_OK || op == OP_NAT_MUL_OK || op == OP_U256_ADD_OK || op == OP_U256_MUL_OK;
    IvKind kind = op == OP_NAT_LE || op == OP_NAT_EQ ? IV_NAT : IV_U256;
    Ival x = le || eq ? ivl_as(kind, obl_ival(o, a, depth, facts)) : ivl_none();
    Ival y = le || eq ? ivl_as(kind, obl_ival(o, b, depth, facts)) : ivl_none();
    if (le) {
      /* t: a <= b. e: a > b, so lo_a := lo_b + 1 and hi_b := hi_a - 1. */
      Ival ta = x;
      Ival tb = y;
      Ival ea = x;
      Ival eb = y;
      U256 one;
      U256 top;
      U256 bound;
      u256_from_u64(&one, 1);
      ivl_top(kind, &top);
      if (u256_cmp(&y.hi, &ta.hi) < 0) ta.hi = y.hi;
      if (u256_cmp(&x.lo, &tb.lo) > 0) tb.lo = x.lo;
      if (u256_cmp(&y.lo, &top) >= 0) e_live = 0;
      if (e_live && u256_add(&bound, &y.lo, &one) && u256_cmp(&bound, &ea.lo) > 0) ea.lo = bound;
      if (u256_cmp(&x.hi, &one) < 0) e_live = 0;
      if (e_live && u256_sub(&bound, &x.hi, &one) && u256_cmp(&bound, &eb.hi) < 0) eb.hi = bound;
      t_live = !ivl_empty(&ta) && !ivl_empty(&tb);
      e_live = e_live && !ivl_empty(&ea) && !ivl_empty(&eb);
      tfacts = obl_push(&tf[0], OBL_BOUND, op, a, NULL, depth, ta, obl_push(&tf[1], OBL_BOUND, op, b, NULL, depth, tb, facts));
      efacts = obl_push(&ef[0], OBL_BOUND, op, a, NULL, depth, ea, obl_push(&ef[1], OBL_BOUND, op, b, NULL, depth, eb, facts));
    }
    if (eq) {
      Ival both = ivl_meet(x, y);
      t_live = !ivl_empty(&both);
      tfacts = obl_push(&tf[0], OBL_BOUND, op, a, NULL, depth, both, obl_push(&tf[1], OBL_BOUND, op, b, NULL, depth, both, facts));
    }
    if (fit) tfacts = obl_push(&tf[0], OBL_FIT, op, a, b, depth, ivl_none(), facts);
  }
  Ival tv = t_live ? obl_walk(o, k->args[1], depth, tfacts) : ivl_none();
  Ival ev = e_live ? obl_walk(o, k->args[2], depth, efacts) : ivl_none();
  if (!t_live) return ev;
  if (!e_live) return tv;
  return ivl_join(tv, ev);
}

static Ival obl_op(Obl *o, const Core *k, uint32_t depth, const OblFact *facts) {
  if (k->op == OP_FLAG_IF && k->argc == 3) return obl_flag_if(o, k, depth, facts);
  Ival a = ivl_none();
  Ival b = ivl_none();
  for (uint32_t i = 0; i < k->argc; i++) {
    Ival v = obl_walk(o, k->args[i], depth, facts);
    if (i == 0) a = v;
    if (i == 1) b = v;
  }
  int two = k->argc == 2;
  int one = k->argc == 1;
  if (two && k->op == OP_NAT_ADD) return obl_arith(o, k, depth, facts, IV_NAT, u256_add, OP_NAT_ADD_OK, "natAdd", OBL_HINT_NAT_ADD, a, b);
  if (two && k->op == OP_NAT_MUL) return obl_arith(o, k, depth, facts, IV_NAT, u256_mul, OP_NAT_MUL_OK, "natMul", OBL_HINT_NAT_MUL, a, b);
  if (two && k->op == OP_U256_ADD) return obl_arith(o, k, depth, facts, IV_U256, u256_add, OP_U256_ADD_OK, "u256Add", OBL_HINT_U256_ADD, a, b);
  if (two && k->op == OP_U256_MUL) return obl_arith(o, k, depth, facts, IV_U256, u256_mul, OP_U256_MUL_OK, "u256Mul", OBL_HINT_U256_MUL, a, b);
  if (two && k->op == OP_NAT_SUB) return obl_sub(IV_NAT, a, b);
  if (two && k->op == OP_U256_SUB) return obl_sub(IV_U256, a, b);
  if (one && k->op == OP_TO_NAT) return obl_to_nat(o, a);
  if (one && k->op == OP_TO_U256) {
    Ival x = ivl_as(IV_NAT, a);
    x.kind = IV_U256;
    return x;
  }
  return ivl_none();
}

/* The walk of section 6: pre-order, left to right. */
static Ival obl_walk(Obl *o, const Core *k, uint32_t depth, const OblFact *facts) {
  Ival v = ivl_none();
  U256 n;
  if (k == NULL) return v;
  switch (k->kind) {
    case CORE_VAR:
    case CORE_UNIV:
      break;
    case CORE_GLOBAL:
      v = obl_global(o, k->index);
      break;
    case CORE_NAT:
      u256_from_u64(&n, k->nat);
      v = ivl_point(IV_NAT, &n);
      break;
    case CORE_WORD:
      if (k->nat == WORD_U256 && k->word != NULL) v = ivl_point(IV_U256, k->word);
      break;
    case CORE_LAM:
    case CORE_PI:
    case CORE_SIGMA:
      obl_walk(o, k->a, depth, facts);
      obl_walk(o, k->b, depth + 1, facts);
      break;
    case CORE_APP:
      obl_walk(o, k->a, depth, facts);
      obl_walk(o, k->b, depth, facts);
      break;
    case CORE_OP:
      v = obl_op(o, k, depth, facts);
      break;
  }
  return obl_bound(facts, k, depth, v);
}

/* The type checker evaluates terms in signatures and field types too. Walk
   their original core terms so normalization cannot hide an obligation. */
static void obl_run(Machine *m, FILE *out, int refuse) {
  Obl o;
  o.m = m;
  o.out = out;
  o.def = "";
  o.quiet = 0;
  o.refuse = refuse;
  o.memo = arena_alloc(m->arena, sizeof(Ival) * ((size_t)m->def_count + 1));
  o.done = arena_alloc(m->arena, (size_t)m->def_count + 1);
  if (o.memo == NULL || o.done == NULL) {
    o.done = NULL;
  } else {
    memset(o.done, 0, (size_t)m->def_count + 1);
  }
  for (uint32_t i = 0; i < m->family_count; i++) {
    const FamilyInfo *f = &m->families[i];
    o.def = f->name;
    for (uint32_t j = 0; j < f->param_count; j++)
      obl_walk(&o, f->param_types[j], j, NULL);
  }
  for (uint32_t i = 0; i < m->ctor_count; i++) {
    const CtorInfo *ctor = &m->ctors[i];
    o.def = ctor->name;
    for (uint32_t j = 0; j < ctor->field_count; j++)
      obl_walk(&o, ctor->fields[j].type, m->families[ctor->family].param_count, NULL);
  }
  for (uint32_t i = 0; i < m->def_count; i++) {
    const DefInfo *d = &m->defs[i];
    o.def = d->name;
    obl_walk(&o, d->signature, 0, NULL);
    obl_walk(&o, d->body, 0, NULL);
  }
}

int check_obligations(Machine *m, FILE *out) {
  obl_run(m, out, 0);
  return 1;
}

int check_traps(Machine *m) {
  obl_run(m, NULL, 1);
  return m->diag->set ? 0 : 1;
}
