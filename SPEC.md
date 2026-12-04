# bylaw-lang specification (draft)

Status: draft before milestone M0. `bylaw-lang` is a working name.

Fill each section. The quoted line under each heading says what to write
there. Delete the quoted line when the section is complete.

## 1. Purpose

bylaw-lang is a language for the transfer rules of one tokenized asset,
in the shape of an ERC-3643 compliance module. One program states the
rules of one asset: holder caps, class caps, country rules, lock-ups and
identity claims as ZK credentials. An offline threshold-authorized
self-amending system governs each program (`docs/PLAN.md` section 4).

The compiler `langc` checks a program. It refuses each program that can
cause a run-time error (trap) (R1, `docs/PLAN.md` section 2). It writes
a Wasm MVP module (T1, T2). A later slice adds an ES module and a JSON
result document (T7). The host is TinyCC (`PIN`).

Its type formers are F1 to F15 of `formers/FORMERS.md`. Its core data
types and core operations are only the types and operations of
`design/DESIGN.md` (the design): the base types and operations of
restrict-lang, with the governance of `docs/PLAN.md` section 4 in place
of the DAO.

## 2. Programs

A program is one file: a sequence of definitions with `--` comments
(`docs/host/README.md`, the program form):

```
def NAME : TYPE := TERM
```

The compiler refuses these host forms in a program (`docs/host/README.md`,
the rule table; `src/front/check.c`, the program walk):

| Rule | Form | Code |
|---|---|---|
| R1 | a `family` declaration; an operation with an open no-trap obligation (S2 U5) | `REFUSE_DATA`; `REFUSE_TRAP` |
| R2 | an `axiom` declaration | `REFUSE_AXIOM` |
| R3 | `def rec`, or a definition that uses itself or a later definition | `REFUSE_REC` |
| R4 | a core name, a domain name, a reserved name (`Bool`, `Text`) or a repeated name | `REFUSE_NAME` |
| G1 to G12 | a bad `constitution` or `amendment` chain: `t < 2`, `t > n`, `2 * t <= n`, `n > 64`, more than 256 links, a bad or repeated key, an unknown rule set, a skipped or repeated epoch, a bad signature (S5) | `REFUSE_GOV` |

The lexer also refuses `"` (the language has no text type) and a Nat
literal above 2^64 - 1. Thus a program cannot add a data type, an unproved
fact or general recursion. Recursion comes only from `fold` and `unfold`
(F6, F7). The compiler writes the target; a program cannot.

The domain file `domain/domain.lang` gives the fixed first definitions.
It keeps the kit sample families and adds the S1 contract prelude:

- `Empty` (`family Empty := emptyLoop (emptyOf : Empty)`, as in
  restrict-lang `domain/domain.lang`). `R.Dec` needs it (U4).
- `Env`, `Out` and the mirror `State` (U3).
- The trimmed `Charter` (U8): `Size`, `RuleSet` (`rs0`, `rs1`), `ruleOf`,
  `Charter` (`genesis`, `adopt`) and `active`. The restrict-lang `Charter`
  is a higher inductive type with a `Ratified` family; S1 drops both.

`U256`, `Addr` and `Map K V` are core types in C (U1, U2), not families.
The limits of restrict-lang (`capN`, `capCN`, `lockD`, `regD`) are words
of the state, not definitions (restrict-lang `SPEC.md` section 6). The
constitution record of `docs/PLAN.md` section 4 is opt-in (S5, Q-S5-1
(a)): a program has one top-level `constitution` declaration and a
chain of `amendment` declarations. Each amendment holds the next
constitution and an RFC 9591 `FROST(secp256k1, SHA-256)` signature
over `amend_msg` under the group key of the previous link. The checker
refuses a bad chain with `REFUSE_GOV` (`docs/host/README.md`, section
Governance). A program with no `constitution` is not governed.
A program with top-level `state State` and `def init : State` is a
stateful contract (S6 U5, Q-S6-4 (a)); see section 7 and
`docs/host/README.md`, section Stateful contracts.

## 3. Type formers

The type formers are F1 to F15 of `formers/FORMERS.md`. This language uses
the tcc-wasm column of the realization matrix. `formers/tcc-wasm.md` gives
the host form of each former.

| ID | Status on tcc-wasm | Effect on this language | Open item |
|---|---|---|---|
| F15 | PARTIAL: only the domain file declares an indexed family; a constructor takes the indices first; no field type refers to an index; the index erases on Wasm | The `rules` form (U4) and the trimmed `Charter` (U8) use families without indices, so S1 needs no more | none |
| F6 | DONE with a host limit: a fold over a run-time tree refuses with `REFUSE_RUNTIME_TREE` | `active` folds a charter that is known at compile time | none |
| F9 | DONE with a host limit: a function value at run time refuses with `REFUSE_RUNTIME_CLOSURE` | The entries are first order | none |

No deviation from R1 is left: slice S3 removed the trap flags of erased
proofs (`docs/PLAN.md` section 2, T-2; O1).

## 4. Structures

- **Monad**: `pure`, `map`, `bind` on `Option`, `Sum E` and `List`.
- **Algebra**: `fold` on `Nat`, `List` and the domain families. `unfold`
  into `List`, with a `Nat` step limit (three arguments).
- **Filterable**: `filter` on `Option` and `List`. `filter` on `Sum`
  refuses with `TYPE_MISMATCH`.

`Map K V` has no `fold`, no size and no key list (as in restrict-lang). The
design does not use the other carriers of restrict-lang (`FreeMon`, the
sealed `Enc`, the cofamily `Stream`, `Size`, `Bag`, `ChoiceBag`, `Pos`,
`Word`), so the host does not give them.

## 5. Core types

The types of restrict-lang `SPEC.md` section 5 and its host table that
`docs/PLAN.md` section 3 keeps.

| Type | Meaning (design section) | Definition |
|---|---|---|
| `U256` | A 256-bit unsigned word: balances, counts, class numbers, scalars (base types) | Core type in C. Literal `Nu` (for example `1000u`); a literal above 2^256 - 1 refuses. Four i64 limbs in eval and on Wasm (O8). Probe-forced: Wasm MVP has no 256-bit type. |
| `Addr` | A 160-bit account address (base types) | Core type in C. Literal `0x` and 40 hex digits. Only `addrEq` compares two addresses. |
| `Map K V` | A finite map: balances, lock ends, classes, credential slots (base types) | Core type in C. A missing key gives the zero of `V`. A set to the zero of `V` removes the key. No delete, fold, size or key list. Print form `mapOf [(k, v), ...]`. |
| `Flag` | A one-bit result: a rule test, a fit test (base types) | The constructors `flagYes` and `flagNo`. A Flag result of `langc eval` prints `1` or `0`, the i64 that the Wasm target returns and the differential grid compares; restrict-lang prints `flagYes` and `flagNo` (deviation, Q-S2-5 (a)). A Flag inside a value prints `flagYes` or `flagNo`. |
| `Move` | One move of the token: transfer, mint or burn (base types) | `Sum (Prod Addr (Prod Addr U256)) (Sum (Prod Addr U256) (Prod Addr U256))`, with the helpers `transfer f t x`, `mint t x` and `burn f x`. |
| `State` | The mirror state of the asset (base types) | The `state` form (U3). The fields of restrict-lang: `bal`, `holders`, `holdersIn`, `lockEnd`, `bound`; `used`, `clsOf`, `expires`, `ringX`, `ringY`; `pCapN`, `pCapCN`, `pLockD`, `pRegD`, `issuers`, `passCls`. `decided` drops (DAO). `bound` is a constant of the initial state, because `bindToken` is an amendment (`docs/PLAN.md` section 5). |
| `Env` | The call context (base types) | `family Env := makeEnv (now : Nat) (block : U256) (caller : Addr) (self : Addr)` |
| `Out` | A record that an entry writes (base types) | The `event` form gives the constructor `emit (emitTag : Nat) (emitFields : List U256)`. The `pay` and `pull` records of restrict-lang move EVM tokens, and `docs/PLAN.md` section 3 does not keep them (reading). |
| `Empty` | The type with no closed term (rules) | `family Empty := emptyLoop (emptyOf : Empty)` in the domain file. |
| `R.Dec P` | A decided rule (rules) | `Sum P (P -> Empty)`. Probe-forced (restrict-lang). |
| `R` | The conjunction of the rules of one `rules` declaration (rules) | `rules R S M T := r1 \| ... \| rk` gives `R : S -> Env -> M -> Type 0`, the right-nested `Prod` of `R.rule.ri.holds`. |
| `G1` | A point of the BN254 group G1 (credentials) | A base type (S2 U3): only `g1Of : U256 -> U256 -> Option G1` (it checks the curve), `g1Gen`, `ecAdd`, `ecMul` and `zkHpAt` make one; `g1X` and `g1Y` give the coordinates. A ring is `List G1`; a signature is `List U256`. Prints `pair X Y` (it keeps the pair-of-words value, as `Flag` keeps its Nat value). |
| Entry result | The result of an entry (base types) | The built-in `Entry A` (S2 U2, Q-S2-3) with the constructors `ok A`, `refused Nat` and `underfunded Nat`. A hook returns `Entry (Prod State (List Out))`. `refused 1`: the hook may not run (a guard fails). `refused 2`: an amount does not fit (the false branch of a fit test). Both the S4 `env.budget_left` prologue and the `underfunded` constructor of an `Entry A` entry return status 2 (S4 U3a, U3b, Q-S4-5 (a)). |

## 6. Core operations

The operations of restrict-lang `SPEC.md` section 6 and its host table
that `docs/PLAN.md` section 3 keeps. "Trap in restrict-lang" marks an
operation where restrict-lang traps; here the checker discharges its
no-overflow or bound obligation, or it refuses with `REFUSE_TRAP` (S2 U5).

| Operation | Type | Meaning (design section) |
|---|---|---|
| `u256Add` | `U256 -> U256 -> U256` | The sum. Trap in restrict-lang past 2^256 - 1; `u256AddOk a b` discharges it. |
| `u256Mul` | `U256 -> U256 -> U256` | The product. Trap in restrict-lang past 2^256 - 1; `u256MulOk a b` discharges it. |
| `u256Sub` | `U256 -> U256 -> U256` | The difference; it stops at 0. |
| `u256Eq`, `u256Le` | `U256 -> U256 -> Flag` | Equal; less than or equal. |
| `toU256` | `Nat -> U256` | The only conversion into `U256`. |
| `toNat` | `U256 -> Nat` | Trap in restrict-lang above 2^64 - 1; a bound (a `u256Le` branch or a closed term) discharges it. |
| `natAddOk`, `natMulOk` | `Nat -> Nat -> Flag` | `flagYes` when the sum or the product fits in 2^64 - 1. In the true branch of `flagIf` it discharges the obligation of `natAdd` or `natMul` on the same operands (S2 U5). |
| `u256AddOk`, `u256MulOk` | `U256 -> U256 -> Flag` | The same for 2^256 - 1. Both lower on Wasm (S3). |
| `addrEq` | `Addr -> Addr -> Flag` | Equal addresses. |
| `addrToU256` | `Addr -> U256` | The address as the low 160 bits. |
| `mapEmpty`, `mapGet`, `mapSet` | `Map K V`; `Map K V -> K -> V`; `Map K V -> K -> V -> Map K V` | The keyed map. `mapOf` is the print form. |
| `hash` | `U256 -> U256 -> U256` | Keccak-256 of the 64 bytes of two words, in C (U5). |
| `ecAdd`, `ecMul` | `G1 -> G1 -> G1`; `G1 -> U256 -> G1` | The sum of two points of BN254 G1; k times a point. In C (U6). `(0, 0)` is the point at infinity. Total: each argument is a checked `G1` (restrict-lang traps on a bad point). |
| `g1Of`, `g1Gen`, `g1X`, `g1Y` | `U256 -> U256 -> Option G1`; `G1`; `G1 -> U256`; `G1 -> U256` | `g1Of x y` is `some` for a point on the curve, else `none`; `g1Gen` is the generator; `g1X` and `g1Y` give the coordinates (S2 U3). |
| `zkKey`, `zkHpAt`, `zkSignAt`, `zkVerifyAt` | `Nat -> U256`; `G1 -> U256 -> G1`; `List G1 -> U256 -> U256 -> U256 -> Option (List U256)`; `List G1 -> U256 -> U256 -> List U256 -> Flag` | bLSAG ring signatures over BN254 G1, in C (U7, front/blsag.c): the test key i, the hash to point at a context word w, the signature `c_1, s_1 .. s_n, I.x, I.y` of ring member x on (w, m), and its check. An empty ring or a ring above 28 members, or a signer key that is zero, at or above r or not in the ring, gives `none` from `zkSignAt` and `flagNo` from `zkVerifyAt`; so does a key image off the curve. No case traps. An open argument keeps the call stuck. |
| `step` | `State -> Env -> Move -> Entry State` | The effect of a hook. In the tree it is `stepT : State -> Addr -> Addr -> U256 -> Entry State` (`test/restrict/mirror.lang`); an amount that does not fit gives `refused 2`. `holders` changes only when a balance crosses zero. A mint moves the lock end of the receiver. |
| `transferred`, `created`, `destroyed` | entries | Run `step`. `transferred` records `Broken` when `canTransfer` fails and still steps (a forced transfer). The revert arm of restrict-lang gives `refused 1`. |
| `holderCap`, `classCap`, `countryIn`, `lockUp` | `State -> Env -> Move -> Flag` | The rule tests. A cap decides on the state after the move. |
| `canTransfer` | `(env : Env) -> (s : State) -> (f t : Addr) -> (x : U256) -> Flag` | The first bit of `R.dec`. Mint and burn are not checked. |
| `elim` | `elim P c u` on `Unit`; `elim P l r s` on `Sum A B` | The dependent eliminator (U4a, Q-S1-10 (a)): the motive `P` may depend on the scrutinee. `either` is the non-dependent form. Lowering refuses an `elim` on a run-time value with `REFUSE_ELIM` (HOST-LIMIT). |
| `rules R S M T := r1 \| ... \| rk` | declaration | The rules form (U4b). Each `ri` is a test `S -> Env -> M -> Flag`. It gives `R.rule.ri.holds`, `R.rule.ri.dec`, `R`, `R.dec`, `R.bit` (the `flagIf` of the tests), the helpers `R.B`, `R.yes`, `R.lift`, `R.Holds`, `R.Dec`, `R.Code`, `R.no`, `R.decide`, `R.both`, `R.bitOf`, and `canTransfer`. A rule that is not a Flag test fails in `R.rule.ri.holds` with `TYPE_MISMATCH`. A name may contain dots. One rules form per program; its view is `canTransfer`, the export name. |
| `cls`, `inSet` | `U256 -> U256`; `State -> U256 -> Flag` | The class of a key; membership in `passCls`. |
| `zkKey` | `Nat -> U256` | The test key `hash(tag, i) mod r`. |
| `zkHpAt` | `G1 -> U256 -> G1` | Hash to the curve with the context word. |
| `zkSignAt`, `zkVerifyAt` | `zkSignAt ring x w m : Option (List U256)`; `zkVerifyAt ring w m sig : Flag` | The bLSAG ring signature with context `w`. `zkSignAt` gives `some` only for 0 < x < r and xG in the ring (restrict-lang traps). |
| `issue`, `register` | entries | `issue` writes a ring slot and records `Issued`. A class at or above 2^255 gives `refused 2` from `issue` and has an empty ring. `register` checks a credential with `zkVerifyAt` and sets `used`, `clsOf` and `expires` (`now + regD` under `natAddOk`; the false branch gives `refused 2`). |
| `isVerified` | `(env : Env) -> (s : State) -> (w : Addr) -> Flag` | `now < expires s w`. |
| `setCapN`, `setCapCN`, `setLockD`, `setRegD`, `setIssuer`, `setPass` | `State -> ... -> State` | Each changes one word of the state. An S5 amendment does not call them: it changes the rule set and the parameters that `govRuleset` and `govParam` read. `withGov` drops (DAO). |
| `active` | `Charter -> RuleSet` | The fold of the charter history (U8, trimmed). |
| `govEpoch`, `govRuleset`, `govParam` | `govEpoch : Nat`; `govRuleset : Nat`; `govParam : Nat -> U256` | The active constitution (S5, Q-S5-3 (a)). `langc eval` reads the last verified link of the chain; on Wasm they read the governance slot. A parameter index at or above the parameter count gives `0u`. |
| `natAdd`, `natMul` | `Nat -> Nat -> Nat` | Host operations. The checker refuses each one that can overflow u64 (`REFUSE_TRAP`, `docs/PLAN.md` section 2, T-1). It checks bodies and the original terms of types, including binder annotations. The refusal line is `langc: REFUSE_TRAP: DEF: OP: open: HINT`; `langc obligations FILE` reports each open obligation with its fix hint. |

Dropped (`docs/PLAN.md` section 3): `bindToken`, `unbindToken`,
`isTokenBound`, `getTokenBound`, `propose`, `enact`, the ballot context,
`yn`, `passCon`, `regimeOf`, the kit CALL form, the ABI selectors and the
precompile calls. Eval computes the curve operations in C (U6).

## 7. Target and instance encoding

S1 does not change the target. The tcc-wasm module today
(`docs/host/README.md`, entries and layout):

- An entry is a top-level definition of type `A` or `Entry A`, or a
  first order function from arguments of type `Nat`, `Flag`, `U256` or
  `Addr` to `A` or `Entry A` (where `A` is `Nat`, `Flag`, `U256` or
  `Addr`; S4 U3b, Q-S4-5 (a)). It is exported by its name. A `Nat` or
  `Flag` parameter is an i64; a `U256` or `Addr` parameter is four i64
  parameters, limb 0 first (O8, Q-S3-14). Each entry has two i64
  results, the status and the value (Q-S3-13); a word result is a
  pointer into the exported memory, good until the next call.
- Compilation is partial evaluation of each entry body. Types and
  universes erase. Proofs erase, with no trap flag (S3).
- The module imports `env.budget_left` of type `() -> i64` as function 0;
  function 1 is the internal allocator, and function `2 + K` is entry K
  (S4 U3a). Before resetting the heap and guarding parameters, each
  entry calls `env.budget_left`; if the result is less than its IR-step
  bound B, it returns `(2, B)` (`Underfunded B`).
- One fixed memory with no `memory.grow`, exported as `memory` (or
  `$memory` if an entry is named `memory`). Global 0 is the mutable i64
  heap pointer. With `langc build PROG -o OUT --meter`, global 1 is the
  exported mutable i64 step counter `$steps` (Q-S4-1 (a), S4 U2); plain
  builds omit global 1 and meter code. Global `1 + meter + K` is the
  exported immutable i64 cost bound `NAME$cost` for entry K (value B; a
  source name cannot contain `$`; Q-S4-2 (a), S4 U4). `langc cost FILE`
  prints `NAME steps=S heap=H depth=D` for each entry (S4 U1).
- Each entry must have a constant heap bound (at most `IR_HEAP_LIMIT` =
  2^30 bytes) and a constant IR-step bound (at most `IR_COST_LIMIT` =
  2^32 steps), else lowering refuses with `REFUSE_LOWER`. A loop
  containing a list walk (`cells`, such as `bind` on a run-time list)
  unrolls up to `IR_UNROLL_CAP = 16` iterations (`IR_UNROLL_WORK =
  1024` per pass; Q-S4-3 (a), S4 U5). A heap block is a tag, then one
  word for each field.

An instance is a top-level definition whose type is a data type (F14).

| Type | Encoding |
|---|---|
| `Nat` | u64 in an i64 |
| `Flag` | 0 or 1 in an i64 |
| A data type | a heap block: the tag, then the fields |
| `U256` | four i64 limbs (O8, slice S3) |
| `Addr` | four i64 limbs, as `U256` (slice S3) |
| `Map K V` | handle: `0` empty, `addr + 1` for a per-call 9-word `[next, k0..k3, v0..v3]` scratch overlay node, or `j + 2` for persistent table j (`MAP_CAP = 64` entries in a stateful contract; S6 U4, U5) |
| Entry result | two i64 results, the status and the value: 0 `ok` (value, or pointer for `U256` or `Addr`), 1 `refused` (1-based bad argument position, or `refused c` from `Entry A`), 2 `underfunded` (required IR steps B from `env.budget_left`, or `underfunded n` from `Entry A`; S3, S4) |

The G1, `hash`, EC and zk operations lower to zero-trap Wasm MVP code
(S6, O9, Q-S3-15 (a)): Keccak-256, BN254 G1 and the bLSAG ring
signature in `src/wasm_bn254.c`. Each call costs weighted `fe_mul` and
`keccak_perm` ticks and has an exact static call depth (`langc cost`).
Lowering refuses an `elim` on a run-time value with `REFUSE_ELIM`
(HOST-LIMIT). Run-time `entry` elimination lowers via a
3-arm switch and bounded `Map K V` lowers via scratch overlay nodes
(S6 U4; type-check `REFUSE_MAP` stays for invalid key or value types).

A governed module (S5, Q-S5-2 (a)) keeps the active constitution in a
governance slot at linear memory 0 to 2231, from Section 11 data
segment 0, before the per-call heap (13992 without BN254 or state; see
`docs/host/README.md`, sections Wasm layout and Stateful contracts). It embeds a zero-trap Wasm
MVP RFC 9591 `FROST(secp256k1, SHA-256)` verifier and exports `amend`
(`() -> (i64, i64)`), `amend_buf` (the 2224-byte packet at 9272) and
`amend$cost` (13406 IR steps, call depth 6). `amend` returns `(0, E)`
for the new epoch E, `(1, c)` for a failed check c in 1 to 8, or `(2,
13406)` when underfunded (`docs/host/README.md`, section Governance).
A module that is not governed is byte-identical to its S4 module.

A stateful module (S6 U5) declares `state State` and `def init : State`.
Its contract entries have the shape `(env : Env) -> (s : State) ->
Scalar... -> R`, where `R` is a scalar, `Entry Scalar` (a view) or
`Entry (Prod State (List Out))` (a hook). It exports only these entries
(and `amend` when governed). Its memory holds `env_buf` (104 bytes),
`out_buf` (8448 bytes: `OUT_CAP = 16` records of 528 bytes), the
persistent `State` slot with a commit serial, and one persistent table
of `MAP_CAP = 64` entries for each `Map K V` field. A hook commits the
new `State` and its `Out` records and returns `(0, N)` for N events, or
refuses with `(1, 64)` (`MAP_FULL`) or `(1, 65)` (`OUT_FULL`) and writes
nothing. A view and a refused or underfunded call leave persistent
memory unchanged. `examples/erc3643.lang` exports the 8 entries of
`docs/PLAN.md` section 5 (`docs/host/README.md`, section Stateful
contracts).

## 8. Host and target

The host is TinyCC. `PIN`: tcc 0.9.28rc 2026-09-04 mob@0fb54300 (AArch64
Darwin), node v23.10.0, wasm-validate and wasm-objdump 1.0.39. The `PIN`
of relay-lang has two more lines (sqlite3 and the `-lsqlite3` link) from
line 6; they do not apply here, because bylaw-lang links no library.

The facts of `probe/CAPABILITY.md` that set the design: a program is one
file; `natAdd` and `natMul` trapped on u64 overflow and the evaluator
printed `trap` (S2 U5: the checker now refuses each open obligation with
`REFUSE_TRAP`); the module grew its memory and could trap (S3: a fixed
memory and no trap opcode). These facts are the trap sites of `docs/PLAN.md` section 2.

The checks on the output (`test/gate.sh`): each module passes
`wasm-validate` and `wasm-objdump -x`; the differential grid compares the
Wasm result with `langc eval` on each case and must give 0 mismatches.
There is no axiom report, because a program cannot declare an axiom (R2).
S3 adds the opcode scan of `docs/PLAN.md` section 2. S4 adds the `langc
cost` bound checks, the `NAME$cost` ABI global checks, the
`env.budget_left` underfunded rows, the `Entry A` status rows and the
`--meter` bound check (0 cases over bound). S5 adds the `langc frost`
rows, the governance chains, the governed reader rows, the Wasm
verifier vectors and the `amend` rows. S6 adds the standalone
`bn254.wasm` vectors, the `crypto wasm` rows, the `map wasm` rows and
the 104-step `examples/erc3643.lang` stateful scenario (28 gate lines;
`docs/host/README.md`, section Gate).

## 9. Open items

Each item is a question of `docs/PLAN.md` section 8. Section 1 of the
plan has the USER answers verbatim.

- O1. The arithmetic form. RULED 2026-11-23 (USER): one form for each
  operation; the checker discharges a no-overflow obligation, or the
  program proves it; the fix hint names the missing bound (Q-S1-1 (a)).
  Slice S2.
- O2. The cost unit of the bound. RULED 2026-12-01 (USER, Q-S4-1 (a),
  superseding Q-S1-2 (a)): the IR step (each IR statement executed plus
  the prologue constant, 1 plus 1 for each parameter). Done in S4
  (`langc cost`, `--meter`, `NAME$cost`, `env.budget_left`).
- O3. The floor on t. RULED 2026-11-23 (USER): t > n / 2 (Q-S1-3 (a)).
  Done in S5 (`REFUSE_GOV`: `2 <= t <= n`, `2 * t > n`, `n <= 64`;
  Q-S5-5 (a)).
- O4. What `amend` can change. RULED 2026-11-23 (USER): the rule sets
  and parameters in the artifact; new code needs a new artifact whose
  chain extends the stored epoch (Q-S1-4 (a)). Done in S5 (the `amend`
  export).
- O5. Key generation and signing. RULED 2026-11-23 (USER): `langc`
  subcommands in C, tested with the RFC 9591 vectors (Q-S1-5 (a)). Done
  in S5 (`langc frost`, Q-S5-4 (a)).
- O6. The x402 endpoint. RULED 2026-11-23 (USER): a native `langc serve`
  that TinyCC builds (Q-S1-6 (a)). The prices, the payee address and the
  facilitator: pending USER data. Slice S9.
- O7. The funding files. RULED 2026-11-23 (USER): the account-wide
  `MavenRain/.github/FUNDING.yml` applies; the repo has no `funding.json`
  (Q-S1-7 (a)). The entity, the contact and the channels: pending USER
  data. Slice S9.
- O8. `U256` on Wasm. RULED 2026-11-23 (USER): four i64 limbs that the
  kit lowers (Q-S1-8 (a)). Slices S1 (eval) and S3 (lowering).
- O9. The credential curve. RULED 2026-11-23 (USER): the BN254 G1 bLSAG
  of restrict-lang, in C (Q-S1-9 (a)). Slice S6. DONE: eval in C (S2)
  and zero-trap Wasm MVP code in `src/wasm_bn254.c` (S6).

## 10. Milestones

The slices S1 to S9 of `docs/PLAN.md` section 7 are the milestones.

Status 2026-12-04: the USER ruled O1 to O9. S1 to S5 are committed
(4180992). S6 (the credentials on Wasm, `Map K V`, persistent `State`
and the ERC-3643 module) is built and gated and waits for the USER
commit. S7 is next.
