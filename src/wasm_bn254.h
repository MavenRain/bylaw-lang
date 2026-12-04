/* Zero-trap Wasm MVP Keccak-256, BN254 G1, and bLSAG core (S6 U1/U2,
   Q-S6-1 (a), Q-S6-2 (a)).

   Reuses the parameterized Montgomery CIOS fe_* and a = 0 Jacobian ec0_*
   emitters from src/wasm_frost.c (WF block at wf_fbase / wf_mem_base), adding
   a 17-function BN block at bn_fbase / bn_base with zero trap opcodes and a
   fixed 8-aligned linear-memory map.

   Word ABI: 32 bytes, 8 x u32 little-endian limbs, plain (not Montgomery).
   Point ABI: x || y (64 bytes), plain; infinity is (0, 0). */
#ifndef LANG_WASM_BN254_H
#define LANG_WASM_BN254_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "wasm_frost.h"

/* Aliases for the shared a = 0 Jacobian emitters in the WF block.
   WF-block index space (call immediates are wf_fbase + k), distinct from
   the BN-block local indices WB_FN_* below (bn_fbase + k). */
enum {
  WB_FN_EC0_DOUBLE = WF_FN_SECP_DOUBLE, /* 16: (out, a, mod) -> () */
  WB_FN_EC0_ADD = WF_FN_SECP_ADD,       /* 17: (out, a, b, mod) -> () */
  WB_FN_EC0_MUL = WF_FN_SECP_MUL,       /* 18: (out, p, k, mod) -> () */
  WB_FN_EC0_EQ = WF_FN_SECP_EQ          /* 19: (a, b, mod) -> i32 */
};

/* BN block local function indices (call immediates are bn_fbase + k). */
enum {
  WB_FN_KECCAK_F = 0,         /* (st) -> () */
  WB_FN_KECCAK_HASH2 = 1,     /* (out, a, b) -> () */
  WB_FN_FE_LT = 2,            /* (a, b) -> i32 */
  WB_FN_FE_NEG = 3,           /* (out, a, mod) -> () */
  WB_FN_BLSAG_REDUCE = 4,     /* (out, x) -> () */
  WB_FN_BN254_ON_CURVE = 5,   /* (x, y) -> i32 */
  WB_FN_BN254_TO_AFFINE = 6,  /* (out, jac) -> () */
  WB_FN_BN254_ADD = 7,        /* (out, a, b) -> () */
  WB_FN_BN254_MUL = 8,        /* (out, p, k) -> () */
  WB_FN_BN254_HP_AT = 9,      /* (out, p, w) -> i32 */
  WB_FN_BLSAG_KEY = 10,       /* (out, iw) -> () */
  WB_FN_BLSAG_DIGEST = 11,    /* (out, ring, n) -> () */
  WB_FN_BLSAG_CHALLENGE = 12, /* (out, d, w, m, img, l, r) -> () */
  WB_FN_BLSAG_NONCE = 13,     /* (out, x, d, w, m, i, role) -> () */
  WB_FN_BLSAG_LINK = 14,      /* (next, d, w, m, img, p, h, s, c) -> () */
  WB_FN_BLSAG_SIGN_AT = 15,   /* (sig, ring, n, x, w, m) -> i32 */
  WB_FN_BLSAG_VERIFY_AT = 16, /* (ring, n, w, m, sig) -> i32 */
  WB_FUNC_COUNT = 17
};

/* Linear-memory map relative to bn_base (must be a multiple of 8). */
enum {
  /* Constant data blob (WB_DATA_BYTES = 0x2B0). */
  WB_OFF_MOD_FP = 0x000,    /* 136 B: BN254_FP modulus record */
  WB_OFF_MOD_FR = 0x088,    /* 136 B: BN254_FR modulus record */
  WB_OFF_CURVE_B = 0x110,   /*  32 B: b = 3, Montgomery mod p */
  WB_OFF_G = 0x130,         /*  96 B: G = (1, 2) Jacobian Mont, Z = R */
  WB_OFF_EXP_SQRT = 0x190,  /*  32 B: (p + 1) / 4 plain limbs */
  WB_OFF_EXP_INV = 0x1B0,   /*  32 B: p - 2 plain limbs */
  WB_OFF_KEC_RC = 0x1D0,    /* 192 B: Keccak RC[24], u64 LE */
  WB_OFF_BLSAG_TAG = 0x290, /*  32 B: BLSAG_TAG ("orbit") plain LE limbs */
  WB_DATA_BYTES = 0x2B0,

  /* Disjoint per-function scratch regions (zero at module start). */
  WB_OFF_KEC_ST = 0x2B0,    /* 200 B: keccak_hash2 state (25 u64 lanes) */
  WB_OFF_KEC_IN = 0x378,    /*  64 B: keccak_hash2 BE message a||b */
  WB_OFF_RED = 0x3B8,       /*  32 B: blsag_reduce temp t */
  WB_OFF_OC = 0x3D8,        /* 128 B: bn254_on_curve xM, yM, lhs, rhs */
  WB_OFF_AFF = 0x458,       /*  96 B: bn254_to_affine zinv, zinv2, zinv3 */
  WB_OFF_ADD = 0x4B8,       /* 288 B: bn254_add Pj, Qj, Rj */
  WB_OFF_MUL = 0x5D8,       /* 192 B: bn254_mul Pj, Rj */
  WB_OFF_HP = 0x698,        /* 256 B: bn254_hp_at h, k, xk, xM, rhs, s, s2, neg */
  WB_OFF_BK = 0x798,        /*  32 B: blsag_key temp t */
  WB_OFF_CH = 0x7B8,        /*  32 B: blsag_challenge acc */
  WB_OFF_NC = 0x7D8,        /*  64 B: blsag_nonce acc (0), kw (32) */
  WB_OFF_LK = 0x818,        /* 288 B: blsag_link L (0), R (64), T (128), J (192) */
  WB_OFF_SG = 0x938,        /* 512 B: blsag_sign_at / blsag_verify_at locals */
  WB_OFF_HB = 0xB38,        /* 1792 B: blsag_sign_at H[28] x 64 B */
  WB_OFF_CB = 0x1238,       /* 896 B: blsag_sign_at C[28] x 32 B */

  /* Standalone test module IO buffers. */
  WB_OFF_IO_A = 0x15B8,     /*  64 B: IO point / word a */
  WB_OFF_IO_B = 0x15F8,     /*  64 B: IO point / word b */
  WB_OFF_IO_K = 0x1638,     /*  32 B: IO scalar / word */
  WB_OFF_IO_OUT = 0x1658,   /*  64 B: IO output */
  WB_OFF_IO_W = 0x1698,     /*  32 B: IO context word w */
  WB_OFF_IO_M = 0x16B8,     /*  32 B: IO message word m */
  WB_OFF_IO_RING = 0x16D8,  /* 1792 B: IO ring[28] x 64 B */
  WB_OFF_IO_SIG = 0x1DD8,   /* 992 B: IO sig[31] x 32 B */
  WB_MEM_BYTES = 0x21B8,

  /* Standalone test module bn_base (right after WF_MEM_BYTES). */
  WB_TEST_BASE = WF_MEM_BYTES
};

/* S6 U3 (Q-S6-3 (a), T-9): exact worst-case fe_mul + keccak_perm step ticks
   and static call depth D (frame 1 = exported IR entry) for each crypto op.
   Derived from src/wasm_frost.c (fe_pow=512, ec0_double=7, ec0_add=16,
   ec0_mul=5888) and src/wasm_bn254.c (to_affine=518, link=26715). */
enum {
  WB_COST_HASH = 1u,
  WB_COST_G1_OF = 5u,
  WB_COST_EC_ADD = 538u,
  WB_COST_EC_MUL = 6408u,
  WB_COST_ZK_KEY = 1u,
  WB_COST_ZK_HP_AT = 132355u,
  WB_COST_SIGN_N1 = 158001u,
  WB_COST_SIGN_STEP = 159078u,
  WB_COST_VERIFY_BASE = 4u,
  WB_COST_VERIFY_STEP = 159072u,

  WB_DEPTH_HASH = 3u,
  WB_DEPTH_G1_OF = 3u,
  WB_DEPTH_EC_ADD = 5u,
  WB_DEPTH_EC_MUL = 6u,
  WB_DEPTH_ZK_KEY = 4u,
  WB_DEPTH_ZK_HP_AT = 4u,
  WB_DEPTH_ZK_SIGN_AT = 8u,
  WB_DEPTH_ZK_VERIFY_AT = 8u
};

/* Append WB_FUNC_COUNT function types to B (no count prefix). Returns 1 on ok. */
int wb_types(WfBuf *b);
/* Type index of local BN function K given TYPE_BASE. */
unsigned wb_func_type(unsigned k, unsigned type_base);
/* Append WB_FUNC_COUNT size-prefixed code entries to B. Returns 1 on ok. */
int wb_code(WfBuf *b, uint32_t bn_fbase, uint32_t wf_fbase,
            uint32_t wf_mem_base, uint32_t bn_base);
/* Fill OUT with the BN constant data blob placed at bn_base. Returns 1 on ok. */
int wb_data(unsigned char out[WB_DATA_BYTES]);
/* Write a standalone test Wasm module (exports memory, 6 BN primitives, and 7 bLSAG functions). */
int wb_test_module(FILE *out, FILE *err);

#endif
