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
build/langc abi PROG
build/langc build PROG -o OUT [--runtime]
```

- `check` prints `ok`, or refuses the program.
- `eval` prints the normal form of `NAME`. Each argument is a decimal
  number. `eval` checks the program first, so an open trap obligation
  refuses with `REFUSE_TRAP`. `eval` has no `trap` result (rule R1).
- `ir` prints the first-order IR. It has one `func` for each entry.
- `abi` prints the name of each entry, one for each line.
- `build` writes the Wasm module to `OUT`. On this target, `--runtime`
  gives the same bytes.

The exit status is 0 for success, 1 for a refused program and 2 for a
usage or IO error. A diagnostic on stderr has the form
`langc: CODE: DEF: message`.

## Entries

An entry is a top-level program definition whose declared type is `Nat`,
`Flag`, `U256` or `Addr`, or a first-order function from arguments of
these types to a result of these types. `build` exports each entry by
its name. The module exports its memory as `memory`, or `$memory` if an
entry is named `memory`. A `Nat` or `Flag` parameter is an `i64`. A
`U256` or `Addr` parameter is four `i64` parameters, limb 0 first. Other
definitions are not exported.

Each entry has two `i64` results: the status and the value. Status 0 is
`ok`, and the value is the result. For a `U256` or `Addr` result, the
value is a pointer to the word in the exported memory, good until the
next call. Status 1 is `refused`, and the value is the 1-based position of
the first bad argument (a `Flag` larger than 1 or an `Addr` larger than
2^160 - 1).
Status 2 stays free for `Underfunded` (slice S4).

`Nat` is an unsigned 64-bit integer. `natAdd` and `natMul` have a
no-overflow obligation (2^64 - 1): the checker discharges it or refuses
the program with `REFUSE_TRAP` (rule R1). `natSub` stops at 0. `Flag` is
0 or 1.

## Compilation

Compilation is partial evaluation. The compiler normalizes the body of
each entry with the parameters as free variables. Types and universes erase.
Proof contents erase, and no trap flag remains. A lambda stays only as the direct function argument of
`fold`, `unfold`, `map`, `bind`, `filter`, `either` or `option`. The
lowering puts its body into a loop or a branch. The lowering refuses two
programs with a HOST-LIMIT code (see `docs/CAPABILITY.md`):

- `REFUSE_RUNTIME_CLOSURE`: a function value must exist at run time.
- `REFUSE_RUNTIME_TREE`: a fold walks a tree that exists only at run time.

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

- The module has one fixed memory (its minimum is its maximum) and one
  mutable `i64` global, the heap pointer. It has no
  `memory.grow`.
- Function 0 is the internal allocator `alloc (bytes : i32) -> i64`. It
  increases the heap pointer. The allocation bound pass gives each entry
  a constant heap bound, and the memory holds it (Q-S3-8 (a)). An entry
  with no constant bound refuses with `REFUSE_LOWER`.
- Function 1 + K is entry K. Each entry first sets the heap pointer to 0,
  so each call starts with an empty heap.
- The entry decodes each argument first. A `Flag` argument larger than 1
  gives status 1 and its position (Q-S3-13).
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
| `differential: 1651 cases, 0 mismatches` | node runs each entry on the grid of `test/grid.awk`; each result is equal to the `langc eval` result |
| `scan: 14 modules compared, 0 trap sites` | `langc scan` finds no trap opcode in the code section of each module (`test/scan/expect.txt`) |
| `decode: 13 rows checked` | node calls entries with a bad argument; each call gives status 1 and the position of the argument (Q-S3-13) |
| `words: 33 rows checked` | node calls the word entries of `test/ir/words.lang` and reads each `U256` or `Addr` result from `memory` (Q-S3-14) |
| `gate: 0 failures` | the sum of all failures |

The gate also checks the usage and IO exit codes, five `eval` refusals,
`test/ir/closure.lang` (`REFUSE_RUNTIME_CLOSURE`), `test/ir/tree.lang`
(`REFUSE_RUNTIME_TREE`), the 13 cases of `test/ir/spine.lang` and the
absence of em-dashes and en-dashes in the kit.
`perl bin/doc-check.pl hosts/tcc-wasm` must report 0 problems.

## Known limits

- A `fold` over a bare `nil` cannot infer its type (`TYPE_INFER`). Use a
  definition with a declared `List` type.
- With no expected type, `either`, `map` and `cong` take the result type
  of the function at a fresh variable. A dependent result needs a
  declared type.
- A definition with a `List`, `Prod` or other non-scalar result is not an
  entry. `ir` and `abi` skip it.
- `langc eval` stops after 20000000 steps (`EVAL_FUEL`). The Wasm module
  has no step limit, so a large loop count can run on Wasm and stop in
  `eval`. The grid uses large values only for entries with no loop.
- The arena of `langc` and the Wasm memory each stop at 1 GiB.
- Source files are at most 1 MiB. `Nat` literals are at most
  18446744073709551615.
