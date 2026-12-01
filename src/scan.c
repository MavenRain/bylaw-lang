/* The opcode scan (S3 U1, PLAN sections 2 and 7). `langc scan MODULE.wasm`
   decodes a Wasm 1.0 module: the header, the sections, the function imports
   (for the function index) and each instruction of the code section with its
   immediates. It lists each trap opcode site. It admits `i64.div_u` only in
   the T-8 shape. Then it writes one count line for each opcode.

   Exit 0: no trap opcode. Exit 1: one or more trap opcodes. Exit 2: usage, IO
   or a decode error. The decode fails closed: an opcode that is not in Wasm
   1.0, a bad immediate or a size that does not agree is an error with its
   offset. The decoder never skips an opcode. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "target.h"

#define SCAN_MAX_BYTES ((long)1 << 26)
#define SCAN_WINDOW 5u

enum {
  SCAN_BLOCK = 0x02,
  SCAN_LOOP = 0x03,
  SCAN_IF = 0x04,
  SCAN_END = 0x0B,
  SCAN_SELECT = 0x1B,
  SCAN_LOCAL_GET = 0x20,
  SCAN_I64_CONST = 0x42,
  SCAN_I64_EQZ = 0x50,
  SCAN_I64_DIV_U = 0x80,
  SCAN_SECTION_IMPORT = 2,
  SCAN_SECTION_CODE = 10,
  SCAN_SECTION_LAST = 11
};

typedef enum {
  IMM_NONE,
  IMM_BLOCK,
  IMM_INDEX,
  IMM_BR_TABLE,
  IMM_CALL_INDIRECT,
  IMM_MEMARG,
  IMM_ZERO,
  IMM_I32,
  IMM_I64,
  IMM_F32,
  IMM_F64,
  IMM_UNKNOWN
} Imm;

/* The immediates of each Wasm 1.0 opcode. An opcode in no range is unknown. */
static const struct {
  unsigned lo;
  unsigned hi;
  Imm imm;
} IMMS[] = {
  {0x00, 0x01, IMM_NONE}, {0x02, 0x04, IMM_BLOCK}, {0x05, 0x05, IMM_NONE},
  {0x0B, 0x0B, IMM_NONE}, {0x0C, 0x0D, IMM_INDEX}, {0x0E, 0x0E, IMM_BR_TABLE},
  {0x0F, 0x0F, IMM_NONE}, {0x10, 0x10, IMM_INDEX}, {0x11, 0x11, IMM_CALL_INDIRECT},
  {0x1A, 0x1B, IMM_NONE}, {0x20, 0x24, IMM_INDEX}, {0x28, 0x3E, IMM_MEMARG},
  {0x3F, 0x40, IMM_ZERO}, {0x41, 0x41, IMM_I32},   {0x42, 0x42, IMM_I64},
  {0x43, 0x43, IMM_F32},  {0x44, 0x44, IMM_F64},   {0x45, 0xBF, IMM_NONE},
};

/* The opcodes that can trap (PLAN section 2). Loads and stores are not in the
   list: under Q-S3-8 (a) each access is in range. */
static const struct {
  unsigned op;
  const char *name;
} TRAPS[] = {
  {0x00, "unreachable"},     {0x11, "call_indirect"},   {0x40, "memory.grow"},
  {0x6D, "i32.div_s"},       {0x6E, "i32.div_u"},       {0x6F, "i32.rem_s"},
  {0x70, "i32.rem_u"},       {0x7F, "i64.div_s"},       {0x80, "i64.div_u"},
  {0x81, "i64.rem_s"},       {0x82, "i64.rem_u"},       {0xA8, "i32.trunc_f32_s"},
  {0xA9, "i32.trunc_f32_u"}, {0xAA, "i32.trunc_f64_s"}, {0xAB, "i32.trunc_f64_u"},
  {0xAE, "i64.trunc_f32_s"}, {0xAF, "i64.trunc_f32_u"}, {0xB0, "i64.trunc_f64_s"},
  {0xB1, "i64.trunc_f64_u"},
};

#define TRAP_COUNT (sizeof TRAPS / sizeof TRAPS[0])

/* The bytes of the module. Reads stop at LIMIT: the end of the current
   section or body. */
typedef struct {
  const unsigned char *bytes;
  size_t size;
  size_t pos;
  size_t limit;
  FILE *err;
} Reader;

/* An instruction and its first immediate (an index or a constant). */
typedef struct {
  unsigned op;
  uint64_t imm;
} Insn;

typedef struct {
  Reader r;
  FILE *out;
  uint64_t func;
  Insn last[SCAN_WINDOW]; /* the last instructions of the body */
  size_t seen;            /* the instructions of the body so far */
  size_t counts[TRAP_COUNT];
  size_t admitted;
  size_t total;
} Scan;

static int fail_at(const Reader *r, size_t at, const char *what) {
  fprintf(r->err, "langc: SCAN_DECODE: -: offset 0x%06lx: %s\n", (unsigned long)at, what);
  return 0;
}

static int fail(const Reader *r, const char *what) {
  return fail_at(r, r->pos, what);
}

static int get_byte(Reader *r, unsigned *out) {
  if (r->pos >= r->limit) return fail(r, "the data ends before the section or body ends");
  *out = r->bytes[r->pos];
  r->pos++;
  return 1;
}

static int skip_bytes(Reader *r, uint64_t n) {
  if (n > r->limit - r->pos) return fail(r, "the data ends before the section or body ends");
  r->pos += (size_t)n;
  return 1;
}

/* An LEB128 number of BITS bits, signed when IS_SIGNED is 1. The number has at
   most ceil(BITS / 7) bytes. In the last byte, the bits after the value are 0
   (unsigned) or copies of the sign bit (signed). */
static int get_leb(Reader *r, unsigned bits, int is_signed, uint64_t *out) {
  size_t at = r->pos;
  uint64_t value = 0;
  unsigned shift = 0;
  unsigned byte = 0x80u;
  int ok = 1;
  for (; ok && (byte & 0x80u) != 0; shift += 7u) {
    ok = (shift < bits || fail_at(r, at, "an LEB128 number is too long")) && get_byte(r, &byte);
    value |= ok ? (uint64_t)(byte & 0x7Fu) << shift : 0;
  }
  if (!ok) return 0;
  unsigned used = bits - (shift - 7u);
  unsigned low = byte & 0x7Fu;
  unsigned rest = used >= 7u ? 0u : low >> (is_signed ? used - 1u : used);
  unsigned all = used >= 7u || !is_signed ? 0u : (1u << (8u - used)) - 1u;
  if (rest != 0 && rest != all) return fail_at(r, at, "an LEB128 number has bad unused bits");
  int negative = is_signed && (low & 0x40u) != 0 && shift < 64u;
  *out = negative ? value | (~(uint64_t)0 << shift) : value;
  return 1;
}

static int get_u32(Reader *r, uint64_t *out) {
  return get_leb(r, 32u, 0, out);
}

static int is_valtype(unsigned byte) {
  return byte >= 0x7Cu && byte <= 0x7Fu;
}

static int want_zero(Reader *r) {
  unsigned byte = 0;
  return get_byte(r, &byte) && (byte == 0 || fail_at(r, r->pos - 1u, "a reserved byte is not 0"));
}

static Imm imm_kind(unsigned op) {
  for (size_t i = 0; i < sizeof IMMS / sizeof IMMS[0]; i++) {
    if (op >= IMMS[i].lo && op <= IMMS[i].hi) return IMMS[i].imm;
  }
  return IMM_UNKNOWN;
}

static size_t trap_index(unsigned op) {
  for (size_t i = 0; i < TRAP_COUNT; i++) {
    if (TRAPS[i].op == op) return i;
  }
  return TRAP_COUNT;
}

/* Reads the immediates of OP (at offset AT). IMM gets the first one. */
static int read_imm(Reader *r, unsigned op, size_t at, uint64_t *imm) {
  uint64_t n = 0;
  unsigned byte = 0;
  int ok = 1;
  switch (imm_kind(op)) {
    case IMM_NONE:
      return 1;
    case IMM_BLOCK:
      return get_byte(r, &byte) && (byte == 0x40u || is_valtype(byte) || fail_at(r, at + 1u, "a bad block type"));
    case IMM_INDEX:
      return get_u32(r, imm);
    case IMM_BR_TABLE:
      ok = get_u32(r, &n);
      for (uint64_t i = 0; ok && i < n; i++) ok = get_u32(r, imm);
      return ok && get_u32(r, imm);
    case IMM_CALL_INDIRECT:
      return get_u32(r, imm) && want_zero(r);
    case IMM_MEMARG:
      return get_u32(r, &n) && get_u32(r, imm);
    case IMM_ZERO:
      return want_zero(r);
    case IMM_I32:
      return get_leb(r, 32u, 1, imm);
    case IMM_I64:
      return get_leb(r, 64u, 1, imm);
    case IMM_F32:
      return skip_bytes(r, 4u);
    case IMM_F64:
      return skip_bytes(r, 8u);
    case IMM_UNKNOWN:
      fprintf(r->err, "langc: SCAN_DECODE: -: offset 0x%06lx: opcode 0x%02X is not in Wasm 1.0\n", (unsigned long)at, op);
      return 0;
  }
  return 0;
}

/* K = 1 is the newest instruction before the current one. */
static const Insn *back(const Scan *sc, size_t k) {
  return &sc->last[(sc->seen - k) % SCAN_WINDOW];
}

/* T-8 (PLAN section 2): the 5 instructions before `i64.div_u` are
   `i64.const 1`, `local.get X`, `local.get X`, `i64.eqz` and `select`. The
   divisor is X when X is not 0, else 1, so it is never 0. */
static int t8_shape(const Scan *sc) {
  return sc->seen >= SCAN_WINDOW && back(sc, 5)->op == SCAN_I64_CONST && back(sc, 5)->imm == 1u &&
         back(sc, 4)->op == SCAN_LOCAL_GET && back(sc, 3)->op == SCAN_LOCAL_GET && back(sc, 4)->imm == back(sc, 3)->imm &&
         back(sc, 2)->op == SCAN_I64_EQZ && back(sc, 1)->op == SCAN_SELECT;
}

static void report(Scan *sc, size_t at, unsigned op) {
  size_t k = trap_index(op);
  int admit = op == SCAN_I64_DIV_U && t8_shape(sc);
  if (k == TRAP_COUNT) return;
  fprintf(sc->out, "%lu %06lx %s%s\n", (unsigned long)sc->func, (unsigned long)at, TRAPS[k].name, admit ? " admitted" : "");
  sc->admitted += admit ? 1u : 0u;
  sc->counts[k] += admit ? 0u : 1u;
  sc->total += admit ? 0u : 1u;
}

/* Decodes one instruction and keeps the block depth. */
static int scan_insn(Scan *sc, size_t *depth) {
  Reader *r = &sc->r;
  size_t at = r->pos;
  Insn insn = {0, 0};
  if (!get_byte(r, &insn.op) || !read_imm(r, insn.op, at, &insn.imm)) return 0;
  *depth += insn.op == SCAN_BLOCK || insn.op == SCAN_LOOP || insn.op == SCAN_IF ? 1u : 0u;
  *depth -= insn.op == SCAN_END ? 1u : 0u;
  report(sc, at, insn.op);
  sc->last[sc->seen % SCAN_WINDOW] = insn;
  sc->seen++;
  return 1;
}

/* One body: the local declarations, then the instructions up to the `end` at
   depth 0, which must be the last byte of the body. */
static int scan_body(Scan *sc) {
  Reader *r = &sc->r;
  uint64_t groups = 0;
  uint64_t n = 0;
  unsigned type = 0;
  size_t depth = 1;
  int ok = get_u32(r, &groups);
  for (uint64_t i = 0; ok && i < groups; i++) {
    ok = get_u32(r, &n) && get_byte(r, &type) && (is_valtype(type) || fail_at(r, r->pos - 1u, "a bad local type"));
  }
  sc->seen = 0;
  while (ok && depth > 0) ok = scan_insn(sc, &depth);
  return ok && (r->pos == r->limit || fail(r, "the body has bytes after its last end"));
}

static int scan_code(Scan *sc, uint64_t imports) {
  Reader *r = &sc->r;
  size_t section_end = r->limit;
  uint64_t count = 0;
  uint64_t size = 0;
  int ok = get_u32(r, &count);
  for (uint64_t i = 0; ok && i < count; i++) {
    ok = get_u32(r, &size) && (size <= section_end - r->pos || fail(r, "a body is larger than its section"));
    r->limit = ok ? r->pos + (size_t)size : section_end;
    sc->func = imports + i;
    ok = ok && scan_body(sc);
    r->limit = section_end;
  }
  return ok;
}

static int skip_name(Reader *r) {
  uint64_t len = 0;
  return get_u32(r, &len) && skip_bytes(r, len);
}

static int skip_limits(Reader *r) {
  unsigned flag = 0;
  uint64_t n = 0;
  return get_byte(r, &flag) && (flag <= 1u || fail_at(r, r->pos - 1u, "a bad limits flag")) && get_u32(r, &n) &&
         (flag == 0 || get_u32(r, &n));
}

static int import_desc(Reader *r, unsigned kind, uint64_t *funcs) {
  uint64_t n = 0;
  unsigned byte = 0;
  switch (kind) {
    case 0x00:
      *funcs += 1u;
      return get_u32(r, &n);
    case 0x01:
      return get_byte(r, &byte) && (byte == 0x70u || fail_at(r, r->pos - 1u, "a bad table type")) && skip_limits(r);
    case 0x02:
      return skip_limits(r);
    case 0x03:
      return get_byte(r, &byte) && (is_valtype(byte) || fail_at(r, r->pos - 1u, "a bad global type")) &&
             get_byte(r, &byte) && (byte <= 1u || fail_at(r, r->pos - 1u, "a bad global mutability"));
    default:
      return fail_at(r, r->pos - 1u, "a bad import kind");
  }
}

static int scan_imports(Reader *r, uint64_t *funcs) {
  uint64_t count = 0;
  unsigned kind = 0;
  int ok = get_u32(r, &count);
  for (uint64_t i = 0; ok && i < count; i++) ok = skip_name(r) && skip_name(r) && get_byte(r, &kind) && import_desc(r, kind, funcs);
  return ok;
}

/* One section: the id, the size, then the content. Only the import and code
   sections are decoded; the decode must end at the section size. */
static int scan_section(Scan *sc, uint64_t *imports) {
  Reader *r = &sc->r;
  size_t at = r->pos;
  unsigned id = 0;
  uint64_t size = 0;
  int ok = get_byte(r, &id) && (id <= SCAN_SECTION_LAST || fail_at(r, at, "an unknown section id")) && get_u32(r, &size) &&
           (size <= r->size - r->pos || fail(r, "a section is larger than the module"));
  if (!ok) return 0;
  r->limit = r->pos + (size_t)size;
  ok = id == SCAN_SECTION_IMPORT ? scan_imports(r, imports) : id == SCAN_SECTION_CODE ? scan_code(sc, *imports) : skip_bytes(r, size);
  ok = ok && (r->pos == r->limit || fail(r, "the section has bytes after its content"));
  r->limit = r->size;
  return ok;
}

static int scan_module(Scan *sc) {
  static const unsigned char HEADER[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
  Reader *r = &sc->r;
  uint64_t imports = 0;
  int ok = r->size >= 8u && memcmp(r->bytes, HEADER, 8u) == 0 ? 1 : fail_at(r, 0, "not a Wasm 1.0 module header");
  r->pos = 8u;
  while (ok && r->pos < r->size) ok = scan_section(sc, &imports);
  return ok;
}

static unsigned char *read_module(const char *path, size_t *size, FILE *err) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    fprintf(err, "langc: IO: -: cannot open %s\n", path);
    return NULL;
  }
  long len = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
  unsigned char *bytes = len >= 0 && len <= SCAN_MAX_BYTES && fseek(file, 0, SEEK_SET) == 0 ? malloc((size_t)len + 1u) : NULL;
  size_t got = bytes == NULL ? 0 : fread(bytes, 1, (size_t)len, file);
  fclose(file);
  if (bytes == NULL || got != (size_t)len) {
    free(bytes);
    fprintf(err, "langc: IO: -: cannot read %s\n", path);
    return NULL;
  }
  *size = got;
  return bytes;
}

int target_scan(const char *path, FILE *out, FILE *err) {
  Scan sc;
  size_t size = 0;
  unsigned char *bytes = read_module(path, &size, err);
  if (bytes == NULL) return 2;
  memset(&sc, 0, sizeof sc);
  sc.r.bytes = bytes;
  sc.r.size = size;
  sc.r.limit = size;
  sc.r.err = err;
  sc.out = out;
  int ok = scan_module(&sc);
  free(bytes);
  if (!ok) return 2;
  for (size_t i = 0; i < TRAP_COUNT; i++) {
    if (sc.counts[i] > 0) fprintf(out, "count %s %lu\n", TRAPS[i].name, (unsigned long)sc.counts[i]);
  }
  if (sc.admitted > 0) fprintf(out, "count i64.div_u-T8 %lu\n", (unsigned long)sc.admitted);
  fprintf(out, "count total %lu\n", (unsigned long)sc.total);
  if (ferror(out)) {
    fputs("langc: IO: -: cannot write the scan\n", err);
    return 2;
  }
  return sc.total == 0 ? 0 : 1;
}
