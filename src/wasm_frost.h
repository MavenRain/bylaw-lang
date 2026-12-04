/* Zero-trap Wasm MVP RFC 9591 FROST(secp256k1, SHA-256) verifier core
   (S5 U4b, Q-S5-2 (a)).

   Emits 21 self-contained Wasm MVP functions (SHA-256, expand_message_xmd,
   parameterized Montgomery CIOS field arithmetic over SECP256K1_FP and
   SECP256K1_FR, Jacobian secp256k1 decompress/double/add/mul/eq, and
   frost_verify) using zero trap opcodes and a fixed linear-memory map.

   All offsets below are relative to mem_base (must be a multiple of 8). */
#ifndef LANG_WASM_FROST_H
#define LANG_WASM_FROST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "front/bn254.h"

typedef struct {
  unsigned char *p;
  size_t len;
  size_t cap;
  int ok;
} WfBuf;

/* Local function indices (call immediates are func_base + k). */
enum {
  WF_FN_SHA256_BLOCK = 0,
  WF_FN_SHA256 = 1,
  WF_FN_XMD48 = 2,
  WF_FN_FE_MUL = 3,
  WF_FN_FE_ADD = 4,
  WF_FN_FE_SUB = 5,
  WF_FN_FE_COPY = 6,
  WF_FN_FE_SELECT = 7,
  WF_FN_FE_IS_ZERO = 8,
  WF_FN_FE_EQ = 9,
  WF_FN_FE_POW = 10,
  WF_FN_FE_FROM_BYTES = 11,
  WF_FN_FE_TO_PLAIN = 12,
  WF_FN_BYTES_TO_LIMBS = 13,
  WF_FN_SC_FROM_WIDE = 14,
  WF_FN_SECP_DECOMPRESS = 15,
  WF_FN_SECP_DOUBLE = 16,
  WF_FN_SECP_ADD = 17,
  WF_FN_SECP_MUL = 18,
  WF_FN_SECP_EQ = 19,
  WF_FN_FROST_VERIFY = 20,
  WF_FUNC_COUNT = 21
};

/* Modulus record (136 bytes, 8-aligned):
   m[32], r2[32] (R^2 mod m), r3[32] (R^3 mod m), one[32] (R mod m),
   minv (u32, -m^-1 mod 2^32), 4 pad bytes. R = 2^256. */
enum {
  WF_MOD_OFF_M = 0x00,
  WF_MOD_OFF_R2 = 0x20,
  WF_MOD_OFF_R3 = 0x40,
  WF_MOD_OFF_ONE = 0x60,
  WF_MOD_OFF_MINV = 0x80,
  WF_MOD_BYTES = 0x88
};

/* Length clamps (every memory read is clamped before access). */
enum {
  WF_MSG_MAX = 1024,
  WF_XMD_IN_MAX = 1096,
  WF_DST_MAX = 64,
  WF_SHA_MAX = 1280,
  WF_DST_CHAL_LEN = 29
};

/* Fixed linear-memory map (all offsets 8-aligned, relative to mem_base). */
enum {
  /* Constant data blob (wf_data, placed at mem_base). */
  WF_OFF_MOD_FP = 0x000,      /* 136 B: SECP256K1_FP record */
  WF_OFF_MOD_FR = 0x088,      /* 136 B: SECP256K1_FR record */
  WF_OFF_SHA_K = 0x110,       /* 256 B: SHA-256 K[64], u32 LE */
  WF_OFF_SHA_H0 = 0x210,      /*  32 B: SHA-256 H0[8], u32 LE */
  WF_OFF_G = 0x230,           /*  96 B: SECP256K1_G Jacobian (X,Y,Z=one) Mont */
  WF_OFF_CURVE_B = 0x290,     /*  32 B: curve b = 7 Mont mod p */
  WF_OFF_EXP_SQRT = 0x2B0,    /*  32 B: (p + 1) / 4 plain limbs */
  WF_OFF_EXP_INV = 0x2D0,     /*  32 B: p - 2 plain limbs */
  WF_OFF_DST_CHAL = 0x2F0,    /*  48 B: FROST-secp256k1-SHA256-v1chal + pad */
  WF_OFF_PLAIN_ONE = 0x320,   /*  32 B: plain 1 ({1,0,...,0}) */
  WF_OFF_ZERO = 0x340,        /*  32 B: zero field element */
  WF_DATA_BYTES = 0x360,

  /* Disjoint per-function scratch regions (zero at start). */
  WF_OFF_SHA_W = 0x360,       /* 256 B: sha256_block W[64] */
  WF_OFF_SHA_ST = 0x460,      /*  32 B: sha256 state */
  WF_OFF_SHA_PAD = 0x480,     /* 128 B: sha256 final pad blocks */
  WF_OFF_FE_CIOS_T = 0x500,   /*  48 B: fe_mul CIOS t[10] + pad */
  WF_OFF_FE_AS_TMP = 0x530,   /*  32 B: fe_add / fe_sub temp */
  WF_OFF_FE_FB_TMP = 0x550,   /*  32 B: fe_from_bytes temp */
  WF_OFF_FE_POW = 0x570,      /*  64 B: fe_pow acc, tmp */
  WF_OFF_SC_WIDE = 0x5B0,     /* 128 B: sc_from_wide hi, lo, t0, t1 */
  WF_OFF_SECP_DBL = 0x630,    /* 192 B: secp_double D0..D5 */
  WF_OFF_SECP_ADD = 0x6F0,    /* 256 B: secp_add A0..A7 */
  WF_OFF_SECP_MUL = 0x7F0,    /* 192 B: secp_mul acc (96), tmp (96) */
  WF_OFF_SECP_DEC = 0x8B0,    /* 128 B: secp_decompress S0..S3 */
  WF_OFF_SECP_EQ = 0x930,     /* 128 B: secp_eq E0..E3 */
  WF_OFF_XMD_SCR = 0x9B0,     /*  96 B: xmd48 b0, b1, b2 */
  WF_OFF_XMD_PRE = 0xA10,     /* 1280 B: xmd48 preimage buffer */
  WF_OFF_FV_PTS = 0xF10,      /* 480 B: frost_verify PK, R, LHS, CPK, RHS */
  WF_OFF_FV_SCAL = 0x10F0,    /* 144 B: frost_verify z, c, c_plain, out48 */
  WF_OFF_FV_XMD_IN = 0x1180,  /* 1120 B: frost_verify R(33)||PK(33)||msg */

  /* Standalone IO buffers. */
  WF_OFF_IO_PK = 0x15E0,      /*  40 B: IO PK (33 B) */
  WF_OFF_IO_SIG = 0x1608,     /*  72 B: IO SIG (65 B) */
  WF_OFF_IO_OUT = 0x1650,     /*  48 B: IO digest / output */
  WF_OFF_IO_MSG = 0x1680,     /* 1280 B: IO msg (<= WF_SHA_MAX) */
  WF_MEM_BYTES = 0x1B80
};

/* S5 U4c (D2, D6, D8, D9): governed amend linear-memory layout, packet ABI,
   exact step bound and call depth. WF_AM_MEM_BASE equals GOV_SLOT_BYTES (2232);
   asserted in test/fronttool.c. */
enum {
  WF_AM_MEM_BASE = 2232,
  WF_AM_BUF = WF_AM_MEM_BASE + WF_MEM_BYTES, /*  9272, 2224 B packet */
  WF_AM_PRE = WF_AM_BUF + 2224,              /* 11496, 2176 B (34 SHA blocks) */
  WF_AM_MPRE = WF_AM_PRE + 2176,             /* 13672,  128 B (2 SHA blocks) */
  WF_AM_ST = WF_AM_MPRE + 128,               /* 13800,   32 B SHA state */
  WF_AM_CHASH = WF_AM_ST + 32,               /* 13832,   32 B next const hash */
  WF_AM_MSG = WF_AM_CHASH + 32,              /* 13864,   32 B amend_msg digest */
  WF_AM_PT = WF_AM_MSG + 32,                 /* 13896,   96 B decompressed group */
  WF_AM_HEAP = WF_AM_PT + 96,                /* 13992, heap start when governed */

  WF_AM_PKT_BYTES = 2224,
  WF_AM_OFF_EPOCH = 0,
  WF_AM_OFF_RULESET = 8,
  WF_AM_OFF_T = 16,
  WF_AM_OFF_N = 20,
  WF_AM_OFF_PC = 24,
  WF_AM_OFF_GROUP = 32,
  WF_AM_OFF_MHASH = 72,
  WF_AM_OFF_SIG = 104,
  WF_AM_OFF_PARAMS = 176,

  /* Exact fe_mul + sha256_block counts on the fixed worst-case path (D8):
     secp_decompress: fe_from_bytes (1) + 3 fe_mul + fe_pow (256 * 2 = 512)
       + fe_to_plain (1) = 517.
     frost_verify (32-byte msg, DST_CHAL_LEN = 29):
       2 * secp_decompress (1034)
       + xmd48(len = 98, dlen = 29): sha256(195 -> 4) + 2 * sha256(63 -> 2) = 8
       + sc_from_wide (2) + fe_to_plain (1)
       + 2 * secp_mul (2 * 256 * (7 + 16) = 11776)
       + secp_add (16) + secp_eq (8) = 12845.
     amend bound: 1 (prologue) + 6 (checks c1..c6) + WF_DEC_STEPS (c7)
       + 34 (max constitution_hash blocks at pc = 64) + 2 (amend_msg blocks)
       + WF_VERIFY_STEPS (c8) + 1 (commit) = 13406.
     amend call depth (D9, T-9): amend (1) -> frost_verify (2) -> secp_mul (3)
       -> secp_add (4) -> secp_double (5) -> fe_mul (6). */
  WF_DEC_STEPS = 517,
  WF_VERIFY_STEPS = 12845,
  WF_AMEND_COST = 44 + WF_DEC_STEPS + WF_VERIFY_STEPS,
  WF_AMEND_DEPTH = 6
};

/* Append WF_FUNC_COUNT function types to B (no count prefix). Returns 1 on ok. */
int wf_types(WfBuf *b);
/* Type index of local function K given TYPE_BASE. */
unsigned wf_func_type(unsigned k, unsigned type_base);
/* Append WF_FUNC_COUNT size-prefixed code entries to B. Returns 1 on ok. */
int wf_code(WfBuf *b, uint32_t func_base, uint32_t type_base, uint32_t mem_base);
/* Fill a 136-byte Montgomery modulus record at DST for M; optional R mod M in ONE_OUT. */
void wf_fill_mod_record(unsigned char *dst, const Modulus *m, Fe *one_out);
/* Fill OUT with the constant data blob placed at mem_base. Returns 1 on ok. */
int wf_data(unsigned char out[WF_DATA_BYTES]);
/* Write a standalone test Wasm module (exports memory, sha256, frost_verify). */
int wf_test_module(FILE *out, FILE *err);

#endif
