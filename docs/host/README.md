# TinyCC Wasm host kit

This kit compiles a small typed language to a WebAssembly MVP module.
One C99 program, `build/langc`, holds the parser, the checker, the
evaluator, the lowering to a first-order IR and the Wasm writer.
TinyCC builds it.

## Shared files

This kit and `hosts/tcc-evm` share these files. `TCC_SHARED` in the root
`Makefile` lists them:

- the source: the front end (`src/front/`), `src/ir.h`, `src/target.h`
  and `src/main.c`
- the domain and its embed tool: `domain/` and `gen/`
- the examples: `examples/`
- the shared tests: `test/parse/`, `test/check/`, `test/eval/`, `test/ir/`,
  `test/grid.awk`, `test/review.sh` and `test/fronttool.c`
- `.gitignore`

`make check` at the template root compares each shared entry in the two
kits with `diff -r`. It fails when a shared file is different in the two
kits or is missing from one kit. When you change a shared file, make the
same change in `hosts/tcc-evm`.

These files are specific to this kit:

- the target file: `src/wasm.c`
- the target test file: `test/run-wasm.mjs`
- the build and gate files: `Makefile`, `test/gate.sh` and `PIN`
- the docs: `README.md`, `FORMERS.md` and `docs/CAPABILITY.md`

## Build

From the template root:

```sh
make -C hosts/tcc-wasm build
make -C hosts/tcc-wasm check
make -C hosts/tcc-wasm check-clang
```

`build` runs `tcc -run gen/embed.c` to copy `domain/domain.lang` into
`build/domain.c`. Then it builds `build/langc` with
`tcc -std=c99 -Wall -Werror`. The domain is part of the executable.
`check-clang` compiles the same sources with
`cc -std=c99 -Wall -Wextra -Wswitch-enum -Werror -fsyntax-only`.
`check` does both steps, then runs `test/gate.sh`.
The gate needs `node`, `wasm-validate` and `wasm-objdump` on the `PATH`.
`PIN` records the tool versions of the last GREEN gate.
The build and the gate need no network access.

## Source language

A program is a sequence of `def NAME : TYPE := TERM`. A line comment
starts with `--`. Lambdas are `fun (x : A) => t`. There is no text type.

Core names: types `Nat Flag Prod Sum Option List Eq`, values
`flagYes flagNo pair first second inl inr either none some option nil cons
pure map bind fold unfold filter pack witness payload refl symm trans
transport cong`, Nat operations `natAdd natSub natMul natEq natLe`, and the
Flag eliminator `flagIf b yes no`. `Type 0 : Type 1` is the universe
chain. `Sigma (x : A) B` and `(x : A) * B` are dependent pairs.
`FORMERS.md` gives the status of each former.

The compiler enforces these rules:

| Rule | Code | The compiler refuses |
|---|---|---|
| R1 | `REFUSE_DATA` | a `family` declaration in a program |
| R2 | `REFUSE_AXIOM` | an `axiom` declaration |
| R3 | `REFUSE_REC` | `def rec`, or a definition that refers to itself or to a later definition |
| R4 | `REFUSE_NAME` | a core name, a domain name, a reserved name or a repeated name as a new definition |

## CLI

```sh
build/langc check PROG
build/langc eval PROG NAME [ARGS...]
build/langc ir PROG
build/langc cost PROG
build/langc abi PROG
build/langc build PROG -o OUT [--runtime] [--meter]
build/langc obligations PROG
build/langc scan MODULE.wasm
```

- `check` prints `ok`, or refuses the program.
- `eval` prints the normal form of `NAME`. Each argument is a decimal
  number (or `Nu` / `0x...` for `U256` / `Addr`). `eval` checks the
  program first, so an open trap obligation refuses with `REFUSE_TRAP`.
  `eval` has no `trap` result (rule R1) and stays budget-free
  (Q-S4-4 (a)).
- `ir` prints the first-order IR. It has one `func` for each entry.
- `cost` prints `NAME steps=S heap=H depth=D` for each entry (`S` at
  most `IR_COST_LIMIT` = 2^32 IR steps, `H` at most `IR_HEAP_LIMIT` =
  2^30 bytes, call depth `D = 1`; Q-S4-1 (a), Q-S4-2 (a)). An entry
  with no constant heap or steps bound, or above a limit, refuses with
  `REFUSE_LOWER`.
- `abi` prints the name of each entry, one for each line.
- `build` writes the Wasm module to `OUT`. On this target, `--runtime`
  gives the same bytes. `--meter` adds the exported mutable `i64`
  global `$steps` and counts the IR steps of each call; plain builds
  omit global 1 and meter code.
- `obligations` prints each open trap obligation with its fix hint.
- `scan` checks the code section of `MODULE.wasm` for trap opcodes
  (exit 1 on any trap opcode).

The exit status is 0 for success, 1 for a refused program and 2 for a
usage or IO error. A diagnostic on stderr has the form
`langc: CODE: DEF: message`.

## Entries

An entry is a top-level program definition whose declared type is `A` or
`Entry A`, or a first-order function from `Nat`, `Flag`, `U256` or `Addr`
arguments to `A` or `Entry A` (where `A` is `Nat`, `Flag`, `U256` or
`Addr`; Q-S4-5 (a)). `build` exports each entry by its name and exports
its IR-step cost bound as the immutable `i64` global `NAME$cost` (a
source name cannot contain `$`; Q-S4-2 (a)). The module exports its
memory as `memory`, or `$memory` if an entry is named `memory`, and with
`--meter` exports the mutable `i64` global `$steps`. A `Nat` or `Flag`
parameter is an `i64`. A `U256` or `Addr` parameter is four `i64`
parameters, limb 0 first. Other definitions are not exported.

Each entry has two `i64` results: the status and the value. Status 0 is
`ok`, and the value is the result (for `Entry A`, `ok v` gives `(0, v)`).
For a `U256` or `Addr` result, the value is a pointer to the word in the
exported memory, good until the next call. Status 1 is `refused`: for a
bad argument, the value is the 1-based position of the first bad argument
(a `Flag` larger than 1 or an `Addr` larger than 2^160 - 1); for `Entry
A`, `refused c` gives `(1, c)`. Status 2 is `underfunded`: when the host
import `env.budget_left` returns less than the entry's IR-step bound `B`,
the prologue returns `(2, B)` (`Underfunded B`, Q-S3-13); for `Entry A`,
`underfunded n` gives `(2, n)`. `test/run-wasm.mjs --budget N` sets
`env.budget_left` (default 2^64 - 1) and prints `underfunded NEED` for
status 2; `test/run-wasm.mjs --costs FILE` verifies and prints each
`NAME$cost` export.

`Nat` is an unsigned 64-bit integer. `natAdd` and `natMul` have a
no-overflow obligation (2^64 - 1): the checker discharges it or refuses
the program with `REFUSE_TRAP` (rule R1). `natSub` stops at 0. `Flag` is
0 or 1.

## Compilation

Compilation is partial evaluation. The compiler normalizes the body of
each entry with the parameters as free variables. Types and universes erase.
Proof contents erase, and no trap flag remains. A lambda stays only as the direct function argument of
`fold`, `unfold`, `map`, `bind`, `filter`, `either` or `option`. The
lowering puts its body into a loop or a branch. The lowering refuses
programs outside the first-order Wasm subset with a HOST-LIMIT code
(see `docs/host/CAPABILITY.md` and `SPEC.md`):

- `REFUSE_RUNTIME_CLOSURE`: a function value must exist at run time.
- `REFUSE_RUNTIME_TREE`: a fold walks a tree that exists only at run time.
- `REFUSE_ENTRY`: an `Entry` value exists at run time outside the result
  of an entry (Q-S4-5 (a)).
- `REFUSE_WORD` (G1, `hash`, EC and zk operations until S6), `REFUSE_MAP`
  (run-time `Map`) and `REFUSE_ELIM` (`elim` on a run-time value).

## No traps (rule R1)

A program that can trap does not compile. The checker discharges the
obligation of each operation that can trap (for example the overflow of
`natAdd` and `natMul`), or it refuses the program with `REFUSE_TRAP` and
a fix hint. `langc eval` computes only the selected arm of `flagIf`, and
it has no `trap` result. The lowering gives each value one word, with no
trap flag, and a heap field keeps one word. The Wasm module has no trap
opcode: the gate scans the code section of each module (`langc scan`).

The lowering lowers a value one time in a block. The blocks in that
block use the same result, but the two arms of a branch do not share
results.

Decision record: the repository owner ruled rule R1 and the S3 lowering
(`docs/PLAN.md` sections 1 and 10).

## Wasm layout

- The module has one fixed memory (its minimum is its maximum, with no
  `memory.grow`). Global 0 is the mutable `i64` heap pointer. With
  `--meter`, global 1 is the mutable `i64` step counter exported as
  `$steps` (omitted in plain builds). Global `1 + meter + K` is the
  immutable `i64` IR-step bound of entry K, exported as `NAME$cost`
  (Q-S4-2 (a)).
- Function 0 is the host import `env.budget_left` of type `() -> i64`
  (S4 U3a).
- Function 1 is the internal allocator `alloc (bytes : i32) -> i64`. It
  increases the heap pointer. The bound pass (`src/bound.c`,
  `src/bound.h`) gives each entry a constant heap bound (at most
  `IR_HEAP_LIMIT` = 2^30 bytes; Q-S3-8 (a)) and a constant IR-step cost
  bound B (at most `IR_COST_LIMIT` = 2^32 steps; Q-S4-1 (a): the
  prologue constant `1 + P` for `P` IR parameters plus 1 for each IR
  statement run), and the memory holds the largest heap bound. A loop
  whose body holds a list walk (`cells`, such as `bind` on a run-time
  list) unrolls up to `IR_UNROLL_CAP = 16` iterations (`IR_UNROLL_WORK =
  1024` per pass; Q-S4-3 (a), S4 U5), lifting the S3 `bind` HOST-LIMIT
  within the unroll, heap and steps limits. An entry with no constant
  heap or steps bound, with a list walk in an open loop or a loop above
  `IR_UNROLL_CAP`, or above a limit refuses with `REFUSE_LOWER`.
- Function `2 + K` is entry K. With `--meter`, the entry first sets
  `$steps` to `1 + P` and adds 1 before each IR statement. Next, it
  calls `env.budget_left`; if the unsigned result is less than B, it
  returns `(2, B)` (`Underfunded B`, Q-S3-13). Then it sets the heap
  pointer to 0, so each call starts with an empty heap, and decodes each
  argument: a `Flag` larger than 1 or an `Addr` larger than 2^160 - 1
  gives status 1 and its 1-based position.
- A word is 8 bytes. A heap block holds the tag in word 0 and field K in
  word 1 + K.
- A tag switch is nested blocks and `br_table`. The default label is the
  last arm, so no tag value traps. Each function body ends with `return`,
  with no filler.

## Domain slot

`domain/domain.lang` holds the families and the operations of the domain.
Only this file can declare a `family` (rule R1). `domain/README.md` tells
how to replace the sample domain.

## Gate

`make -C hosts/tcc-wasm check` prints these lines when it is GREEN:

| Line | What the gate does |
|---|---|
| `examples: 10 checked, 0 failed` | `langc check` accepts each `examples/*.lang` file |
| `parse refusals: 9 checked` | each `test/parse` file fails with the code in `test/parse/expect.txt`; one file has 1100 nested parentheses |
| `check refusals: 61 checked` | each `test/check` mutant fails with the code in `test/check/expect.txt`; the `TYPE_REFL` message shows both normal forms |
| `evals: 41 checked` | `langc eval` gives each result in `test/eval/expect.txt` |
| `obligations: 9 files checked` | each file of the obligation rows gives the obligations that the gate expects (S2) |
| `restrict: 10 checked` | `langc check` accepts each restrict-lang copy in `test/restrict` |
| `restrict evals: 75 checked` | `langc eval` gives each result in `test/restrict/expect.txt` |
| `ir: 10 lowered` | `langc ir` lowers each example, with one `func` for each `abi` line |
| `wasm: 14 modules valid` | `langc build` writes a module for each example and for `test/ir/spine.lang`, `test/ir/lazy.lang`, `test/ir/proof-trap.lang` and `test/ir/words.lang`; `wasm-validate` and `wasm-objdump -x` accept it |
| `differential: 1679 cases, 0 mismatches` | node runs each entry on the grid of `test/grid.awk`; each result is equal to the `langc eval` result |
| `scan: 14 modules compared, 0 trap sites` | `langc scan` finds no trap opcode in the code section of each module (`test/scan/expect.txt`) |
| `decode: 13 rows checked` | node calls entries with a bad argument; each call gives status 1 and the position of the argument (Q-S3-13) |
| `underfunded: 6 rows checked` | node calls each entry of `test/ir/decode.lang` at budget `B - 1` (`underfunded B`) and at budget `B` (Q-S4-4 (a)) |
| `words: 33 rows checked` | node calls the word entries of `test/ir/words.lang` and reads each `U256` or `Addr` result from `memory` (Q-S3-14) |
| `entry status: 5 rows checked` | node checks status 0, 1 and 2 and budget `B - 1` / `B` on `tier` (`Entry Nat`) in `examples/entries.lang` (Q-S4-5 (a)) |
| `cost globals: 15 modules, 68 entries checked` | `test/run-wasm.mjs --costs` checks each exported immutable `NAME$cost` global against `langc cost` (Q-S4-2 (a)) |
| `cost: 8 rows checked` | `langc cost` reports one bound line per entry and matches hand-counted pins (S4 U1) |
| `metered: 1679 cases, 0 over bound` | `langc build --meter` runs each grid case, matches the plain result, passes `langc scan` and stays at most the `langc cost` steps bound (Q-S4-1 (a)) |
| `gate: 0 failures` | the sum of all failures |

The gate also checks the usage and IO exit codes, five `eval` refusals,
`test/ir/closure.lang` (`REFUSE_RUNTIME_CLOSURE`), `test/ir/tree.lang`
(`REFUSE_RUNTIME_TREE`), `test/ir/entry.lang` (`REFUSE_ENTRY`),
`test/ir/bind-walk.lang`, `test/ir/unbounded.lang` and `test/ir/steps.lang`
(`REFUSE_LOWER`), the `$memory` export on `test/ir/decode.lang`, the 15
eval cases of `test/ir/spine.lang` (including `bindUp` and `bindSkip`) and
the absence of em-dashes and en-dashes in the kit.
`perl bin/doc-check.pl hosts/tcc-wasm` must report 0 problems.

## Known limits

- A `fold` over a bare `nil` cannot infer its type (`TYPE_INFER`). Use a
  definition with a declared `List` type.
- With no expected type, `either`, `map` and `cong` take the result type
  of the function at a fresh variable. A dependent result needs a
  declared type.
- A definition whose result is not `Nat`, `Flag`, `U256`, `Addr` or
  `Entry A` (for one of those four types) is not an entry. `ir`, `cost`
  and `abi` skip it.
- `langc eval` stops after 20000000 steps (`EVAL_FUEL`) and stays
  budget-free (Q-S4-4 (a)). Every lowered Wasm entry has a static
  IR-step bound at most `IR_COST_LIMIT` (2^32 steps), enforced at entry
  against `env.budget_left`; loops in lowered entries require constant
  bounds (at most `IR_UNROLL_CAP = 16` when the body holds a list walk).
  The grid uses large values only for entries with no loop.
- The arena of `langc` and the Wasm memory each stop at 1 GiB.
- Source files are at most 1 MiB. `Nat` literals are at most
  18446744073709551615.
