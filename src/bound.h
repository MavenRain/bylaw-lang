/* The allocation bound pass (S3 U4). See bound.c. */
#ifndef LANG_BOUND_H
#define LANG_BOUND_H

#include <stdint.h>

#include "ir.h"

/* 1 GiB, the arena limit of langc eval. */
#define IR_HEAP_LIMIT ((uint64_t)1 << 30)

typedef enum {
  IR_HEAP_BOUND_OK,   /* *bytes is the bound */
  IR_HEAP_BOUND_NONE, /* no constant bound, or a bound above the limit: *why is the reason */
  IR_HEAP_BOUND_OOM
} IrHeapBound;

IrHeapBound ir_heap_bound(const IrFunc *fn, uint64_t limit, uint64_t *bytes, const char **why);

#endif
