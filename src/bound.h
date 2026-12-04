/* The allocation bound pass (S3 U4). See bound.c. */
#ifndef LANG_BOUND_H
#define LANG_BOUND_H

#include <stdint.h>

#include "ir.h"

/* 1 GiB, the arena limit of langc eval. */
#define IR_HEAP_LIMIT ((uint64_t)1 << 30)
#define IR_COST_LIMIT ((uint64_t)1 << 32) /* S4 U1: the steps limit of one call */
#define IR_UNROLL_CAP ((uint64_t)16)      /* S4 U5 (Q-S4-3 (a), Q-S4-U5-2 (a)): max loop count to unroll for cells */

typedef enum {
  IR_HEAP_BOUND_OK,   /* *bytes is the bound */
  IR_HEAP_BOUND_NONE, /* no constant bound, or a bound above the limit: *why is the reason */
  IR_HEAP_BOUND_OOM
} IrHeapBound;

IrHeapBound ir_heap_bound(const IrFunc *fn, uint64_t limit, uint64_t *bytes, const char **why);
IrHeapBound ir_cost_bound(const IrFunc *fn, uint64_t limit, uint64_t *steps, const char **why);
uint32_t ir_call_depth(const IrFunc *fn);

#endif
