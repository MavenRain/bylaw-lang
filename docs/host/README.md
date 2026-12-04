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
chain. `Sigma (x : A) B` and `(x : A) * B` are dependent pairs. The
governance readers are `govEpoch`, `govRuleset` and `govParam`, and
the governance keywords are `constitution` and `amendment` (S5, see
Governance). The contract keywords are `state`, `event` and `rules`
(with `state State` and `def init : State` marking a stateful contract
in S6; see Stateful contracts).
`FORMERS.md` gives the status of each former.

The compiler enforces these rules:

| Rule | Code | The compiler refuses |
|---|---|---|
| R1 | `REFUSE_DATA` | a `family` declaration in a program |
| R2 | `REFUSE_AXIOM` | an `axiom` declaration |
| R3 | `REFUSE_REC` | `def rec`, or a definition that refers to itself or to a later definition |
| R4 | `REFUSE_NAME` | a core name, a domain name, a reserved name or a repeated name as a new definition |
| G1 to G12 | `REFUSE_GOV` | a bad `constitution` or `amendment` chain (see Governance) |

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
build/langc frost SUBCMD [ARGS...]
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
  2^30 bytes; Q-S4-1 (a), Q-S4-2 (a)). The call depth `D` is 1, or the
  exact static depth of the crypto core calls of the entry (S6 U3).
  An entry
  with no constant heap or steps bound, or above a limit, refuses with
  `REFUSE_LOWER`. For a governed program, `cost` also prints `amend
  steps=13406 heap=0 depth=6` (`$amend` when an entry has the name
  `amend` or `amend_buf`).
- `abi` prints the name of each IR entry, one for each line (omitting
  the non-IR `amend` export, and for a stateful contract printing only
  its contract entries).
- `build` writes the Wasm module to `OUT`. On this target, `--runtime`
  gives the same bytes. `--meter` adds the exported mutable `i64`
  global `$steps` and counts the IR steps of each call; plain builds
  omit global 1 and meter code.
- `obligations` prints each open trap obligation with its fix hint.
- `scan` checks the code section of `MODULE.wasm` for trap opcodes
  (exit 1 on any trap opcode).
- `frost` runs RFC 9591 `FROST(secp256k1, SHA-256)` offline (Q-S5-4
  (a)): `keygen` (Appendix C.1 trusted dealer), `commit`, `sign`,
  `aggregate`, `verify` and `amend-msg`. Input and output are hex
  lines. Keys and nonces come from OS entropy. Reserve `--seed HEX`
  for deterministic test fixtures. Send only the `commit` line to the
  coordinator. Keep the `hiding_nonce` and `binding_nonce` lines
  private, use each pair in at most one `sign` invocation, and generate
  a fresh pair for every retry. Exit 0 is ok, 1 is a refusal and 2 is a
  usage or IO error.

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
parameters, limb 0 first. Other definitions are not exported. For a
stateful contract (`state State` and `def init : State`), see section
Stateful contracts.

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

## Governance

Governance is opt-in for each program (S5, Q-S5-1 (a)). A governed
program has one top-level `constitution` declaration and can add
`amendment` declarations. A program with neither declaration is not
governed, and its module is byte-identical to its S4 module.

The `constitution` declaration gives `rulesets R`, `epoch 0`,
`threshold T`, `ruleset K`, `params` (a list of `U256` words), `group`
(the 33-byte compressed secp256k1 group key) and `members` (the
compressed member keys); `test/gov/ok-genesis.lang` is an example. Each
`amendment` gives the next constitution and an RFC 9591
`FROST(secp256k1, SHA-256)` signature over `amend_msg` under the group
key of the previous link.

The checker checks the chain (G1 to G12) and refuses a bad chain with
`REFUSE_GOV` and a fix hint: `2 <= t <= n`, `2 * t > n`, `n <= 64`, at
most 256 links, valid distinct compressed keys, a declared rule set,
`U256` parameters, each epoch the previous epoch plus 1, and a valid
signature under the previous group key (Q-S1-3 (a), Q-S5-5 (a)).
`members_hash`, `constitution_hash` and `amend_msg` are canonical
SHA-256 hashes. `test/gov/` holds 5 good chains and 11 bad chains.

A program reads the active constitution with `govEpoch : Nat`,
`govRuleset : Nat` and `govParam : Nat -> U256` (Q-S5-3 (a)). `langc
eval` reads the last verified link of the chain. On Wasm the readers
read the governance slot (see Wasm layout). Type checking treats these
reads as symbolic because an amendment can change their values.

A governed module also has these exports (Q-S5-2 (a)):

- `amend : () -> (i64, i64)` applies one amendment packet.
- `amend_buf` is an immutable `i32` global: the address 9272 of the
  2224-byte packet in `memory`.
- `amend$cost` is an immutable `i64` global: the IR-step bound 13406.

When an entry has the name `amend` or `amend_buf`, these exports get a
`$` prefix (for example `$amend`).

The packet fields (byte offsets) are: epoch (`i64`, 0), rule set
(`i64`, 8), t (`i32`, 16), n (`i32`, 20), parameter count (24),
compressed group key (33 bytes, 32), `members_hash` (32 bytes, 72),
signature (104) and at most 64 big-endian `U256` parameters (32 bytes
each, 176). `amend` sets `$steps` with `--meter` and calls
`env.budget_left`; when the result is less than 13406, it returns
`(2, 13406)`. Then it checks the packet and returns `(1, c)` for the
first check c that fails:

| c | The check that fails |
|---|---|
| 1 | the epoch is the slot epoch plus 1 |
| 2 | `t >= 2` |
| 3 | `n <= 64` and `t <= n` |
| 4 | `2 * t > n` |
| 5 | the rule set is less than the declared rule set count |
| 6 | the parameter count is at most 64 |
| 7 | the group key is a valid compressed secp256k1 point |
| 8 | the signature over `amend_msg` verifies under the current group key |

When all checks pass, `amend` writes the new constitution into the slot
in one step (each parameter after the count becomes 0) and returns
`(0, E)`, where E is the new epoch. The verifier is zero-trap Wasm MVP
code (`src/wasm_frost.c`). `test/run-wasm.mjs --amend MODULE ROWS
[--meter]` runs amendment rows. `test/run-wasm.mjs --frost` runs the
verifier vectors on the standalone verifier module that `build/fronttool
--frost-wasm DIR` writes.

## Stateful contracts

A program that declares `state State` and `def init : State` is a
stateful contract (S6 U5, opt-in). Its contract entries have the shape
`(env : Env) -> (s : State) -> Scalar... -> R`, where `R` is a scalar,
`Entry Scalar` (a view) or `Entry (Prod State (List Out))` (a hook). The
module exports only these entries (and `amend` when governed); the other
definitions stay private. `langc abi` prints the IR entry names only.

One layout holds the governance slot, the bn254 scratch and the state.
The state starts at `S`, the first 8-byte boundary after the bn254
scratch (`S = 22624` for `examples/erc3643.lang`):

| Bytes | Content |
|---|---|
| `S` to `S + 103` | `env_buf`: `now`, `block[4]`, `caller[4]`, `self[4]` (104 bytes) |
| `S + 104` to `S + 8551` | `out_buf`: `OUT_CAP = 16` records of `OUT_REC = 528` bytes, `[tag, field_count, f0(4)..f15(4)]` |
| from `S + 8552` | the `State` slot: 8 bytes for each `Nat` or `Flag` field, 32 bytes for each `U256` or `Addr` field, then an 8-byte commit serial |
| after the slot | one persistent table of `8 + 64 * 72 = 4616` bytes for each `Map K V` field (`MAP_CAP = 64`) |

The reference module uses four fixed Wasm pages (`initial=4 max=4`).
The heap of each call starts after the last table (77376 for
`examples/erc3643.lang`). A Section 11 data segment (segment 2 in a governed crypto contract like
`examples/erc3643.lang`, segment 0 or 1 otherwise) writes the serialized
`def init : State` and initial map tables starting at the `State` slot
(31176, 46200 bytes for `examples/erc3643.lang`). The immutable `i32`
globals `env_buf` and `out_buf` (with `$`-clash naming) are exported
after `amend$cost`.

A `Map K V` handle is `0` (empty), `addr + 1` (a scratch overlay node)
or `j + 2` (persistent table j). A miss in the overlay probes the table
of 64 entries and copies a word hit to a fresh 32-byte scratch block.
A hook that moves a map between fields snapshots the source table in
scratch before writing any table.

A hook that returns `ok (s', outs)` commits in one step. First it checks
that `outs` has at most 16 records (else `(1, 65)`, `OUT_FULL`) and that
each map has at most 64 non-zero live keys (else `(1, 64)`, `MAP_FULL`);
a refusal writes nothing. Then it runs the map deletions before the
upserts, writes the scalars of `s'` and the serial, writes the `Out`
records to `out_buf` and returns `(0, N)` for N events. A view, a
refused hook and an underfunded hook leave persistent memory
byte-identical, and each result is equal to the `langc eval` result.

`examples/erc3643.lang` is the governed reference module. It exports
the 8 entries of `docs/PLAN.md` section 5, reads `govParam 0` to `4`
(`pCapN`, `pCapCN`, `pLockD`, `pRegD`, `bound`) and `govRuleset`, and
has 0 obligations and 0 trap sites. `test/run-wasm.mjs --erc3643` runs
its 104-step scenario (`test/erc3643/rows.txt`) on the plain and
`--meter` modules.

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
- `REFUSE_ELIM` (`elim` on a run-time value). Run-time `entry`, bounded
  `Map K V` and the G1, `hash`, EC and zk operations lower to Wasm (S6;
  type-check `REFUSE_MAP` stays for invalid key or value types).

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
  pointer to 0 (or to the static heap start for governed, crypto or
  stateful modules), so each call starts with an empty scratch heap, and
  decodes each
  argument: a `Flag` larger than 1 or an `Addr` larger than 2^160 - 1
  gives status 1 and its 1-based position.
- A word is 8 bytes. A heap block holds the tag in word 0 and field K in
  word 1 + K.
- A tag switch is nested blocks and `br_table`. The default label is the
  last arm, so no tag value traps. Each function body ends with `return`,
  with no filler.
- A governed-only module (S5, no BN254 crypto and no state) puts
  Section 11 active data segment 0 (3096 bytes) at address 0. Bytes 0
  to 2231 are the governance slot: the active epoch, rule set,
  threshold, group key and parameters. Bytes 2232 to 9271 hold the
  verifier constants (the first 864 bytes, from the data segment) and
  the verifier scratch. Bytes 9272 to 11495 are the `amend` packet
  (`amend_buf`), and bytes 11496 to 13991 are the `amend` hash buffers.
  The heap of each call starts at 13992, so the slot stays between
  calls. After the entry functions come the 21 verifier functions and
  `amend`. Only `amend` writes the slot.
- A module that lowers any G1, `hash`, EC or zk operation (S6,
  `src/wasm_bn254.c`) embeds the shared `fe_*`/`ec0_*` and 17-function
  Keccak-256, BN254 G1 and bLSAG core with its 688-byte Section 11
  constants segment (at 7040 without governance, heap at 15672; or at
  13992 after governance, heap at 22624). Standalone vectors run via
  `build/fronttool --bn254-wasm DIR` and `test/run-wasm.mjs --bn254`.
  For the unified governed, crypto and stateful layout (state region at
  `S = 22624` and per-call heap at 77376 for `examples/erc3643.lang`),
  see section Stateful contracts.

## Domain slot

`domain/domain.lang` holds the families and the operations of the domain.
Only this file can declare a `family` (rule R1). `domain/README.md` tells
how to replace the sample domain.

## Gate

`make -C hosts/tcc-wasm check` prints these lines when it is GREEN:

| Line | What the gate does |
|---|---|
| `examples: 11 checked, 0 failed` | `langc check` accepts each `examples/*.lang` file |
| `parse refusals: 9 checked` | each `test/parse` file fails with the code in `test/parse/expect.txt`; one file has 1100 nested parentheses |
| `check refusals: 61 checked` | each `test/check` mutant fails with the code in `test/check/expect.txt`; the `TYPE_REFL` message shows both normal forms |
| `evals: 41 checked` | `langc eval` gives each result in `test/eval/expect.txt` |
| `obligations: 9 files checked` | each file of the obligation rows gives the obligations that the gate expects (S2) |
| `restrict: 10 checked` | `langc check` accepts each restrict-lang copy in `test/restrict` |
| `restrict evals: 75 checked` | `langc eval` gives each result in `test/restrict/expect.txt` |
| `ir: 11 lowered` | `langc ir` lowers each example, with one `func` for each `abi` line |
| `wasm: 14 modules valid` | `langc build` writes a module for each of the 10 non-stateful examples and for `test/ir/spine.lang`, `test/ir/lazy.lang`, `test/ir/proof-trap.lang` and `test/ir/words.lang`; `wasm-validate` and `wasm-objdump -x` accept it (`examples/erc3643.lang` is validated in `erc3643 wasm`) |
| `differential: 1679 cases, 0 mismatches` | node runs each entry on the grid of `test/grid.awk`; each result is equal to the `langc eval` result |
| `scan: 14 modules compared, 0 trap sites` | `langc scan` finds no trap opcode in the code section of each module (`test/scan/expect.txt`) |
| `decode: 13 rows checked` | node calls entries with a bad argument; each call gives status 1 and the position of the argument (Q-S3-13) |
| `underfunded: 6 rows checked` | node calls each entry of `test/ir/decode.lang` at budget `B - 1` (`underfunded B`) and at budget `B` (Q-S4-4 (a)) |
| `words: 33 rows checked` | node calls the word entries of `test/ir/words.lang` and reads each `U256` or `Addr` result from `memory` (Q-S3-14) |
| `entry status: 5 rows checked` | node checks status 0, 1 and 2 and budget `B - 1` / `B` on `tier` (`Entry Nat`) in `examples/entries.lang` (Q-S4-5 (a)) |
| `cost globals: 15 modules, 68 entries checked` | `test/run-wasm.mjs --costs` checks each exported immutable `NAME$cost` global against `langc cost` (Q-S4-2 (a)) |
| `cost: 8 rows checked` | `langc cost` reports one bound line per entry and matches hand-counted pins (S4 U1) |
| `metered: 1679 cases, 0 over bound` | `langc build --meter` runs each grid case, matches the plain result, passes `langc scan` and stays at most the `langc cost` steps bound (Q-S4-1 (a)) |
| `frost cli: 9 rows checked` | `langc frost` runs `keygen`, `commit`, `sign`, `aggregate`, `verify` and `amend-msg` end to end with `--seed` (Q-S5-4 (a)) |
| `governance: 16 chains checked, 11 bad chains refused` | `langc check` and `langc eval` accept the 5 good chains of `test/gov/`; the 11 bad chains refuse with `REFUSE_GOV` (Q-S5-1 (a), Q-S5-5 (a)) |
| `gov wasm: 6 modules, 34 cases, 0 mismatches, 0 over bound` | node runs the governance readers of 6 governed modules, plain and `--meter`, against `langc eval`, and checks `amend$cost` (Q-S5-3 (a)) |
| `frost wasm: 26 vectors checked, 11 refusals, 0 mismatches` | `test/run-wasm.mjs --frost` runs the RFC 9591 vectors and the tamper rows on the standalone zero-trap Wasm verifier; each result matches the expected result |
| `bn254 wasm: 81 vectors checked, 23 refusals, 0 mismatches` | `test/run-wasm.mjs --bn254` runs the Keccak-256, BN254 G1 and bLSAG vectors on the standalone module that `build/fronttool --bn254-wasm DIR` writes (`src/wasm_bn254.c`) |
| `amend: 15 rows checked, 11 refusals, 0 mismatches, 0 over bound` | `test/run-wasm.mjs --amend` runs each row of `test/gov/amend/amend-rows.txt` on the module of `test/gov/ok-genesis.lang`, plain and `--meter`, and checks the status and the step bound 13406 (Q-S5-2 (a)) |
| `crypto wasm: 5 modules, 236 cases, 0 mismatches, 0 over bound` | node runs the crypto entries of `test/ir/crypto.lang`, `test/ir/zk-wasm.lang`, `test/restrict/hash.lang`, `test/restrict/bn254.lang` and `test/restrict/zk.lang` on the plain and `--meter` modules; each result is equal to the `langc eval` result, and `--costs` checks each `NAME$cost` export (S6 U3) |
| `map wasm: 3 modules, 457 cases, 0 mismatches, 0 over bound` | node runs the entries of `test/ir/entry.lang`, `test/ir/maps.lang` and `test/restrict/maps.lang` on the plain and `--meter` modules; each result is equal to the `langc eval` result (S6 U4) |
| `erc3643 wasm: 104 steps checked, 15 refusals, 0 mismatches, 0 over bound` | `test/run-wasm.mjs --erc3643` runs the 104-step scenario of `test/erc3643/rows.txt` (live FROST `amend`, bLSAG register, `Broken` forced transfer) on the plain and `--meter` modules of `examples/erc3643.lang`; each step is equal to the `langc eval` result (S6 U5) |
| `gate: 0 failures` | the sum of all failures |

The gate also checks the usage and IO exit codes, five `eval` refusals,
`test/ir/closure.lang` (`REFUSE_RUNTIME_CLOSURE`), `test/ir/tree.lang`
(`REFUSE_RUNTIME_TREE`), `test/ir/entry.lang` (positive `entry` lowering),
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
  and `abi` skip it. A stateful module (section Stateful contracts) also
  takes `Entry (Prod State (List Out))` and exports only its contract
  entries.
- `langc eval` stops after 20000000 steps (`EVAL_FUEL`) and stays
  budget-free (Q-S4-4 (a)). Every lowered Wasm entry has a static
  IR-step bound at most `IR_COST_LIMIT` (2^32 steps), enforced at entry
  against `env.budget_left`; loops in lowered entries require constant
  bounds (at most `IR_UNROLL_CAP = 16` when the body holds a list walk).
  The grid uses large values only for entries with no loop.
- The arena of `langc` and the Wasm memory each stop at 1 GiB.
- Source files are at most 1 MiB. `Nat` literals are at most
  18446744073709551615.
