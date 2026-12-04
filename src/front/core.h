/* Core terms, values and the evaluator. SHARED by the tcc kits.

   The checker (front/check.c) writes core terms. Evaluation is normalization
   by evaluation: each value is a normal form. A neutral value (VAL_VAR,
   VAL_APP, VAL_STUCK) is stuck on a variable or on an overflow. There is no
   trap value (S3 U2, Q-S3-1 (a) and Q-S3-9). A closed natAdd, natMul, U256
   operation or toNat that overflows stays a stuck operation (VAL_STUCK with
   its arguments), as an open one does. The type check continues, and
   check_traps (front/check.c) then refuses the obligation with REFUSE_TRAP.
   flagIf evaluates only the branch that its flag selects. */
#ifndef LANG_FRONT_CORE_H
#define LANG_FRONT_CORE_H

#include "front/ast.h"
#include "front/base.h"
#include "front/gov.h"

#define EVAL_DEPTH_LIMIT 2000u
#define EVAL_FUEL_STEPS 20000000u

/* The core names: type formers, constructors and operations. */
typedef enum {
  OP_NAT,
  OP_FLAG,
  OP_U256,
  OP_ADDR,
  OP_UNIT,
  OP_PROD,
  OP_SUM,
  OP_OPTION,
  OP_LIST,
  OP_EQ,
  OP_FAMILY,
  OP_UNIT_VAL,
  OP_FLAG_YES,
  OP_FLAG_NO,
  OP_PAIR,
  OP_INL,
  OP_INR,
  OP_NONE,
  OP_SOME,
  OP_NIL,
  OP_CONS,
  OP_PACK,
  OP_REFL,
  OP_CTOR,
  OP_FIRST,
  OP_SECOND,
  OP_EITHER,
  OP_OPTION_ELIM,
  /* bylaw-lang S1 U4a (restrict-lang S4): elim P c1 .. cn x, the dependent
     eliminator of Sum A B (n = 2) and Unit (n = 1); INST holds n. */
  OP_ELIM,
  OP_PURE,
  OP_MAP,
  OP_BIND,
  OP_FOLD_NAT,
  OP_FOLD_LIST,
  OP_FOLD_FAMILY,
  OP_UNFOLD,
  OP_FILTER,
  OP_WITNESS,
  OP_PAYLOAD,
  OP_SYMM,
  OP_TRANS,
  OP_TRANSPORT,
  OP_CONG,
  OP_NAT_ADD,
  OP_NAT_SUB,
  OP_NAT_MUL,
  OP_NAT_EQ,
  OP_NAT_LE,
  /* bylaw-lang S2 U1a: the fit tests natAddOk x y, natMulOk x y (Nat Nat)
     and u256AddOk x y, u256MulOk x y (U256 U256). flagYes when the sum or
     the product is at most 2^64 - 1 (Nat) or 2^256 - 1 (U256). The test
     itself never overflows; a stuck argument blocks it as in natEq. */
  OP_NAT_ADD_OK,
  OP_NAT_MUL_OK,
  OP_U256_ADD_OK,
  OP_U256_MUL_OK,
  OP_FLAG_IF,
  OP_U256_ADD,
  OP_U256_SUB,
  OP_U256_MUL, /* S3 U6b: u256Mul x y, the product; stuck past 2^256 - 1 */
  OP_U256_LE,
  OP_U256_EQ,
  OP_TO_U256,
  OP_TO_NAT, /* toNat x: the Nat of x; traps above 2^64 - 1 (restrict-lang S7, Q-S7-4 (a)) */
  OP_ADDR_EQ,
  OP_ADDR_TO_U256,
  OP_HASH, /* hash x y: Keccak-256 of the 64 bytes of two words (restrict-lang S2, R16) */
  OP_EC_ADD, /* ecAdd p q: the BN254 G1 sum (restrict-lang S8 B1) */
  OP_EC_MUL, /* ecMul p k: k times the BN254 G1 point p (restrict-lang S8 B1) */
  OP_ZK_KEY, /* zkKey i: the bLSAG test key hash(tag, i) mod r (restrict-lang S8 B2a) */
  OP_ZK_HP_AT, /* zkHpAt P w: H_p(P) at the context w (restrict-lang S5, Q-S5-1 (a)) */
  OP_ZK_SIGN_AT, /* zkSignAt ring x w m: a bLSAG with H_p at the context w */
  OP_ZK_VERIFY_AT, /* zkVerifyAt ring w m sig: the verify of zkSignAt */
  OP_PROJ,
  /* Slice K4a0: Map K V, the map value (k0 v0 k1 v1 ... with the keys in
     order and no zero value), mapGet V m k and mapSet V m k v. */
  OP_KMAP,
  OP_KMAP_OF,
  OP_KMAP_GET,
  OP_KMAP_SET,
  OP_ENTRY,
  OP_OK,
  OP_REFUSED,
  OP_UNDERFUNDED,
  OP_ENTRY_ELIM,
  OP_G1,
  OP_G1_OF,
  OP_G1_X,
  OP_G1_Y,
  OP_G1_GEN,
  OP_GOV_EPOCH,
  OP_GOV_RULESET,
  OP_GOV_PARAM
} Op;

/* The instance of pure, map, bind and filter (formers F5 and F8). */
typedef enum {
  CARRIER_OPTION,
  CARRIER_LIST,
  CARRIER_SUM
} Carrier;

/* S6 U4 (D2): key sort carried in Core.inst / Value.inst on OP_KMAP_GET and
   OP_KMAP_SET (Nat -> scalar; U256 and Addr -> 4-limb word). */
#define KMAP_KEY_SCALAR 0u
#define KMAP_KEY_WORD 1u

typedef enum {
  CORE_VAR,    /* index: de Bruijn index */
  CORE_GLOBAL, /* index: definition number */
  CORE_NAT,    /* nat */
  CORE_WORD,   /* word; nat is WORD_U256 or WORD_ADDR */
  CORE_UNIV,   /* Type nat */
  CORE_LAM,    /* fun name => b, with an optional type annotation a */
  CORE_PI,     /* (name : a) -> b */
  CORE_SIGMA,  /* Sigma (name : a) b */
  CORE_APP,    /* a b */
  CORE_OP      /* a core name with all of its arguments */
} CoreKind;

typedef struct Core Core;
struct Core {
  CoreKind kind;
  uint32_t index;
  uint64_t nat;
  const U256 *word; /* WORD: the limbs */
  Op op;
  /* OP_FAMILY, OP_FOLD_FAMILY: the family. OP_CTOR, OP_PROJ: the
     constructor. OP_PURE, OP_MAP, OP_BIND, OP_FILTER: the Carrier.
     OP_KMAP_GET, OP_KMAP_SET: KMAP_KEY_SCALAR or KMAP_KEY_WORD. */
  uint32_t inst;
  uint32_t field; /* OP_PROJ: the field number */
  const char *name;
  const Core *a;
  const Core *b;
  const Core *const *args;
  uint32_t argc;
};

typedef enum {
  VAL_NAT,
  VAL_WORD, /* nat is WORD_U256 or WORD_ADDR */
  VAL_UNIV,
  VAL_LAM,
  VAL_PI,
  VAL_SIGMA,
  VAL_OP,   /* a canonical value or a type */
  VAL_VAR,  /* neutral: a variable at a de Bruijn level */
  VAL_APP,  /* neutral: a neutral function applied to a value */
  VAL_STUCK /* neutral: an operation with a neutral scrutinee, or one that overflows */
} ValKind;

typedef struct Value Value;
typedef struct Env Env;

/* The head is de Bruijn index 0. */
struct Env {
  const Value *value;
  const Env *next;
};

struct Value {
  ValKind kind;
  uint64_t nat; /* NAT: the number. UNIV: the level. VAR: the level. */
  const U256 *word; /* WORD: the limbs */
  Op op;        /* OP, STUCK */
  uint32_t inst;
  uint32_t field;
  const Value *const *args;
  uint32_t argc;
  const char *name; /* LAM, PI, SIGMA: the binder */
  const Value *dom; /* PI, SIGMA: the domain. APP: the function. */
  const Value *arg; /* APP: the argument. A PI with no body: the codomain. */
  const Env *env;   /* LAM, PI, SIGMA: the closure */
  const Core *body;
};

typedef struct {
  const char *name;
  const Core *type; /* in the context of the family parameters */
  int recursive;    /* the field type is the family itself */
} FieldInfo;

typedef struct {
  const char *name;
  uint32_t family;
  const FieldInfo *fields;
  uint32_t field_count;
  int is_event; /* S2 U6 R1: 1 = an event of Out (check_event) */
} CtorInfo;

/* A domain family. Its constructors are ctors[first_ctor ...]. A family
   with one constructor has one projection for each field. */
typedef struct {
  const char *name;
  const Core *const *param_types;
  uint32_t param_count;
  uint32_t first_ctor;
  uint32_t ctor_count;
  uint64_t universe; /* the largest universe of a constructor field */
} FamilyInfo;

typedef struct {
  const char *name;
  Origin origin;
  const Core *body;
  const Core *signature;
  const Value *type;
  const Value *value; /* computed when first used */
} DefInfo;

/* The checked program and the evaluation state. No global state: every
   function gets this context. */
typedef struct {
  Arena *arena;
  Diag *diag;
  const char *def; /* the current definition, for diagnostics */
  DefInfo *defs;
  uint32_t def_count;
  uint32_t def_cap;
  FamilyInfo *families;
  uint32_t family_count;
  uint32_t family_cap;
  CtorInfo *ctors;
  uint32_t ctor_count;
  uint32_t ctor_cap;
  unsigned depth;
  uint64_t fuel;
  GovActive gov;
  int gov_snapshot;
} Machine;

/* Each function returns NULL (or 0) after a diagnostic. A NULL input gives a
   NULL result, so a caller can test once at the end. */
const Value *val_nat(Machine *m, uint64_t n);
const Value *val_word(Machine *m, uint64_t sort, const U256 *word);
const Value *val_var(Machine *m, uint32_t level);
const Value *val_univ(Machine *m, uint64_t level);
const Value *val_op(Machine *m, ValKind kind, Op op, uint32_t inst, uint32_t field, const Value *const *args, uint32_t argc);
const Value *val_make(Machine *m, Op op, uint32_t inst, uint32_t argc, const Value *a, const Value *b, const Value *c);
/* A non-dependent function type. */
const Value *val_arrow(Machine *m, const Value *dom, const Value *cod);
const Value *val_closure(Machine *m, ValKind kind, const char *name, const Value *dom, const Env *env, const Core *body);
int val_is(const Value *v, Op op);
const Env *env_push(Machine *m, const Env *env, const Value *value);
const Value *def_value(Machine *m, uint32_t index);
const Value *eval_core(Machine *m, const Env *env, const Core *core);
const Value *apply_value(Machine *m, const Value *fn, const Value *arg);
/* The body of a LAM, PI or SIGMA value at ARG. */
const Value *closure_apply(Machine *m, const Value *binder, const Value *arg);
/* 1 when A and B have the same normal form. LEVEL is the next free level. */
int conv_values(Machine *m, uint32_t level, const Value *a, const Value *b);
const Core *quote_value(Machine *m, uint32_t level, const Value *v);
/* Writes V in the surface syntax. NAMES gives the names of the levels below
   NAME_COUNT. Returns 1 for a complete rendering, 0 on truncation or error. */
int value_print(Machine *m, const char *const *names, uint32_t name_count, const Value *v, char *buf, size_t cap);
const char *op_name(const Machine *m, Op op, uint32_t inst, uint32_t field);

#endif
