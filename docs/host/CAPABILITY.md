# TinyCC Wasm host capability

This file holds host facts only. Put the facts of your domain in the
`probe/CAPABILITY.md` of your language. Paths are relative to the host
kit, or to the root of a generated language. The numbers were measured
on 2026-10-08 on AArch64 Darwin.

## Toolchain

- TinyCC 0.9.28rc (AArch64 Darwin) builds `build/langc` with
  `-std=c99 -Wall -Werror` (`Makefile:4`). `PIN` has the exact version.
- `cc -Wall -Wextra -Wswitch-enum -Werror -fsyntax-only` checks the same
  sources (`make check-clang`, `Makefile:5`). Each switch on an enum names
  every case and has no default arm.
- `tcc -run gen/embed.c` turns `domain/domain.lang` into `build/domain.c`
  at build time (`Makefile:17`). The domain is part of the executable.
- The kit uses the C99 `uint64_t` type for `Nat`. Unsigned arithmetic in
  C wraps modulo 2^64, so the evaluator and the IR use explicit carry
  tests to find an overflow.
- `src/wasm.c` writes the Wasm binary format directly: the type, import,
  function, memory, global, export and code sections, with LEB128
  numbers. It needs no library. The gate validates each module with
  `wasm-validate` and `wasm-objdump -x`, and runs it in node.

## Values

- `Nat` is an unsigned 64-bit integer. The lexer refuses a literal larger
  than 18446744073709551615 (`test/parse/nat-range.lang`).
- `natAdd` and `natMul` have a no-overflow obligation: the checker
  discharges it or refuses the program with `REFUSE_TRAP` (rule R1).
  `natSub` stops at 0. `README.md` gives the rule.
- There is no text type. The lexer refuses `"` (`test/parse/string.lang`).
- On Wasm, each value is one word, with no trap flag. The module has no
  trap opcode (the scan row of the gate).

## Overflow tests on Wasm

- `ADD_CARRY` is `a + b < a`, modulo 2^64 (`src/wasm.c:242`).
- `MUL_CARRY` is `b > (2^64 - 1) / max(a, 1)` with guarded `i64.div_u`
  (`src/wasm.c:245`). The Wasm MVP has no 128-bit product. The test is
  exact: for a > 0, a * b <= 2^64 - 1 if and only if
  b <= floor((2^64 - 1) / a). For a = 0 the product is 0, and the test
  gives 0 for each b.
- `SUB` is `select(a - b, 0, a >= b)`.
- The differential grid holds the edge values (`test/grid.awk`). Node
  and `langc eval` agree on each of the 1679 cases.

## Limits

- The checker and the evaluator stop at a depth of 2000
  (`src/front/check.c:14`, `src/front/core.h:17`). The parser stops at a
  nesting of 1000 (`src/front/parser.c:16`). These limits keep the C
  stack bounded. `test/gate.sh` checks a nesting of 1100 parentheses.
- The evaluator has a fuel of 20000000 steps (`src/front/core.h:18`) and
  stays budget-free (Q-S4-4 (a)). An unguarded loop of 2^32 iterations
  stops with `EVAL_FUEL` (before S4 U1 added `natLe n 65536` to `square`
  in `examples/entries.lang`, `square 4294967296` stopped after 0.91 s
  user and 0.48 s system CPU time). For this reason the differential grid
  uses values of 2^32 and more only for entries with no loop.
- All memory of `langc` comes from one arena with a limit of 1 GiB
  (`src/main.c:11`). A run that reaches it stops with `OOM`.
- The Wasm memory is fixed (minimum equals maximum, no `memory.grow`, no
  allocator trap) and sized to the largest entry heap bound, capped at
  `IR_HEAP_LIMIT` = 1 GiB (2^30 bytes, `src/bound.h:10`).
- Each Wasm entry has a static IR-step bound capped at `IR_COST_LIMIT` =
  2^32 steps (`src/bound.h:11`), printed by `langc cost FILE` (`NAME
  steps=S heap=H depth=D`), exported as the immutable `i64` global
  `NAME$cost`, checked against the import `env.budget_left` (status 2
  `Underfunded B` when below B), and measurable with `langc build PROG -o
  OUT --meter` (exported mutable `i64` global `$steps`).
- The Wasm writer stops at a statement nesting of 2000 (`src/wasm.c:40`).
  The IR printer stops at 4000 (`src/front/lower.c:17`).
- A loop over a list spine uses heap-relative fuel `cells`
  (`src/front/lower.c:1103`, `floor(heap_bytes / 24)` in `src/bound.c`).
  A loop whose body holds `cells` (such as `bind` on a run-time list)
  unrolls up to `IR_UNROLL_CAP = 16` iterations (`src/bound.h:12`,
  within `IR_UNROLL_WORK = 1024` total unrolled iterations per pass,
  `src/bound.c:31`); an open count or count above `IR_UNROLL_CAP` refuses
  with `REFUSE_LOWER` (`test/ir/bind-walk.lang`).
- Source files are at most 1 MiB (`src/front/front.h:7`).
- A governed program (S5) has at most 64 members, at most 64
  parameters and at most 256 chain links (`src/front/gov.h`). Its
  module puts the governance slot (2232 bytes) and the verifier
  constants in Section 11 data segment 0 (3096 bytes at address 0) and
  starts the per-call heap at 13992 (`src/wasm_frost.h`).
- The governed `amend` export and the FROST verifier are not IR:
  `src/wasm.c` and `src/wasm_frost.c` write them as zero-trap Wasm MVP
  code with internal calls to a fixed depth of 6 (`amend ->
  frost_verify -> secp_mul -> secp_add -> secp_double -> fe_mul`) and
  an exact bound of 13406 IR steps (`amend$cost`).

## Measured numbers

- `make check` runs 1679 differential cases and 1679 metered cases (0
  over bound) on 14 modules, checks 68 `NAME$cost` globals across 15
  modules, 6 underfunded rows, 5 entry status rows and 8 cost rows, with
  0 mismatches and 0 trap sites.
- `langc build examples/entries.lang -o OUT` writes a plain module of
  2530 bytes for 14 entries (`--meter` adds `$steps` and step-counter
  code).
- The S5 rows check 6 governed modules (34 reader cases), 26 Wasm
  verifier vectors (11 refusals) and 15 `amend` rows (11 refusals),
  with 0 mismatches, 0 over bound and 0 trap sites. `build/fronttool
  --frost-wasm DIR` writes the standalone verifier module `frost.wasm`
  (5783 bytes). `build/fronttool` checks 38 SHA-256 vectors, 60
  secp256k1 checks and 73 FROST vectors.

## HOST-LIMIT reasons

The IR is first-order (`src/ir.h`). It has words, heap blocks, branches,
counted loops and bounded loops. It has no calls, no function values and
no stack of its own. Programs outside this subset refuse with a
HOST-LIMIT code. These are not defects.

- `REFUSE_RUNTIME_CLOSURE` (`src/front/lower.c:593`): a function value
  must exist at run time, for example as the result of a `fold`. The IR
  has no closures. `test/ir/closure.lang` is the gate case.
- `REFUSE_RUNTIME_TREE` (`src/front/lower.c:1317`): a `fold` walks a
  value of a family with two or more recursive fields, and the value
  exists only at run time. A loop walks one spine. A tree needs recursion
  or an explicit stack. `test/ir/tree.lang` is the gate case.
- `REFUSE_ENTRY` (`src/front/lower.c:614`): an `Entry` value exists at
  run time outside the result of an entry (Q-S4-5 (a));
  `test/ir/entry.lang` is the gate case. An entry whose result type is
  `Entry A` (`A` in `Nat`, `Flag`, `U256`, `Addr`) lowers directly to
  status 0, 1 or 2.
- `REFUSE_WORD` (`src/front/lower.c:598`, G1, `hash`, EC and zk
  operations until S6), `REFUSE_MAP` (`src/front/lower.c:603`, run-time
  `Map`) and `REFUSE_ELIM` (`src/front/lower.c:608`, `elim` on a run-time
  value).

`bind` on a run-time list is no longer a blanket HOST-LIMIT: it lowers
when the outer loop has a constant count at most `IR_UNROLL_CAP = 16`
and fits `IR_HEAP_LIMIT` and `IR_COST_LIMIT` (`bindUp` and `bindSkip` in
`test/ir/spine.lang:28-29`; `bindBig` in `test/ir/bind-walk.lang:10`
refuses with `REFUSE_LOWER`).
