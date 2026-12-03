/* The interface of a target back end. SHARED by the tcc kits. Each kit
   links one file that defines these names: src/wasm.c or src/evm.c. Shared
   files get each target fact from here, never from #ifdef. */
#ifndef LANG_TARGET_H
#define LANG_TARGET_H

#include <stdio.h>

#include "ir.h"

typedef enum {
  TARGET_PART_MAIN,    /* Wasm: the module bytes. EVM: creation code, hex. */
  TARGET_PART_RUNTIME, /* Wasm: the module bytes. EVM: runtime code, hex. */
  TARGET_PART_METER    /* Wasm: the module bytes with the meter (S4 U2). */
} TargetPart;

extern const char target_name[];

/* Writes one `langc abi` line for FN: the name, then target data (EVM: the
   selector). Returns 1, or 0 after a message on ERR. */
int target_abi_line(const IrFunc *fn, FILE *out, FILE *err);

/* Writes PART of the target for PROG. Returns 1, or 0 after a message on ERR. */
int target_write(const IrProgram *prog, TargetPart part, FILE *out, FILE *err);

/* `langc scan`: lists each trap opcode site of the built module at PATH on
   OUT, then one count line for each opcode. Returns the exit status: 0 for no
   trap opcode, 1 for one or more, 2 after a message on ERR (IO or decode). */
int target_scan(const char *path, FILE *out, FILE *err);

#endif
