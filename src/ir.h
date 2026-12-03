/* The first-order IR between the front end and a target. SHARED by the tcc
   kits.

   Each value is one unsigned 64-bit word: a Nat, a Flag (0 or 1), a
   constructor tag, or a heap address. Locals are numbered from 0. The
   parameters of an entry are locals 0 to param_count - 1. A heap block is a
   run of words. A target sets its own word width in memory (Wasm: 8 bytes,
   EVM: 32 bytes) and resets its bump allocator at each call.

   No statement and no expression traps (rule R1: the checker refuses each
   open trap obligation). A lowered value is one word. ADD and MUL wrap;
   ADD_CARRY and MUL_CARRY give 1 on an overflow (the fit tests). A heap
   block is word 0 = the tag, then the word of field K at 1 + K. A word
   value (U256 or Addr, S3 U6a) is the address of a block of four words
   with no tag word: word K is limb K, limb 0 the least significant. */
#ifndef LANG_IR_H
#define LANG_IR_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
  IR_SCALAR_NAT,
  IR_SCALAR_FLAG,
  IR_SCALAR_U256, /* S3 U6a part c: a word is the pointer to its block; a word */
  IR_SCALAR_ADDR  /* parameter is four i64 limbs in Wasm (Q-S3-14) */
} IrScalar;

typedef enum {
  IR_OP_ADD,       /* the sum modulo 2^64 */
  IR_OP_SUB,       /* truncates at 0 */
  IR_OP_MUL,       /* the product modulo 2^64 */
  IR_OP_EQ,        /* 1 when equal, else 0 */
  IR_OP_LE,        /* 1 when left <= right, else 0 */
  IR_OP_ADD_CARRY, /* 1 when the sum is larger than 2^64 - 1, else 0 */
  IR_OP_MUL_CARRY, /* 1 when the product is larger than 2^64 - 1, else 0 */
  IR_OP_MUL_HIGH   /* the high 64 bits of the 128-bit product (S3 U6b) */
} IrOp;

typedef enum {
  IR_EXPR_CONST,  /* value */
  IR_EXPR_LOCAL,  /* local */
  IR_EXPR_BINARY, /* op left right */
  IR_EXPR_LOAD,   /* word number field of the block at address left */
  IR_EXPR_CELLS   /* the count of the heap words in use, divided by 3: the heap
                     holds no more blocks of 3 words (the fuel of a list walk) */
} IrExprKind;

typedef struct IrExpr IrExpr;
struct IrExpr {
  IrExprKind kind;
  uint64_t value;
  uint32_t local;
  IrOp op;
  uint32_t field;
  const IrExpr *left;
  const IrExpr *right;
};

typedef struct IrStmt IrStmt;

typedef struct {
  const IrStmt *const *items;
  size_t count;
} IrBlock;

typedef enum {
  IR_STMT_SET,    /* local := expr */
  IR_STMT_ALLOC,  /* local := address of a new block; word k := fields[k] */
  IR_STMT_IF,     /* expr != 0: body, else: otherwise */
  IR_STMT_SWITCH, /* run arms[expr]; a value above arm_count - 1 runs the last arm */
  IR_STMT_REPEAT, /* counter := expr, then run body counter times */
  IR_STMT_WHILE,  /* counter := expr; run body while counter > 0 and local != 0,
                     counter decreasing by 1 at each run; body sets local */
  IR_STMT_RETURN  /* return expr; with field_count 1 (an Entry result, S4 U3b), fields[0] is the status */
} IrStmtKind;

struct IrStmt {
  IrStmtKind kind;
  uint32_t local;
  uint32_t counter;
  const IrExpr *expr;
  const IrExpr *const *fields;
  size_t field_count;
  IrBlock body;
  IrBlock otherwise;
  const IrBlock *arms;
  size_t arm_count;
};

/* S4 U3b: the result form of an entry: a scalar value, or an `Entry A`
   value, whose RETURN gives the status too. */
typedef enum {
  IR_RESULT_VALUE,
  IR_RESULT_ENTRY
} IrResultForm;

/* One exported entry. The body block ends in RETURN on each path. */
typedef struct {
  const char *name;
  const IrScalar *params;
  size_t param_count;
  IrScalar result;
  IrResultForm form;    /* S4 U3b */
  uint32_t local_count; /* includes the parameters */
  IrBlock body;
  uint64_t heap_bytes; /* an upper bound of the heap bytes of one call (src/bound.c) */
  uint64_t steps;      /* an upper bound of the IR steps of one call (src/bound.c, S4 U1) */
} IrFunc;

typedef struct {
  const IrFunc *funcs;
  size_t func_count;
  const unsigned char *data; /* S5 U4a: Section 11 persistent governance slot, or NULL */
  uint64_t heap_base;        /* S5 U4a: slot byte length (multiple of 8), 0 without governance */
} IrProgram;

#endif
