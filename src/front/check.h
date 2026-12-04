/* The type checker, the refusals R1-R4 and the eval command. SHARED by the
   tcc kits. */
#ifndef LANG_FRONT_CHECK_H
#define LANG_FRONT_CHECK_H

#include "front/core.h"

#define ENTRY_PARAMS_MAX 16u

/* The kind of an entry parameter or result (S3 U6a part c: U256 and Addr
   too, Q-S3-14). */
typedef enum {
  ENTRY_NAT,
  ENTRY_FLAG,
  ENTRY_U256,
  ENTRY_ADDR
} EntryKind;

/* S4 U3b: the result form of an entry: a value, or an `Entry A` value (the
   status 0 ok, 1 refused or 2 underfunded, Q-S4-5). */
typedef enum {
  RESULT_VALUE,
  RESULT_ENTRY,
  RESULT_HOOK /* S6 U5 (Q-S6-4 (a)): Entry (Prod State (List Out)) */
} ResultForm;

/* S6 U5 (Q-S6-4 (a)): opt-in contract entry shape for stateful programs. */
typedef enum {
  CONTRACT_NONE,
  CONTRACT_VIEW,
  CONTRACT_HOOK
} ContractKind;

/* An entry: a program definition of type Nat, Flag, U256 or Addr, or a
   function of such arguments to such a result. S4 U3b: the result can also
   be `Entry A` with A such a type. */
typedef struct {
  uint32_t param_count;
  EntryKind param_kind[ENTRY_PARAMS_MAX];
  EntryKind result_kind;
  ResultForm result_form;
  ContractKind contract; /* S6 U5: CONTRACT_NONE for plain entries */
} Entry;

/* Checks the domain declarations, then the program, into M. Returns 1, or 0
   after a diagnostic. */
int check_program(Arena *arena, const DeclList *decls, Machine *m, Diag *diag);
/* Returns 1 when TYPE is the type of an entry. */
int entry_of(Machine *m, const Value *type, Entry *out);
/* Evaluates the definition NAME on ARGS and prints the result. Returns 0, 1
   after a diagnostic, or 2 after an EVAL_ARGS diagnostic. */
int eval_command(Machine *m, const char *name, char *const *args, int arg_count, FILE *out, FILE *err);
/* bylaw-lang S2 U1b: the interval pass over each definition with a body (the
   domain ones too since S2 U5). Prints one line `DEF: OP: open: HINT` on OUT
   for each open obligation of natAdd, natMul, u256Add, u256Mul and toNat. Returns 1. */
int check_obligations(Machine *m, FILE *out);
/* bylaw-lang S2 U5: the same pass in refuse mode. The first open obligation
   gives the diagnostic `REFUSE_TRAP: DEF: OP: open: HINT`. Returns 1, or 0
   after that diagnostic. */
int check_traps(Machine *m);

#endif
