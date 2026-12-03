/* Compile-time governance chain validation (S5 U3, Q-S5-1 (a), Q-S1-3 (a)). */
#ifndef LANG_FRONT_GOV_H
#define LANG_FRONT_GOV_H

#include <stddef.h>
#include <stdint.h>

#include "front/ast.h"
#include "front/base.h"

enum {
  GOV_MAX_CHAIN = 256,
  GOV_MAX_MEMBERS = 64,
  GOV_MAX_PARAMS = 64,
  /* S5 U4a (D3): persistent governance slot in Wasm linear memory (bytes 0..2231). */
  GOV_W_EPOCH = 0,
  GOV_W_RULESET = 1,
  GOV_W_RULESETS = 2,
  GOV_W_PARAM_COUNT = 3,
  GOV_W_T = 4,
  GOV_W_N = 5,
  GOV_AT_ZERO = 48,
  GOV_AT_PARAMS = 80,
  GOV_AT_HASH = 2128,
  GOV_AT_GROUP = 2160,
  GOV_AT_MEMBERS_HASH = 2200,
  GOV_SLOT_BYTES = 2232
};

/* The active governance state at the tip of a validated chain. */
typedef struct {
  int governed;           /* 0: no constitution */
  uint64_t epoch;
  uint64_t ruleset;
  uint64_t rulesets;
  uint64_t t;
  uint64_t n;
  const U256 *params;
  size_t param_count;
  unsigned char hash[32]; /* constitution_hash of the last link */
  unsigned char group[33];
  unsigned char members_hash[32];
} GovActive;

/* Validates LINKS[0..COUNT-1] in order and fills OUT.
   Returns 1 on success (including COUNT == 0, with governed = 0),
   or 0 after recording a REFUSE_GOV diagnostic. */
int gov_check(const GovLink *links, size_t count, GovActive *out, Diag *diag);

#endif
