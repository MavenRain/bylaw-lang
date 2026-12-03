/* Compile-time governance chain check (S5 U3, D4). */
#include <string.h>

#include "front/frost.h"
#include "front/gov.h"
#include "front/secp256k1.h"

static void u256_to_be(unsigned char out[32], const U256 *w) {
  for (size_t k = 0; k < 4u; k++) {
    uint64_t limb = w->limb[3u - k];
    for (size_t b = 0; b < 8u; b++)
      out[k * 8u + b] = (unsigned char)((limb >> (56u - 8u * b)) & 0xffu);
  }
}

int gov_check(const GovLink *links, size_t count, GovActive *out, Diag *diag) {
  memset(out, 0, sizeof *out);
  if (count == 0u)
    return 1;
  if (count > GOV_MAX_CHAIN) {
    return diag_fail(diag, "REFUSE_GOV", NULL,
                     "chain has %zu links; a chain holds 256 links at most: start a new genesis",
                     count);
  }
  uint64_t rulesets = 0;
  uint64_t prev_epoch = 0;
  unsigned char prev_hash[FROST_HASH_BYTES];
  unsigned char prev_group[FROST_POINT_BYTES];
  memset(prev_hash, 0, sizeof prev_hash);
  memset(prev_group, 0, sizeof prev_group);

  for (size_t i = 0; i < count; i++) {
    const GovLink *lk = &links[i];
    if (i == 0u && !lk->is_genesis) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: amendment without constitution; declare one constitution before the first amendment; later changes are amendments",
                       lk->line);
    }
    if (i > 0u && lk->is_genesis) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: duplicate constitution; declare one constitution before the first amendment; later changes are amendments",
                       lk->line);
    }
    if (i == 0u)
      rulesets = lk->rulesets;
    if (lk->t < 2u) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: threshold %llu is below 2; use threshold 2 or more (RFC 9591 MIN_PARTICIPANTS)",
                       lk->line, (unsigned long long)lk->t);
    }
    if (lk->t > lk->n) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: threshold %llu exceeds member count %zu; the threshold must not exceed the member count",
                       lk->line, (unsigned long long)lk->t, lk->n);
    }
    if (lk->t <= lk->n / 2u) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: threshold %llu is not a strict majority of %zu; raise the threshold to n / 2 + 1 or more",
                       lk->line, (unsigned long long)lk->t, lk->n);
    }
    if (lk->n > GOV_MAX_MEMBERS) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: %zu members exceeds limit 64; use 64 members or fewer",
                       lk->line, lk->n);
    }
    G1 pt;
    if (!secp_decompress(&pt, lk->group)) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: invalid group public key; use a SEC1 compressed secp256k1 point: prefix 02 or 03, x on the curve",
                       lk->line);
    }
    for (size_t j = 0; j < lk->n; j++) {
      if (!secp_decompress(&pt, lk->members + j * FROST_POINT_BYTES)) {
        return diag_fail(diag, "REFUSE_GOV", NULL,
                         "line %d: invalid member %zu public key; use a SEC1 compressed secp256k1 point: prefix 02 or 03, x on the curve",
                         lk->line, j + 1u);
      }
    }
    for (size_t j = 0; j < lk->n; j++) {
      for (size_t k = j + 1u; k < lk->n; k++) {
        if (memcmp(lk->members + j * FROST_POINT_BYTES,
                   lk->members + k * FROST_POINT_BYTES, FROST_POINT_BYTES) == 0) {
          return diag_fail(diag, "REFUSE_GOV", NULL,
                           "line %d: duplicate member key at positions %zu and %zu; list each member key once",
                           lk->line, j + 1u, k + 1u);
        }
      }
    }
    if (rulesets < 1u || lk->ruleset >= rulesets) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: ruleset %llu out of range for rulesets %llu; use a rule set id below rulesets K",
                       lk->line, (unsigned long long)lk->ruleset, (unsigned long long)rulesets);
    }
    if (lk->param_count > GOV_MAX_PARAMS) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: %zu params exceeds limit 64; write each param as a U256 literal (suffix u); 64 params at most",
                       lk->line, lk->param_count);
    }
    unsigned char param_bytes[GOV_MAX_PARAMS * 32u];
    for (size_t j = 0; j < lk->param_count; j++) {
      if (lk->param_sorts[j] != WORD_U256) {
        return diag_fail(diag, "REFUSE_GOV", NULL,
                         "line %d: param %zu is not a U256 literal; write each param as a U256 literal (suffix u); 64 params at most",
                         lk->line, j);
      }
      u256_to_be(param_bytes + j * 32u, &lk->params[j]);
    }
    if (i == 0u && lk->epoch != 0u) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: constitution epoch is %llu; the constitution has epoch 0; an amendment epoch is the previous epoch + 1 (expected 0)",
                       lk->line, (unsigned long long)lk->epoch);
    }
    if (i > 0u && (prev_epoch == UINT64_MAX || lk->epoch != prev_epoch + 1u)) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: amendment epoch is %llu; the constitution has epoch 0; an amendment epoch is the previous epoch + 1 (expected %llu)",
                       lk->line, (unsigned long long)lk->epoch, (unsigned long long)(prev_epoch + 1u));
    }

    unsigned char mh[FROST_HASH_BYTES];
    unsigned char ch[FROST_HASH_BYTES];
    if (!frost_members_hash(mh, lk->members, (uint32_t)lk->n) ||
        !frost_constitution_hash(ch, lk->epoch, (uint32_t)lk->t, (uint32_t)lk->n,
                                 lk->group, mh, lk->ruleset,
                                 lk->param_count > 0u ? param_bytes : NULL,
                                 (uint32_t)lk->param_count)) {
      return diag_fail(diag, "REFUSE_GOV", NULL,
                       "line %d: failed to compute canonical governance hash", lk->line);
    }
    if (i > 0u) {
      unsigned char am[FROST_HASH_BYTES];
      frost_amend_msg(am, prev_hash, lk->epoch, ch);
      if (!frost_verify(prev_group, am, FROST_HASH_BYTES, lk->sig)) {
        return diag_fail(diag, "REFUSE_GOV", NULL,
                         "line %d: invalid FROST signature for epoch %llu; sign amend_msg with langc frost under the group key of epoch %llu; langc frost amend-msg prints the message",
                         lk->line, (unsigned long long)lk->epoch, (unsigned long long)prev_epoch);
      }
    }
    prev_epoch = lk->epoch;
    memcpy(prev_hash, ch, FROST_HASH_BYTES);
    memcpy(prev_group, lk->group, FROST_POINT_BYTES);
    memcpy(out->members_hash, mh, FROST_HASH_BYTES);
  }

  const GovLink *last = &links[count - 1u];
  out->governed = 1;
  out->epoch = last->epoch;
  out->ruleset = last->ruleset;
  out->rulesets = rulesets;
  out->t = last->t;
  out->n = (uint64_t)last->n;
  out->params = last->params;
  out->param_count = last->param_count;
  memcpy(out->hash, prev_hash, FROST_HASH_BYTES);
  memcpy(out->group, last->group, FROST_POINT_BYTES);
  return 1;
}
