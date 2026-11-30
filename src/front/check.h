/* The type checker, the refusals R1-R4 and the eval command. SHARED by the
   tcc kits. */
#ifndef LANG_FRONT_CHECK_H
#define LANG_FRONT_CHECK_H

#include "front/core.h"

#define ENTRY_PARAMS_MAX 16u

/* An entry: a program definition of type Nat, Flag, or a function of Nat and
   Flag arguments to a Nat or Flag result. */
typedef struct {
  uint32_t param_count;
  int param_flag[ENTRY_PARAMS_MAX];
  int result_flag;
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
   for each open obligation of natAdd, natMul, u256Add and toNat. Returns 1. */
int check_obligations(Machine *m, FILE *out);
/* bylaw-lang S2 U5: the same pass in refuse mode. The first open obligation
   gives the diagnostic `REFUSE_TRAP: DEF: OP: open: HINT`. Returns 1, or 0
   after that diagnostic. */
int check_traps(Machine *m);

#endif
