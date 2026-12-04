/* Zero-trap Wasm MVP Keccak-256, BN254 G1, and bLSAG core (S6 U1/U2,
   Q-S6-1 (a), Q-S6-2 (a)).

   Emits 17 self-contained Wasm MVP functions (keccak_f, keccak_hash2, fe_lt,
   fe_neg, blsag_reduce, bn254_on_curve, bn254_to_affine, bn254_add,
   bn254_mul, bn254_hp_at, blsag_key, blsag_digest, blsag_challenge,
   blsag_nonce, blsag_link, blsag_sign_at, blsag_verify_at) calling the shared
   Montgomery CIOS fe_* and a = 0 Jacobian ec0_* functions of src/wasm_frost.c.
   Zero trap opcodes (per src/scan.c TRAPS) and fixed 8-aligned linear memory. */
#include "wasm_bn254.h"
#include "wasm_emit.h"

#include <stdlib.h>
#include <string.h>

#include "front/blsag.h"
#include "front/bn254.h"

/* --- Dual-base context and argument helpers --- */

typedef struct {
  WfBuf *b;
  uint32_t bn_fbase;
  uint32_t wf_fbase;
  uint32_t wf_mbase;
  uint32_t bn_mbase;
} WbCtx;

enum {
  WBA_LOC = 0,
  WBA_WF_MEM = 1,
  WBA_BN_MEM = 2,
  WBA_IMM = 3
};

typedef struct {
  int kind;
  uint32_t v;
  uint32_t off;
} WbArg;

static WbArg WAL(uint32_t loc) {
  WbArg a = {WBA_LOC, loc, 0};
  return a;
}

static WbArg WALO(uint32_t loc, uint32_t off) {
  WbArg a = {WBA_LOC, loc, off};
  return a;
}

static WbArg WAWF(uint32_t off) {
  WbArg a = {WBA_WF_MEM, 0, off};
  return a;
}

static WbArg WABN(uint32_t off) {
  WbArg a = {WBA_BN_MEM, 0, off};
  return a;
}

static WbArg WAI(uint32_t imm) {
  WbArg a = {WBA_IMM, imm, 0};
  return a;
}

static void wb_push(const WbCtx *c, WbArg x) {
  if (x.kind == WBA_LOC) {
    lget(c->b, x.v);
    if (x.off != 0) {
      i32c(c->b, (int32_t)x.off);
      op(c->b, OP_I32_ADD);
    }
  } else if (x.kind == WBA_WF_MEM) {
    i32c(c->b, (int32_t)(c->wf_mbase + x.off));
  } else if (x.kind == WBA_IMM) {
    i32c(c->b, (int32_t)x.v);
  } else {
    i32c(c->b, (int32_t)(c->bn_mbase + x.off));
  }
}

static void call_wf1(const WbCtx *c, uint32_t fn, WbArg a0) {
  wb_push(c, a0);
  op_u(c->b, OP_CALL, c->wf_fbase + fn);
}

static void call_wf2(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1) {
  wb_push(c, a0);
  wb_push(c, a1);
  op_u(c->b, OP_CALL, c->wf_fbase + fn);
}

static void call_wf3(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1, WbArg a2) {
  wb_push(c, a0);
  wb_push(c, a1);
  wb_push(c, a2);
  op_u(c->b, OP_CALL, c->wf_fbase + fn);
}

static void call_wf4(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1, WbArg a2, WbArg a3) {
  wb_push(c, a0);
  wb_push(c, a1);
  wb_push(c, a2);
  wb_push(c, a3);
  op_u(c->b, OP_CALL, c->wf_fbase + fn);
}

static void call_bn1(const WbCtx *c, uint32_t fn, WbArg a0) {
  wb_push(c, a0);
  op_u(c->b, OP_CALL, c->bn_fbase + fn);
}

static void call_bn2(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1) {
  wb_push(c, a0);
  wb_push(c, a1);
  op_u(c->b, OP_CALL, c->bn_fbase + fn);
}

static void call_bn3(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1, WbArg a2) {
  wb_push(c, a0);
  wb_push(c, a1);
  wb_push(c, a2);
  op_u(c->b, OP_CALL, c->bn_fbase + fn);
}

static void call_bn7(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1, WbArg a2,
                     WbArg a3, WbArg a4, WbArg a5, WbArg a6) {
  wb_push(c, a0);
  wb_push(c, a1);
  wb_push(c, a2);
  wb_push(c, a3);
  wb_push(c, a4);
  wb_push(c, a5);
  wb_push(c, a6);
  op_u(c->b, OP_CALL, c->bn_fbase + fn);
}

static void call_bn9(const WbCtx *c, uint32_t fn, WbArg a0, WbArg a1, WbArg a2,
                     WbArg a3, WbArg a4, WbArg a5, WbArg a6, WbArg a7, WbArg a8) {
  wb_push(c, a0);
  wb_push(c, a1);
  wb_push(c, a2);
  wb_push(c, a3);
  wb_push(c, a4);
  wb_push(c, a5);
  wb_push(c, a6);
  wb_push(c, a7);
  wb_push(c, a8);
  op_u(c->b, OP_CALL, c->bn_fbase + fn);
}

/* --- WB0: keccak_f(st) -> () --- */

static void emit_keccak_f(const WbCtx *c) {
  static const unsigned ROT[24] = {
    1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14,
    27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44
  };
  static const unsigned LANE[24] = {
    10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4,
    15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1
  };
  WfBuf *b = c->b;
  /* Locals: 0=st (i32), 1=rnd (i32), 2..26=S[0..24] (i64),
     27..31=C[0..4] (i64), 32=T (i64). */
  enum { L_ST = 0, L_RND = 1, L_S0 = 2, L_C0 = 27, L_T = 32 };
  put_locals(b, 1, 31);

  for (unsigned i = 0; i < 25u; i++) {
    lget(b, L_ST);
    ld64(b, i * 8u);
    lset(b, L_S0 + i);
  }

  i32c(b, 0);
  lset(b, L_RND);
  lp(b);

  /* Theta: column parities and diffusion. */
  for (unsigned x = 0; x < 5u; x++) {
    lget(b, L_S0 + x);
    lget(b, L_S0 + x + 5u); op(b, OP_I64_XOR);
    lget(b, L_S0 + x + 10u); op(b, OP_I64_XOR);
    lget(b, L_S0 + x + 15u); op(b, OP_I64_XOR);
    lget(b, L_S0 + x + 20u); op(b, OP_I64_XOR);
    lset(b, L_C0 + x);
  }
  for (unsigned x = 0; x < 5u; x++) {
    lget(b, L_C0 + ((x + 4u) % 5u));
    lget(b, L_C0 + ((x + 1u) % 5u));
    i64c(b, 1);
    op(b, OP_I64_ROTL);
    op(b, OP_I64_XOR);
    lset(b, L_T);
    for (unsigned y = 0; y < 25u; y += 5u) {
      lget(b, L_S0 + y + x);
      lget(b, L_T);
      op(b, OP_I64_XOR);
      lset(b, L_S0 + y + x);
    }
  }

  /* Rho and pi walk (unrolled with immediate lanes and rotations). */
  lget(b, L_S0 + 1u);
  lset(b, L_C0); /* carried */
  for (unsigned step = 0; step < 24u; step++) {
    lget(b, L_S0 + LANE[step]);
    lset(b, L_C0 + 1u); /* next */
    lget(b, L_C0);
    i64c(b, (int64_t)ROT[step]);
    op(b, OP_I64_ROTL);
    lset(b, L_S0 + LANE[step]);
    lget(b, L_C0 + 1u);
    lset(b, L_C0);
  }

  /* Chi: row-wise nonlinear step, ~x = x ^ -1. */
  for (unsigned y = 0; y < 25u; y += 5u) {
    for (unsigned x = 0; x < 5u; x++) {
      lget(b, L_S0 + y + x);
      lset(b, L_C0 + x);
    }
    for (unsigned x = 0; x < 5u; x++) {
      lget(b, L_C0 + x);
      lget(b, L_C0 + ((x + 1u) % 5u));
      i64c(b, -1);
      op(b, OP_I64_XOR);
      lget(b, L_C0 + ((x + 2u) % 5u));
      op(b, OP_I64_AND);
      op(b, OP_I64_XOR);
      lset(b, L_S0 + y + x);
    }
  }

  /* Iota: S[0] ^= RC[rnd]. */
  lget(b, L_S0);
  lget(b, L_RND);
  i32c(b, 3);
  op(b, OP_I32_SHL);
  ld64(b, c->bn_mbase + WB_OFF_KEC_RC);
  op(b, OP_I64_XOR);
  lset(b, L_S0);

  lget(b, L_RND);
  i32c(b, 1);
  op(b, OP_I32_ADD);
  ltee(b, L_RND);
  i32c(b, 24);
  op(b, OP_I32_LT_U);
  brif(b, 0);
  end(b);

  for (unsigned i = 0; i < 25u; i++) {
    lget(b, L_ST);
    lget(b, L_S0 + i);
    st64(b, i * 8u);
  }
  end(b);
}

/* --- WB1: keccak_hash2(out, a, b) -> () --- */

static void emit_keccak_hash2(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_I = 3 };
  put_locals(b, 1, 0);

  /* Pack LE words a, b into 64 BE bytes at KEC_IN. */
  i32c(b, 0);
  lset(b, L_I);
  lp(b);
  lget(b, L_I);
  lget(b, L_A); i32c(b, 31); lget(b, L_I); op(b, OP_I32_SUB); op(b, OP_I32_ADD); ld8(b, 0);
  st8(b, c->bn_mbase + WB_OFF_KEC_IN);

  lget(b, L_I);
  lget(b, L_B); i32c(b, 31); lget(b, L_I); op(b, OP_I32_SUB); op(b, OP_I32_ADD); ld8(b, 0);
  st8(b, c->bn_mbase + WB_OFF_KEC_IN + 32u);

  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Load lanes 0..7 from KEC_IN into KEC_ST. */
  i32c(b, 0);
  lset(b, L_I);
  lp(b);
  lget(b, L_I);
  lget(b, L_I); ld64(b, c->bn_mbase + WB_OFF_KEC_IN);
  st64(b, c->bn_mbase + WB_OFF_KEC_ST);
  lget(b, L_I); i32c(b, 8); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 64); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Zero lanes 8..24 of KEC_ST. */
  lp(b);
  lget(b, L_I);
  i64c(b, 0);
  st64(b, c->bn_mbase + WB_OFF_KEC_ST);
  lget(b, L_I); i32c(b, 8); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 200); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* Keccak-256 pad (rate 136): 0x01 at offset 64 (lane 8), 0x80 at 135 (lane 16 bit 63). */
  i32c(b, 0);
  i64c(b, 1);
  st64(b, c->bn_mbase + WB_OFF_KEC_ST + 64u);

  i32c(b, 0);
  i64c(b, 1);
  i64c(b, 63);
  op(b, OP_I64_SHL);
  st64(b, c->bn_mbase + WB_OFF_KEC_ST + 128u);

  call_bn1(c, WB_FN_KECCAK_F, WABN(WB_OFF_KEC_ST));

  /* Unpack 32 BE digest bytes from KEC_ST into LE word out. */
  i32c(b, 0);
  lset(b, L_I);
  lp(b);
  lget(b, L_OUT); lget(b, L_I); op(b, OP_I32_ADD);
  i32c(b, 31); lget(b, L_I); op(b, OP_I32_SUB); ld8(b, c->bn_mbase + WB_OFF_KEC_ST);
  st8(b, 0);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  end(b);
}

/* --- WB2: fe_lt(a, b) -> i32 (plain 8-limb unsigned a < b) --- */

static void emit_fe_lt(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_A = 0, L_B = 1, L_J = 2, L_AV = 3, L_BV = 4, L_RES = 5 };
  put_locals(b, 4, 0);

  i32c(b, 0); lset(b, L_RES);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_A); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0); lset(b, L_AV);
  lget(b, L_B); lget(b, L_J); op(b, OP_I32_ADD); ld32(b, 0); lset(b, L_BV);
  lget(b, L_AV); lget(b, L_BV); op(b, OP_I32_LT_U);
  lget(b, L_RES);
  lget(b, L_AV); lget(b, L_BV); op(b, OP_I32_NE);
  sel(b);
  lset(b, L_RES);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  lget(b, L_RES);
  end(b);
}

/* --- WB3: fe_neg(out, a, mod) -> () --- */

static void emit_fe_neg(const WbCtx *c) {
  enum { L_OUT = 0, L_A = 1, L_MOD = 2 };
  put_locals(c->b, 0, 0);
  call_wf4(c, WF_FN_FE_SUB, WAL(L_OUT), WAWF(WF_OFF_ZERO), WAL(L_A), WAL(L_MOD));
  end(c->b);
}

/* --- WB4: blsag_reduce(out, x) -> () (x mod BN254_FR, 6 fixed rounds) --- */

static void emit_blsag_reduce(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_X = 1, L_R = 2, L_J = 3, L_KEEP = 4, L_BOR = 5, L_S = 6 };
  put_locals(b, 3, 2);

  call_wf2(c, WF_FN_FE_COPY, WAL(L_OUT), WAL(L_X));

  i32c(b, 0); lset(b, L_R);
  lp(b);
  i64c(b, 0); lset(b, L_BOR);
  i32c(b, 0); lset(b, L_J);
  lp(b);
  lget(b, L_OUT); lget(b, L_J); op(b, OP_I32_ADD); ld64u32(b, 0);
  lget(b, L_J); ld64u32(b, c->bn_mbase + WB_OFF_MOD_FR);
  op(b, OP_I64_SUB);
  lget(b, L_BOR); op(b, OP_I64_SUB);
  lset(b, L_S);
  lget(b, L_J); lget(b, L_S); st64u32(b, c->bn_mbase + WB_OFF_RED);
  lget(b, L_S); i64c(b, 63); op(b, OP_I64_SHR_U); lset(b, L_BOR);
  lget(b, L_J); i32c(b, 4); op(b, OP_I32_ADD); ltee(b, L_J);
  i32c(b, 32); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  lget(b, L_BOR); op(b, OP_I32_WRAP_I64); op(b, OP_I32_EQZ); lset(b, L_KEEP);
  call_wf4(c, WF_FN_FE_SELECT, WAL(L_OUT), WABN(WB_OFF_RED), WAL(L_OUT), WAL(L_KEEP));

  lget(b, L_R); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_R);
  i32c(b, 6); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  end(b);
}

/* --- WB5: bn254_on_curve(x, y) -> i32 --- */

static void emit_bn254_on_curve(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_X = 0, L_Y = 1 };
  enum {
    OC_XM = WB_OFF_OC + 0,
    OC_YM = WB_OFF_OC + 32,
    OC_LHS = WB_OFF_OC + 64,
    OC_RHS = WB_OFF_OC + 96
  };
  put_locals(b, 0, 0);

  /* Infinity (0, 0) is on the curve. */
  call_wf1(c, WF_FN_FE_IS_ZERO, WAL(L_X));
  call_wf1(c, WF_FN_FE_IS_ZERO, WAL(L_Y));
  op(b, OP_I32_AND);
  if_v(b);
  i32c(b, 1);
  ret(b);
  end(b);

  /* Coordinates must be canonical (< p). */
  call_bn2(c, WB_FN_FE_LT, WAL(L_X), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_FE_LT, WAL(L_Y), WABN(WB_OFF_MOD_FP));
  op(b, OP_I32_AND);
  op(b, OP_I32_EQZ);
  if_v(b);
  i32c(b, 0);
  ret(b);
  end(b);

  call_wf4(c, WF_FN_FE_MUL, WABN(OC_XM), WAL(L_X),
           WABN(WB_OFF_MOD_FP + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(OC_YM), WAL(L_Y),
           WABN(WB_OFF_MOD_FP + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(OC_LHS), WABN(OC_YM), WABN(OC_YM), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(OC_RHS), WABN(OC_XM), WABN(OC_XM), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(OC_RHS), WABN(OC_RHS), WABN(OC_XM), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_ADD, WABN(OC_RHS), WABN(OC_RHS), WABN(WB_OFF_CURVE_B), WABN(WB_OFF_MOD_FP));
  call_wf2(c, WF_FN_FE_EQ, WABN(OC_LHS), WABN(OC_RHS));
  end(b);
}

/* --- WB6: bn254_to_affine(out, jac) -> () --- */

static void emit_bn254_to_affine(const WbCtx *c) {
  enum { L_OUT = 0, L_JAC = 1 };
  enum {
    AFF_ZI = WB_OFF_AFF + 0,
    AFF_Z2 = WB_OFF_AFF + 32,
    AFF_Z3 = WB_OFF_AFF + 64
  };
  put_locals(c->b, 0, 0);

  /* Z^(p-2) is 0 when Z == 0, so infinity maps to (0, 0) without a branch. */
  call_wf4(c, WF_FN_FE_POW, WABN(AFF_ZI), WALO(L_JAC, 64),
           WABN(WB_OFF_EXP_INV), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(AFF_Z2), WABN(AFF_ZI), WABN(AFF_ZI), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(AFF_Z3), WABN(AFF_Z2), WABN(AFF_ZI), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(AFF_Z2), WALO(L_JAC, 0), WABN(AFF_Z2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(AFF_Z3), WALO(L_JAC, 32), WABN(AFF_Z3), WABN(WB_OFF_MOD_FP));
  call_wf3(c, WF_FN_FE_TO_PLAIN, WALO(L_OUT, 0), WABN(AFF_Z2), WABN(WB_OFF_MOD_FP));
  call_wf3(c, WF_FN_FE_TO_PLAIN, WALO(L_OUT, 32), WABN(AFF_Z3), WABN(WB_OFF_MOD_FP));
  end(c->b);
}

/* Helper: convert plain affine point at SRC_LOC to Jacobian Mont at DST_OFF. */
static void emit_affine_to_jac(const WbCtx *c, uint32_t dst_off, uint32_t src_loc, uint32_t inf_loc) {
  WfBuf *b = c->b;
  call_wf1(c, WF_FN_FE_IS_ZERO, WALO(src_loc, 0));
  call_wf1(c, WF_FN_FE_IS_ZERO, WALO(src_loc, 32));
  op(b, OP_I32_AND);
  lset(b, inf_loc);
  call_wf4(c, WF_FN_FE_MUL, WABN(dst_off + 0u), WALO(src_loc, 0),
           WABN(WB_OFF_MOD_FP + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(dst_off + 32u), WALO(src_loc, 32),
           WABN(WB_OFF_MOD_FP + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_SELECT, WABN(dst_off + 64u),
           WAWF(WF_OFF_ZERO), WABN(WB_OFF_MOD_FP + WF_MOD_OFF_ONE), WAL(inf_loc));
}

/* --- WB7: bn254_add(out, a, b) -> () --- */

static void emit_bn254_add(const WbCtx *c) {
  enum { L_OUT = 0, L_A = 1, L_B = 2, L_INF = 3 };
  put_locals(c->b, 1, 0);

  emit_affine_to_jac(c, WB_OFF_ADD + 0u, L_A, L_INF);
  emit_affine_to_jac(c, WB_OFF_ADD + 96u, L_B, L_INF);
  call_wf4(c, WB_FN_EC0_ADD, WABN(WB_OFF_ADD + 192u),
           WABN(WB_OFF_ADD + 0u), WABN(WB_OFF_ADD + 96u), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_BN254_TO_AFFINE, WAL(L_OUT), WABN(WB_OFF_ADD + 192u));
  end(c->b);
}

/* --- WB8: bn254_mul(out, p, k) -> () --- */

static void emit_bn254_mul(const WbCtx *c) {
  enum { L_OUT = 0, L_P = 1, L_K = 2, L_INF = 3 };
  put_locals(c->b, 1, 0);

  emit_affine_to_jac(c, WB_OFF_MUL + 0u, L_P, L_INF);
  call_wf4(c, WB_FN_EC0_MUL, WABN(WB_OFF_MUL + 96u),
           WABN(WB_OFF_MUL + 0u), WAL(L_K), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_BN254_TO_AFFINE, WAL(L_OUT), WABN(WB_OFF_MUL + 96u));
  end(c->b);
}

/* --- WB9: bn254_hp_at(out, p, w) -> i32 --- */

static void emit_bn254_hp_at(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_P = 1, L_W = 2, L_I = 3, L_FOUND = 4, L_COND = 5 };
  enum {
    HP_H = WB_OFF_HP + 0,
    HP_K = WB_OFF_HP + 32,
    HP_XK = WB_OFF_HP + 64,
    HP_XM = WB_OFF_HP + 96,
    HP_RHS = WB_OFF_HP + 128,
    HP_S = WB_OFF_HP + 160,
    HP_S2 = WB_OFF_HP + 192,
    HP_NEG = WB_OFF_HP + 224
  };
  put_locals(b, 3, 0);

  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(HP_H), WALO(L_P, 0), WALO(L_P, 32));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(HP_H), WABN(HP_H), WAL(L_W));
  call_wf2(c, WF_FN_FE_COPY, WABN(HP_K), WAWF(WF_OFF_ZERO));

  i32c(b, 0); lset(b, L_FOUND);
  i32c(b, 0); lset(b, L_I);
  blk(b);
  lp(b);
  i32c(b, 0); lget(b, L_I); st32(b, c->bn_mbase + HP_K);
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(HP_XK), WABN(HP_H), WABN(HP_K));

  call_bn2(c, WB_FN_FE_LT, WABN(HP_XK), WABN(WB_OFF_MOD_FP));
  if_v(b);
  call_wf4(c, WF_FN_FE_MUL, WABN(HP_XM), WABN(HP_XK),
           WABN(WB_OFF_MOD_FP + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(HP_RHS), WABN(HP_XM), WABN(HP_XM), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(HP_RHS), WABN(HP_RHS), WABN(HP_XM), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_ADD, WABN(HP_RHS), WABN(HP_RHS), WABN(WB_OFF_CURVE_B), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_POW, WABN(HP_S), WABN(HP_RHS), WABN(WB_OFF_EXP_SQRT), WABN(WB_OFF_MOD_FP));
  call_wf4(c, WF_FN_FE_MUL, WABN(HP_S2), WABN(HP_S), WABN(HP_S), WABN(WB_OFF_MOD_FP));
  call_wf2(c, WF_FN_FE_EQ, WABN(HP_S2), WABN(HP_RHS));
  if_v(b);
  call_wf3(c, WF_FN_FE_TO_PLAIN, WABN(HP_S), WABN(HP_S), WABN(WB_OFF_MOD_FP));
  call_bn3(c, WB_FN_FE_NEG, WABN(HP_NEG), WABN(HP_S), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_FE_LT, WABN(HP_NEG), WABN(HP_S));
  lset(b, L_COND);
  call_wf2(c, WF_FN_FE_COPY, WALO(L_OUT, 0), WABN(HP_XK));
  call_wf4(c, WF_FN_FE_SELECT, WALO(L_OUT, 32), WABN(HP_NEG), WABN(HP_S), WAL(L_COND));
  i32c(b, 1); lset(b, L_FOUND);
  br(b, 3);
  end(b);
  end(b);

  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  i32c(b, BLSAG_HP_TRIES); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);

  lget(b, L_FOUND);
  op(b, OP_I32_EQZ);
  if_v(b);
  call_wf2(c, WF_FN_FE_COPY, WALO(L_OUT, 0), WAWF(WF_OFF_ZERO));
  call_wf2(c, WF_FN_FE_COPY, WALO(L_OUT, 32), WAWF(WF_OFF_ZERO));
  end(b);

  lget(b, L_FOUND);
  end(b);
}

/* --- WB10: blsag_key(out, iw) -> () --- */

static void emit_blsag_key(const WbCtx *c) {
  enum { L_OUT = 0, L_IW = 1 };
  put_locals(c->b, 0, 0);

  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_BK), WABN(WB_OFF_BLSAG_TAG), WAL(L_IW));
  call_bn2(c, WB_FN_BLSAG_REDUCE, WAL(L_OUT), WABN(WB_OFF_BK));
  end(c->b);
}

/* --- WB11: blsag_digest(out, ring, n) -> () --- */

static void emit_blsag_digest(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_RING = 1, L_N = 2, L_I = 3, L_PTR = 4 };
  put_locals(b, 2, 0);

  call_bn3(c, WB_FN_KECCAK_HASH2, WAL(L_OUT), WALO(L_RING, 0u), WALO(L_RING, 32u));

  i32c(b, 1); lset(b, L_I);
  lget(b, L_I); lget(b, L_N); op(b, OP_I32_LT_U);
  if_v(b);
  lp(b);
  lget(b, L_RING); lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR);
  call_bn3(c, WB_FN_KECCAK_HASH2, WAL(L_OUT), WAL(L_OUT), WALO(L_PTR, 0u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WAL(L_OUT), WAL(L_OUT), WALO(L_PTR, 32u));
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);

  end(b);
}

/* --- WB12: blsag_challenge(out, d, w, m, img, l, r) -> () --- */

static void emit_blsag_challenge(const WbCtx *c) {
  enum { L_OUT = 0, L_D = 1, L_W = 2, L_M = 3, L_IMG = 4, L_L = 5, L_R = 6 };
  put_locals(c->b, 0, 0);

  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_BLSAG_TAG), WAL(L_D));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WAL(L_W));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WAL(L_M));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_IMG, 0u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_IMG, 32u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_L, 0u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_L, 32u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_R, 0u));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(WB_OFF_CH), WABN(WB_OFF_CH), WALO(L_R, 32u));
  call_wf2(c, WF_FN_FE_COPY, WAL(L_OUT), WABN(WB_OFF_CH));
  end(c->b);
}

/* --- WB13: blsag_nonce(out, x, d, w, m, i, role) -> () --- */

static void emit_blsag_nonce(const WbCtx *c) {
  WfBuf *b = c->b;
  enum { L_OUT = 0, L_X = 1, L_D = 2, L_W = 3, L_M = 4, L_I = 5, L_ROLE = 6 };
  enum { NC_ACC = WB_OFF_NC + 0, NC_KW = WB_OFF_NC + 32 };
  put_locals(b, 0, 0);

  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(WB_OFF_BLSAG_TAG), WAL(L_X));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(NC_ACC), WAL(L_D));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(NC_ACC), WAL(L_W));
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(NC_ACC), WAL(L_M));
  call_wf2(c, WF_FN_FE_COPY, WABN(NC_KW), WAWF(WF_OFF_ZERO));
  i32c(b, 0); lget(b, L_I); st32(b, c->bn_mbase + NC_KW);
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(NC_ACC), WABN(NC_KW));
  i32c(b, 0); lget(b, L_ROLE); st32(b, c->bn_mbase + NC_KW);
  call_bn3(c, WB_FN_KECCAK_HASH2, WABN(NC_ACC), WABN(NC_ACC), WABN(NC_KW));
  call_bn2(c, WB_FN_BLSAG_REDUCE, WAL(L_OUT), WABN(NC_ACC));
  end(b);
}

/* --- WB14: blsag_link(next, d, w, m, img, p, h, s, c) -> () --- */

static void emit_blsag_link(const WbCtx *c) {
  enum {
    L_NEXT = 0, L_D = 1, L_W = 2, L_M = 3,
    L_IMG = 4, L_P = 5, L_H = 6, L_S = 7, L_C = 8
  };
  enum {
    LK_L = WB_OFF_LK + 0,
    LK_R = WB_OFF_LK + 64,
    LK_T = WB_OFF_LK + 128,
    LK_J = WB_OFF_LK + 192
  };
  put_locals(c->b, 0, 0);

  call_wf4(c, WB_FN_EC0_MUL, WABN(LK_J), WABN(WB_OFF_G), WAL(L_S), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_BN254_TO_AFFINE, WABN(LK_L), WABN(LK_J));
  call_bn3(c, WB_FN_BN254_MUL, WABN(LK_T), WAL(L_P), WAL(L_C));
  call_bn3(c, WB_FN_BN254_ADD, WABN(LK_L), WABN(LK_L), WABN(LK_T));

  call_bn3(c, WB_FN_BN254_MUL, WABN(LK_R), WAL(L_H), WAL(L_S));
  call_bn3(c, WB_FN_BN254_MUL, WABN(LK_T), WAL(L_IMG), WAL(L_C));
  call_bn3(c, WB_FN_BN254_ADD, WABN(LK_R), WABN(LK_R), WABN(LK_T));

  call_bn7(c, WB_FN_BLSAG_CHALLENGE, WAL(L_NEXT), WAL(L_D), WAL(L_W), WAL(L_M),
           WAL(L_IMG), WABN(LK_L), WABN(LK_R));
  end(c->b);
}

/* --- WB15: blsag_sign_at(sig, ring, n, x, w, m) -> i32 --- */

static void emit_blsag_sign_at(const WbCtx *c) {
  WfBuf *b = c->b;
  enum {
    L_SIG = 0, L_RING = 1, L_N = 2, L_X = 3, L_W = 4, L_M = 5,
    L_I = 6, L_J = 7, L_K = 8, L_NEXT = 9,
    L_PTR1 = 10, L_PTR2 = 11, L_PTR3 = 12, L_PTR4 = 13, L_PTR5 = 14
  };
  enum {
    SG_D = WB_OFF_SG + 0,
    SG_PJ = WB_OFF_SG + 32,
    SG_IMG = WB_OFF_SG + 96,
    SG_L = WB_OFF_SG + 160,
    SG_R = WB_OFF_SG + 224,
    SG_ALPHA = WB_OFF_SG + 288,
    SG_CJ = WB_OFF_SG + 320,
    SG_XM = WB_OFF_SG + 352,
    SG_PROD = WB_OFF_SG + 384,
    SG_J = WB_OFF_SG + 416
  };
  put_locals(b, 9, 0);

  /* 1. Refuse n == 0 || n > BLSAG_RING_MAX. */
  lget(b, L_N); op(b, OP_I32_EQZ);
  lget(b, L_N); i32c(b, (int32_t)BLSAG_RING_MAX); op(b, OP_I32_GT_U);
  op(b, OP_I32_OR);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 2. Refuse x == 0 || x >= r. */
  call_wf1(c, WF_FN_FE_IS_ZERO, WAL(L_X));
  call_bn2(c, WB_FN_FE_LT, WAL(L_X), WABN(WB_OFF_MOD_FR));
  op(b, OP_I32_EQZ);
  op(b, OP_I32_OR);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 3. PJ = x * G. */
  call_wf4(c, WB_FN_EC0_MUL, WABN(SG_J), WABN(WB_OFF_G), WAL(L_X), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_BN254_TO_AFFINE, WABN(SG_PJ), WABN(SG_J));

  /* 4. Locate first j in 0..n-1 with ring[j] == PJ. */
  i32c(b, 0); lset(b, L_J);
  blk(b);
  lp(b);
  lget(b, L_RING); lget(b, L_J); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_wf2(c, WF_FN_FE_EQ, WABN(SG_PJ + 0u), WALO(L_PTR1, 0u));
  call_wf2(c, WF_FN_FE_EQ, WABN(SG_PJ + 32u), WALO(L_PTR1, 32u));
  op(b, OP_I32_AND);
  brif(b, 1);
  lget(b, L_J); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_J);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);
  lget(b, L_J); lget(b, L_N); op(b, OP_I32_EQ);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 5. H[i] = hp_at(ring[i], w) for i = 0..n-1. */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  lget(b, L_RING); lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_HB));
  lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR2);
  call_bn3(c, WB_FN_BN254_HP_AT, WAL(L_PTR2), WAL(L_PTR1), WAL(L_W));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 0); ret(b); end(b);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* 6. D = blsag_digest(ring, n). */
  call_bn3(c, WB_FN_BLSAG_DIGEST, WABN(SG_D), WAL(L_RING), WAL(L_N));

  /* 7. IMG = x * H[j]. L_PTR3 holds &H[j] through step 9. */
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_HB));
  lget(b, L_J); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR3);
  call_bn3(c, WB_FN_BN254_MUL, WABN(SG_IMG), WAL(L_PTR3), WAL(L_X));

  /* 8. ALPHA = blsag_nonce(x, D, w, m, j, 2). */
  call_bn7(c, WB_FN_BLSAG_NONCE, WABN(SG_ALPHA), WAL(L_X), WABN(SG_D),
           WAL(L_W), WAL(L_M), WAL(L_J), WAI(2u));

  /* 9. L = ALPHA * G, R = ALPHA * H[j]. */
  call_wf4(c, WB_FN_EC0_MUL, WABN(SG_J), WABN(WB_OFF_G), WABN(SG_ALPHA), WABN(WB_OFF_MOD_FP));
  call_bn2(c, WB_FN_BN254_TO_AFFINE, WABN(SG_L), WABN(SG_J));
  call_bn3(c, WB_FN_BN254_MUL, WABN(SG_R), WAL(L_PTR3), WABN(SG_ALPHA));

  /* 10. C[(j + 1) mod n] = blsag_challenge(D, w, m, IMG, L, R). */
  lget(b, L_J); i32c(b, 1); op(b, OP_I32_ADD); lset(b, L_NEXT);
  i32c(b, 0); lget(b, L_NEXT);
  lget(b, L_NEXT); lget(b, L_N); op(b, OP_I32_EQ);
  sel(b); lset(b, L_NEXT);
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_CB));
  lget(b, L_NEXT); i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_bn7(c, WB_FN_BLSAG_CHALLENGE, WAL(L_PTR1), WABN(SG_D), WAL(L_W), WAL(L_M),
           WABN(SG_IMG), WABN(SG_L), WABN(SG_R));

  /* 11. Decoy chain for k = 1..n-1. */
  i32c(b, 1); lset(b, L_K);
  lget(b, L_K); lget(b, L_N); op(b, OP_I32_LT_U);
  if_v(b);
  lp(b);
  lget(b, L_J); lget(b, L_K); op(b, OP_I32_ADD); lset(b, L_I);
  lget(b, L_I); lget(b, L_N); op(b, OP_I32_SUB);
  lget(b, L_I);
  lget(b, L_I); lget(b, L_N); op(b, OP_I32_GE_U);
  sel(b); lset(b, L_I);

  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); lset(b, L_NEXT);
  i32c(b, 0); lget(b, L_NEXT);
  lget(b, L_NEXT); lget(b, L_N); op(b, OP_I32_EQ);
  sel(b); lset(b, L_NEXT);

  lget(b, L_SIG); lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR4);
  call_bn7(c, WB_FN_BLSAG_NONCE, WAL(L_PTR4), WAL(L_X), WABN(SG_D),
           WAL(L_W), WAL(L_M), WAL(L_I), WAI(3u));

  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_CB));
  lget(b, L_NEXT); i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  lget(b, L_RING); lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR2);
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_HB));
  lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR3);
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_CB));
  lget(b, L_I); i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR5);
  call_bn9(c, WB_FN_BLSAG_LINK, WAL(L_PTR1), WABN(SG_D), WAL(L_W), WAL(L_M),
           WABN(SG_IMG), WAL(L_PTR2), WAL(L_PTR3), WAL(L_PTR4), WAL(L_PTR5));

  lget(b, L_K); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_K);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);
  end(b);

  /* 12. sig[1 + j] = (ALPHA - (C[j] mod r) * x) mod r. */
  i32c(b, (int32_t)(c->bn_mbase + WB_OFF_CB));
  lget(b, L_J); i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_bn2(c, WB_FN_BLSAG_REDUCE, WABN(SG_CJ), WAL(L_PTR1));
  call_wf4(c, WF_FN_FE_MUL, WABN(SG_XM), WAL(L_X),
           WABN(WB_OFF_MOD_FR + WF_MOD_OFF_R2), WABN(WB_OFF_MOD_FR));
  call_wf4(c, WF_FN_FE_MUL, WABN(SG_PROD), WABN(SG_CJ), WABN(SG_XM), WABN(WB_OFF_MOD_FR));
  lget(b, L_SIG); lget(b, L_J); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR2);
  call_wf4(c, WF_FN_FE_SUB, WAL(L_PTR2), WABN(SG_ALPHA), WABN(SG_PROD), WABN(WB_OFF_MOD_FR));

  /* 13. sig[0] = C[0], sig[1 + n] = IMG.x, sig[2 + n] = IMG.y; return 1. */
  call_wf2(c, WF_FN_FE_COPY, WAL(L_SIG), WABN(WB_OFF_CB));
  lget(b, L_SIG); lget(b, L_N); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_wf2(c, WF_FN_FE_COPY, WALO(L_PTR1, 0u), WABN(SG_IMG + 0u));
  call_wf2(c, WF_FN_FE_COPY, WALO(L_PTR1, 32u), WABN(SG_IMG + 32u));
  i32c(b, 1);
  end(b);
}

/* --- WB16: blsag_verify_at(ring, n, w, m, sig) -> i32 --- */

static void emit_blsag_verify_at(const WbCtx *c) {
  WfBuf *b = c->b;
  enum {
    L_RING = 0, L_N = 1, L_W = 2, L_M = 3, L_SIG = 4,
    L_I = 5, L_PTR1 = 6, L_PTR2 = 7
  };
  enum {
    VR_D = WB_OFF_SG + 0,
    VR_IMG = WB_OFF_SG + 96,
    VR_H = WB_OFF_SG + 160,
    VR_C = WB_OFF_SG + 224
  };
  put_locals(b, 3, 0);

  /* 1. Bad ring size -> BLSAG_TRAP (2). */
  lget(b, L_N); op(b, OP_I32_EQZ);
  lget(b, L_N); i32c(b, (int32_t)BLSAG_RING_MAX); op(b, OP_I32_GT_U);
  op(b, OP_I32_OR);
  if_v(b); i32c(b, 2); ret(b); end(b);

  /* 2. Infinity key image (0, 0) -> BLSAG_REJECT (0). */
  lget(b, L_SIG); lget(b, L_N); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_wf1(c, WF_FN_FE_IS_ZERO, WALO(L_PTR1, 0u));
  call_wf1(c, WF_FN_FE_IS_ZERO, WALO(L_PTR1, 32u));
  op(b, OP_I32_AND);
  if_v(b); i32c(b, 0); ret(b); end(b);

  /* 3. Non-canonical or off-curve key image -> BLSAG_TRAP (2); copy to VR_IMG. */
  call_bn2(c, WB_FN_BN254_ON_CURVE, WALO(L_PTR1, 0u), WALO(L_PTR1, 32u));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 2); ret(b); end(b);
  call_wf2(c, WF_FN_FE_COPY, WABN(VR_IMG + 0u), WALO(L_PTR1, 0u));
  call_wf2(c, WF_FN_FE_COPY, WABN(VR_IMG + 32u), WALO(L_PTR1, 32u));

  /* 4. Check s_i < r for i = 0..n-1; else BLSAG_REJECT (0). */
  i32c(b, 0); lset(b, L_I);
  lp(b);
  lget(b, L_SIG); lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_bn2(c, WB_FN_FE_LT, WAL(L_PTR1), WABN(WB_OFF_MOD_FR));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 0); ret(b); end(b);
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* 5. D = blsag_digest(ring, n). */
  call_bn3(c, WB_FN_BLSAG_DIGEST, WABN(VR_D), WAL(L_RING), WAL(L_N));

  /* 6. C = sig[0]; fold link across i = 0..n-1. */
  call_wf2(c, WF_FN_FE_COPY, WABN(VR_C), WAL(L_SIG));
  i32c(b, 0); lset(b, L_I);
  lp(b);
  lget(b, L_RING); lget(b, L_I); i32c(b, 6); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR1);
  call_bn3(c, WB_FN_BN254_HP_AT, WABN(VR_H), WAL(L_PTR1), WAL(L_W));
  op(b, OP_I32_EQZ);
  if_v(b); i32c(b, 2); ret(b); end(b);
  lget(b, L_SIG); lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD);
  i32c(b, 5); op(b, OP_I32_SHL); op(b, OP_I32_ADD); lset(b, L_PTR2);
  call_bn9(c, WB_FN_BLSAG_LINK, WABN(VR_C), WABN(VR_D), WAL(L_W), WAL(L_M),
           WABN(VR_IMG), WAL(L_PTR1), WABN(VR_H), WAL(L_PTR2), WABN(VR_C));
  lget(b, L_I); i32c(b, 1); op(b, OP_I32_ADD); ltee(b, L_I);
  lget(b, L_N); op(b, OP_I32_LT_U); brif(b, 0);
  end(b);

  /* 7. Accept (1) iff chain closes (C == sig[0]), else reject (0). */
  call_wf2(c, WF_FN_FE_EQ, WABN(VR_C), WAL(L_SIG));
  end(b);
}

/* --- Function table and section emitters --- */

typedef struct {
  unsigned nparams;
  unsigned nresults;
  void (*emit)(const WbCtx *c);
} WbSpec;

static const WbSpec WB_SPECS[WB_FUNC_COUNT] = {
  {1, 0, emit_keccak_f},        /* 0: keccak_f */
  {3, 0, emit_keccak_hash2},    /* 1: keccak_hash2 */
  {2, 1, emit_fe_lt},           /* 2: fe_lt */
  {3, 0, emit_fe_neg},          /* 3: fe_neg */
  {2, 0, emit_blsag_reduce},    /* 4: blsag_reduce */
  {2, 1, emit_bn254_on_curve},  /* 5: bn254_on_curve */
  {2, 0, emit_bn254_to_affine}, /* 6: bn254_to_affine */
  {3, 0, emit_bn254_add},       /* 7: bn254_add */
  {3, 0, emit_bn254_mul},       /* 8: bn254_mul */
  {3, 1, emit_bn254_hp_at},     /* 9: bn254_hp_at */
  {2, 0, emit_blsag_key},       /* 10: blsag_key */
  {3, 0, emit_blsag_digest},    /* 11: blsag_digest */
  {7, 0, emit_blsag_challenge}, /* 12: blsag_challenge */
  {7, 0, emit_blsag_nonce},     /* 13: blsag_nonce */
  {9, 0, emit_blsag_link},      /* 14: blsag_link */
  {6, 1, emit_blsag_sign_at},   /* 15: blsag_sign_at */
  {5, 1, emit_blsag_verify_at}, /* 16: blsag_verify_at */
};

int wb_types(WfBuf *b) {
  for (unsigned k = 0; k < WB_FUNC_COUNT; k++) {
    put_b(b, WT_FUNC);
    put_uleb(b, WB_SPECS[k].nparams);
    for (unsigned j = 0; j < WB_SPECS[k].nparams; j++) put_b(b, WT_I32);
    put_uleb(b, WB_SPECS[k].nresults);
    for (unsigned j = 0; j < WB_SPECS[k].nresults; j++) put_b(b, WT_I32);
  }
  return b->ok;
}

unsigned wb_func_type(unsigned k, unsigned type_base) {
  return type_base + k;
}

int wb_code(WfBuf *b, uint32_t bn_fbase, uint32_t wf_fbase,
            uint32_t wf_mem_base, uint32_t bn_base) {
  unsigned char tmp[8192];
  if ((wf_mem_base & 7u) != 0 || (bn_base & 7u) != 0) {
    b->ok = 0;
    return 0;
  }
  for (unsigned k = 0; k < WB_FUNC_COUNT; k++) {
    WfBuf body = {tmp, 0, sizeof tmp, 1};
    WbCtx ctx = {&body, bn_fbase, wf_fbase, wf_mem_base, bn_base};
    WB_SPECS[k].emit(&ctx);
    if (!body.ok) {
      b->ok = 0;
      return 0;
    }
    put_uleb(b, (uint32_t)body.len);
    put_bytes(b, body.p, body.len);
  }
  return b->ok;
}

/* --- Constant data blob --- */

static void wb_put_u32_le(unsigned char *dst, uint32_t v) {
  dst[0] = (unsigned char)(v & 0xFFu);
  dst[1] = (unsigned char)((v >> 8) & 0xFFu);
  dst[2] = (unsigned char)((v >> 16) & 0xFFu);
  dst[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static void wb_put_u64_le(unsigned char *dst, uint64_t v) {
  wb_put_u32_le(dst, (uint32_t)(v & 0xFFFFFFFFu));
  wb_put_u32_le(dst + 4u, (uint32_t)(v >> 32));
}

static void wb_put_fe_le(unsigned char *dst, const Fe *x) {
  for (unsigned i = 0; i < BN_LIMBS; i++) wb_put_u32_le(dst + i * 4u, x->w[i]);
}

static const uint64_t WB_KEC_RC[24] = {
  0x0000000000000001ull, 0x0000000000008082ull, 0x800000000000808aull,
  0x8000000080008000ull, 0x000000000000808bull, 0x0000000080000001ull,
  0x8000000080008081ull, 0x8000000000008009ull, 0x000000000000008aull,
  0x0000000000000088ull, 0x0000000080008009ull, 0x000000008000000aull,
  0x000000008000808bull, 0x800000000000008bull, 0x8000000000008089ull,
  0x8000000000008003ull, 0x8000000000008002ull, 0x8000000000000080ull,
  0x000000000000800aull, 0x800000008000000aull, 0x8000000080008081ull,
  0x8000000000008080ull, 0x0000000080000001ull, 0x8000000080008008ull
};

int wb_data(unsigned char out[WB_DATA_BYTES]) {
  Fe fp_one;
  Fe b_plain;
  Fe b_m;
  Fe gy_plain;
  Fe gy_m;
  Fe exp_sqrt;
  Fe exp_inv;
  uint64_t carry = 1u;

  memset(out, 0, WB_DATA_BYTES);

  wf_fill_mod_record(out + WB_OFF_MOD_FP, &BN254_FP, &fp_one);
  wf_fill_mod_record(out + WB_OFF_MOD_FR, &BN254_FR, NULL);

  /* Curve b = 3 in Montgomery form mod p. */
  fe_from_u64(&b_plain, 3u);
  fe_mul(&b_m, &b_plain, &fp_one, &BN254_FP);
  wb_put_fe_le(out + WB_OFF_CURVE_B, &b_m);

  /* Generator G = (1, 2) in Jacobian Montgomery form: (1*R, 2*R, R). */
  fe_from_u64(&gy_plain, 2u);
  fe_mul(&gy_m, &gy_plain, &fp_one, &BN254_FP);
  wb_put_fe_le(out + WB_OFF_G, &fp_one);
  wb_put_fe_le(out + WB_OFF_G + 32u, &gy_m);
  wb_put_fe_le(out + WB_OFF_G + 64u, &fp_one);

  /* (p + 1) / 4 in plain LE limbs (p = 3 mod 4). */
  for (unsigned i = 0; i < BN_LIMBS; i++) {
    uint64_t s = (uint64_t)BN254_FP.w[i] + carry;
    exp_sqrt.w[i] = (uint32_t)s;
    carry = s >> 32;
  }
  for (unsigned i = 0; i < BN_LIMBS; i++) {
    uint32_t hi = (i + 1u < BN_LIMBS) ? (exp_sqrt.w[i + 1u] << 30) : 0u;
    exp_sqrt.w[i] = (exp_sqrt.w[i] >> 2) | hi;
  }
  wb_put_fe_le(out + WB_OFF_EXP_SQRT, &exp_sqrt);

  /* p - 2 in plain LE limbs (p.w[0] = 0xd87cfd47 >= 2). */
  for (unsigned i = 0; i < BN_LIMBS; i++) exp_inv.w[i] = BN254_FP.w[i];
  exp_inv.w[0] -= 2u;
  wb_put_fe_le(out + WB_OFF_EXP_INV, &exp_inv);

  /* Keccak-f[1600] round constants RC[0..23]. */
  for (unsigned i = 0; i < 24u; i++) wb_put_u64_le(out + WB_OFF_KEC_RC + i * 8u, WB_KEC_RC[i]);

  /* bLSAG domain tag ("orbit") from the C constant BLSAG_TAG. */
  for (unsigned i = 0; i < 4u; i++) wb_put_u64_le(out + WB_OFF_BLSAG_TAG + i * 8u, BLSAG_TAG.limb[i]);

  return 1;
}

/* --- Standalone test module writer --- */

static void wb_put_section(WfBuf *mod, unsigned id, const WfBuf *sec) {
  put_b(mod, (unsigned char)id);
  put_uleb(mod, (uint32_t)sec->len);
  put_bytes(mod, sec->p, sec->len);
}

static void wb_put_export(WfBuf *sec, const char *name, unsigned kind, uint32_t idx) {
  put_str(sec, name);
  put_b(sec, (unsigned char)kind);
  put_uleb(sec, idx);
}

int wb_test_module(FILE *out, FILE *err) {
  static const unsigned char HDR[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
  unsigned char wf_blob[WF_DATA_BYTES];
  unsigned char wb_blob[WB_DATA_BYTES];
  unsigned char *mbuf = malloc(65536u);
  unsigned char *sbuf = malloc(49152u);
  if (mbuf == NULL || sbuf == NULL) {
    free(mbuf);
    free(sbuf);
    if (err != NULL) fputs("wasm_bn254: out of memory\n", err);
    return 0;
  }

  WfBuf mod = {mbuf, 0, 65536u, 1};
  put_bytes(&mod, HDR, sizeof HDR);

  /* Section 1: Type (21 WF + 17 BN). */
  {
    WfBuf sec = {sbuf, 0, 49152u, 1};
    put_uleb(&sec, WF_FUNC_COUNT + WB_FUNC_COUNT);
    wf_types(&sec);
    wb_types(&sec);
    if (sec.ok) wb_put_section(&mod, WSEC_TYPE, &sec);
    else mod.ok = 0;
  }

  /* Section 3: Function (no import section). */
  {
    WfBuf sec = {sbuf, 0, 49152u, 1};
    put_uleb(&sec, WF_FUNC_COUNT + WB_FUNC_COUNT);
    for (unsigned k = 0; k < WF_FUNC_COUNT; k++) put_uleb(&sec, wf_func_type(k, 0));
    for (unsigned k = 0; k < WB_FUNC_COUNT; k++) put_uleb(&sec, wb_func_type(k, WF_FUNC_COUNT));
    if (sec.ok) wb_put_section(&mod, WSEC_FUNC, &sec);
    else mod.ok = 0;
  }

  /* Section 5: Memory (fixed min == max pages). */
  {
    uint32_t pages = (WB_TEST_BASE + WB_MEM_BYTES + 65535u) >> 16;
    WfBuf sec = {sbuf, 0, 49152u, 1};
    put_uleb(&sec, 1u);
    put_b(&sec, 0x01u);
    put_uleb(&sec, pages);
    put_uleb(&sec, pages);
    if (sec.ok) wb_put_section(&mod, WSEC_MEM, &sec);
    else mod.ok = 0;
  }

  /* Section 7: Export (memory + 6 BN primitives + 7 bLSAG functions). */
  {
    WfBuf sec = {sbuf, 0, 49152u, 1};
    put_uleb(&sec, 14u);
    wb_put_export(&sec, "memory", 0x02u, 0u);
    wb_put_export(&sec, "keccak_hash2", 0x00u, WF_FUNC_COUNT + WB_FN_KECCAK_HASH2);
    wb_put_export(&sec, "blsag_reduce", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_REDUCE);
    wb_put_export(&sec, "bn254_on_curve", 0x00u, WF_FUNC_COUNT + WB_FN_BN254_ON_CURVE);
    wb_put_export(&sec, "bn254_add", 0x00u, WF_FUNC_COUNT + WB_FN_BN254_ADD);
    wb_put_export(&sec, "bn254_mul", 0x00u, WF_FUNC_COUNT + WB_FN_BN254_MUL);
    wb_put_export(&sec, "bn254_hp_at", 0x00u, WF_FUNC_COUNT + WB_FN_BN254_HP_AT);
    wb_put_export(&sec, "blsag_key", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_KEY);
    wb_put_export(&sec, "blsag_digest", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_DIGEST);
    wb_put_export(&sec, "blsag_challenge", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_CHALLENGE);
    wb_put_export(&sec, "blsag_nonce", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_NONCE);
    wb_put_export(&sec, "blsag_link", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_LINK);
    wb_put_export(&sec, "blsag_sign_at", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_SIGN_AT);
    wb_put_export(&sec, "blsag_verify_at", 0x00u, WF_FUNC_COUNT + WB_FN_BLSAG_VERIFY_AT);
    if (sec.ok) wb_put_section(&mod, WSEC_EXPORT, &sec);
    else mod.ok = 0;
  }

  /* Section 10: Code (WF at 0, BN at WF_FUNC_COUNT). */
  {
    WfBuf sec = {sbuf, 0, 49152u, 1};
    put_uleb(&sec, WF_FUNC_COUNT + WB_FUNC_COUNT);
    wf_code(&sec, 0, 0, 0);
    wb_code(&sec, WF_FUNC_COUNT, 0, 0, WB_TEST_BASE);
    if (sec.ok) wb_put_section(&mod, WSEC_CODE, &sec);
    else mod.ok = 0;
  }

  /* Section 11: Data (WF blob at 0, BN blob at WB_TEST_BASE; no DataCount id 12). */
  {
    WfBuf sec = {sbuf, 0, 49152u, 1};
    wf_data(wf_blob);
    wb_data(wb_blob);
    put_uleb(&sec, 2u);

    put_b(&sec, 0x00u);
    i32c(&sec, 0);
    end(&sec);
    put_uleb(&sec, WF_DATA_BYTES);
    put_bytes(&sec, wf_blob, WF_DATA_BYTES);

    put_b(&sec, 0x00u);
    i32c(&sec, (int32_t)WB_TEST_BASE);
    end(&sec);
    put_uleb(&sec, WB_DATA_BYTES);
    put_bytes(&sec, wb_blob, WB_DATA_BYTES);

    if (sec.ok) wb_put_section(&mod, WSEC_DATA, &sec);
    else mod.ok = 0;
  }

  int ok = mod.ok && fwrite(mod.p, 1, mod.len, out) == mod.len;
  if (!ok && err != NULL) fputs("wasm_bn254: failed to write test module\n", err);
  free(mbuf);
  free(sbuf);
  return ok;
}
