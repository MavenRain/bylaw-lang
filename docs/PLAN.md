# bylaw-lang plan

This file holds the rulings, the reading of the no-trap rule on the
tcc-wasm kit, the base signature, the governance design, the export
surface, the agent surface, the slices and the open questions.
`design/DESIGN.md` is the only source of the rulings. S0 is a hand build
(USER ruling 2026-11-23).

## 1. Rulings

- R1 (no trap). "nothing that can cause a runtime error (trap) should be
  allowed to compile, period." (DESIGN.md, the request.)
- R2 (type formers). Cell monads and their duals only, as represented in a
  cubical type theory. This is the same ruling as restrict-lang R1, so the
  restrict-lang reading carries over (restrict-lang `docs/PLAN.md` section
  2).
- R3 (base types). The base types and operations of restrict-lang
  (DESIGN.md, "The base types and operations"), with one change: an
  offline threshold-authorized self-amending system governs each program.
  The DAO of orbit-lang does not.
- R4 (host). TinyCC. PIN: tcc 0.9.28rc 2026-09-04 mob@0fb54300.
- T1. Targets: a Wasm MVP module and an ES module + JSON. No EVM.
- T2. The Wasm MVP module comes first. The ES module + JSON target is a
  later slice.
- T3. Exhaustion: the checker proves a worst-case cost for each entry. The
  entry compares the supplied budget with the bound before it does work.
  It returns a typed `Underfunded` result. The bound is in the ABI and in
  the OpenAPI description.
- T4. Governance: each artifact carries a verifier. langc refuses a source
  whose amendment chain does not have valid t-of-n signatures. The scheme
  is FROST Schnorr over secp256k1.
- T5. The Wasm host is neutral: the tcc-wasm ABI plus one import,
  `budget_left`, that the embedder supplies.
- T6. The module keeps the ERC-3643 shape as Wasm exports.
- T7. The later target is an ES module plus the JSON result document, in
  the style of the tcc-js kit.
- T8. The name is bylaw-lang.
- A1. The agent criteria of DESIGN.md (the request, "Finally ...") are
  deliverables. Section 6 places each one.

USER answers to the S1 questions of section 8 (AskUserQuestion,
2026-11-23, verbatim option labels):

- Q-S1-1. "One form + obligation (Recommended)". (a): one form for each
  operation; the checker discharges a no-overflow obligation, or the
  program proves it; the fix hint names the missing bound.
- Q-S1-2. "Wasm instructions (Recommended)". (a): one unit for each Wasm
  instruction executed (the wasmtime fuel model).
- Q-S1-3. "t > n / 2 (Recommended)". (a): the checker requires a strict
  majority.
- Q-S1-4. "Rule sets + params (Recommended)". (a): `amend` moves among
  the rule sets and parameters in the artifact; new code needs a new
  artifact whose chain extends the stored epoch.
- Q-S1-5. "langc subcommands in C (Recommended)". (a): offline key
  generation, signing and aggregation in C, tested with the RFC 9591
  vectors.
- Q-S1-6. "Native langc serve (Recommended)". (a): a native `langc serve`
  that TinyCC builds. Prices, payee address and facilitator: pending USER
  data.
- Q-S1-7. "Account-wide FUNDING.yml (Recommended)". (a): until the USER
  gives the entity, the contact and the channels, the account-wide
  `MavenRain/.github/FUNDING.yml` applies and the repo has no
  `funding.json`. Entity, contact and channels: pending USER data.
- Q-S1-8. "Four i64 limbs (Recommended)". (a): `U256` is four i64 limbs
  that the kit lowers.
- Q-S1-9. "BN254 bLSAG in C (Recommended)". (a): keep the BN254 G1 bLSAG
  of restrict-lang, in C.
- Q-S1-10 (RULED 2026-11-25). "(a) Port restrict elim (Recommended)": the
  generated `R.decide` of a `rules` form needs a dependent eliminator, and
  bylaw has only `either` and `flagIf`. Port the dependent `elim` of
  restrict-lang. U4 splits into U4a (`elim`) and U4b (the `rules` form,
  dotted names, `Empty`, `R.Dec`).
- S1 build tier. "Hand build (Recommended)": main-loop edits, as in S0.
  This ruling covers S1 only.

USER answers to the S2 questions of section 9 (AskUserQuestion,
2026-11-25, verbatim option labels):

- Q-S2-1. "Intervals + fit tests (Recommended)". (a): intervals from
  literals, closed terms and test branches; the fit tests `natAddOk`,
  `natMulOk`, `u256AddOk` and `u256MulOk` discharge the operation on the
  same operands in their true branch; else `REFUSE_TRAP`.
- Q-S2-2. "Each definition alone (Recommended)". (a): each parameter,
  state word and map value has the full range of its type.
- Q-S2-3. "Built-in Entry A (Recommended)". (a): `Entry A` with `ok A`,
  `refused Nat` and `underfunded Nat`; the hooks return `Entry (Prod
  State (List Out))`.
- Q-S2-4. "Checked G1 base type (Recommended)". (a): `g1Of : U256 -> U256
  -> Option G1`, `g1X`, `g1Y` and the generator; `ecAdd`, `ecMul` and
  `zkHpAt` total; `zkSignAt` returns `Option (List U256)`.
- Q-S2-5. "Keep 1 and 0 (Recommended)". (a): `SPEC.md` records the
  deviation from restrict-lang.
- S2 build tier. "Hand build, as S1 (Recommended)". This ruling covers S2
  only.

## 2. The reading of R1 on the tcc-wasm kit

The kit traps today. Each row is a current trap site and its planned
removal (reading, not ruled; Q-S1-1 and Q-S1-8 decide the forms).

| # | Trap site | Removal |
|---|---|---|
| T-1 | `natAdd` and `natMul` trap on u64 overflow (`docs/host/README.md:105`) | Each operation has one canonical form. The checker discharges a no-overflow obligation for each use, or it refuses with `REFUSE_TRAP` and a fix hint (Q-S1-1). |
| T-2 | Lazy trap flags: each value carries a word and a trap flag (`docs/host/README.md:120`, `src/front/lower.c`, `src/ir.h`) | When R1 holds at check time, no value can carry a set flag. The flag words go away from the IR and the heap layout. |
| T-3 | `IR_STMT_TRAP` lowers to `unreachable` (`src/wasm.c:269`) | The IR loses `IR_STMT_TRAP`. |
| T-4 | A failed `memory.grow` lowers to `unreachable` (`src/wasm.c:296`, `docs/host/README.md:146`) | The cost bound gives the largest heap. The module declares a fixed memory (minimum = maximum) and has no `memory.grow`. |
| T-5 | An entry traps when a `Flag` argument is larger than 1 (`src/wasm.c:303`, `docs/host/README.md:149`) | Argument decode is total. A bad argument gives a typed `Refused` result. |
| T-6 | A tag out of range in `br_table` traps (`docs/host/README.md:152`) | The same total decode. A tag that comes from inside the module is in range by construction. |
| T-7 | A filler `unreachable` ends each function body (`src/wasm.c:237`, `src/wasm.c:315`) | Typed blocks give each body a value on every path, so the filler is not necessary. |
| T-8 | `i64.div_u` in the `natMul` overflow test (`src/wasm.c:184`) | The divisor is never 0: a `select` puts 1 in its place. The opcode scan admits `i64.div_u` only in this guarded shape, or the overflow test changes (Q-S1-1). |
| T-9 | Stack depth is engine-defined | Folds lower to loops. The lowered call graph must be acyclic, so the depth has a bound. The bound goes into the cost record. |
| T-10 | The evaluator prints `trap` (`docs/host/README.md:87`, `src/front/eval.c`) | `eval` has no trap result. A test that expects `trap` becomes a check refusal or a typed result. |

The gate proves R1 on the target with an opcode scan. The scan walks the
code section of each module (not the raw bytes). It refuses `unreachable`
(0x00), `memory.grow` (0x40) and each other opcode that can trap, except
the guarded shape of T-8.

The entry result is a sum: `Ok v`, `Refused code` or `Underfunded need`
(reading, not ruled). The entry prologue calls `budget_left`, compares the
result with the bound constant of the entry and returns `Underfunded`
when the budget is too small.

## 3. The base signature from restrict-lang

The source is restrict-lang at a0f4784: `SPEC.md` sections 5 and 6, and
`examples/mirror.lang`, `examples/restrict.lang`,
`examples/restrictkit.lang` and `examples/charter.lang`.

- Kept: `Move`, the mirror state, `R.Dec`, the `rules` form, `Env`,
  `step`, the hooks `transferred`, `created` and `destroyed`, the rule
  tests `holderCap`, `classCap`, `countryIn` and `lockUp`, `canTransfer`,
  `isVerified`, the class map `cls` and `inSet`, the credential
  operations `zkHpAt`, `zkSignAt`, `zkVerifyAt`, `issue` and `register`,
  the setters and `active`.
- Changed: `toNat` traps above 2^64 - 1 in restrict-lang (SPEC.md section
  6). Under R1 it needs a bound obligation or a sum result (Q-S1-1).
  `U256` has no native Wasm type (Q-S1-8).
- Dropped: the DAO state, `propose`, `enact`, the ballot context, `yn`,
  `passCon` and `regimeOf` (section 4 replaces them). The EVM pieces drop
  too: the MODEXP precompile path of `zkHpAt`, the kit CALL form, `revert`
  arms and the ABI selectors.

## 4. Governance

- The constitution is a record: the epoch, t, n, the FROST group key, the
  member keys and the hash of the active rule set.
- An amendment is a record: the next epoch, the hash of the new
  constitution, and a Schnorr signature under the group key of the current
  constitution. Signers make it offline. No online vote occurs.
- Self-amendment: an amendment can change t, n, the members and the group
  key (after a new offline key generation).
- Compile time: langc reads the chain and checks each link: a valid
  signature under the previous group key, an epoch that grows by 1, and
  1 <= t <= n (Q-S1-3 asks about a floor). A failed link is a check
  refusal with a fix hint.
- On the target: the export `amend` takes a signed amendment, checks it
  under the stored group key, and moves to the new constitution (Q-S1-4
  sets what it can change).
- The verifier is plain C in the kit: secp256k1 point arithmetic and the
  Schnorr check of RFC 9591 (FROST(secp256k1, SHA-256)). Verification does
  not need the FROST signing rounds. Test vectors come from RFC 9591.

## 5. The ERC-3643 export surface on Wasm

The module exports `canTransfer`, `transferred`, `created`, `destroyed`,
`isVerified`, `issue`, `register` and `amend`. `bindToken` and
`unbindToken` become amendments. Each export returns the entry sum of
section 2. A hook does not stop a forced transfer: when a rule fails, it
records `Broken`, as restrict-lang does (SPEC.md section 6).

## 6. The agent surface

| Item | Place |
|---|---|
| One canonical form per operation, `langc fmt` | `src/fmt.c`; the gate checks that `fmt` is a fixed point on each example |
| `langc check --json` with fix hints and counts (parsed, typed, laws discharged) | `src/main.c` and `docs/CHECK-JSON.md` |
| `SKILL.md` with 3 to 5 graded examples | `SKILL.md` |
| `langc mcp`, an MCP server in C | `src/mcp.c` (stdio JSON-RPC) |
| `AGENTS.md` and the README table of when to use the language | `AGENTS.md`, `README.md` |
| Token-count comparison against Python and Rust | `docs/TOKENS.md` |
| MCP registry entry, OpenAPI description, the price in the 402 response | `docs/openapi.yaml`, `server.json` |
| `FUNDING.yml`, `funding.json`, `llms.txt`, `.well-known/ai-donate.json` | the repo root and `.github/` (Q-S1-7) |

## 7. Slices

| Slice | Deliverable | Gate row |
|---|---|---|
| S1 | Q-S1 rulings; `SPEC.md` and `probe/CAPABILITY.md` filled; the base signature ported to the tcc-wasm front end (check and eval) | the restrict-lang examples give the same verdicts in eval |
| S2 | R1 in the checker: `REFUSE_TRAP`, the arithmetic obligations, the entry sum, no `trap` in eval | each old trap test now refuses or gives a typed result |
| S3 | Wasm lowering with no trap: no `IR_STMT_TRAP`, fixed memory, typed blocks, wide integers | the opcode scan passes; the differential grid has 0 mismatches |
| S4 | The cost bound, `budget_left`, `Underfunded`, the bound in the ABI | the measured cost is at most the bound on each grid case |
| S5 | Governance: the chain check, the C verifier, `amend` | the RFC 9591 vectors pass; each bad chain refuses |
| S6 | The credentials on Wasm and the full ERC-3643 surface | the restrict-lang credential tests pass on Wasm |
| S7 | The ES module + JSON target | ES module and Wasm give the same results on the grid |
| S8 | `fmt`, `check --json`, `mcp`, `SKILL.md`, `AGENTS.md`, the README table, `docs/TOKENS.md` | `fmt` fixed point; MCP calls answer; the token table is reproducible |
| S9 | Discovery and funding files, the OpenAPI description, the x402 endpoint, the registry entry | the 402 response carries the price; the files validate |

### S1 units (hand build, USER ruling 2026-11-23)

The source is a read-only gap survey of 2026-11-23 (outside the repo:
`bylaw-lang-work/s1/gap-survey.md`). These are readings, not rulings:

- The restrict-lang verdicts are the check-ok runs of
  `examples/mirror.lang` and `examples/restrict.lang` (their `Path ...
  refl` rows) and the run scripts `test/run/mirror.script` and
  `test/run/restrict.script`. `examples/restrictkit.lang`,
  `test/restrict.sh` and `test/dao.sh` need the EVM or the DAO, so they
  drop. `examples/charter.lang` needs `yn`, `passCon`, `regimeOf` and a
  higher inductive type; a trimmed copy keeps only `active`.
- Trimmed copies go below `test/restrict/`, with
  `test/restrict/expect.txt`. They write `Eq` in place of `Path`.
  `test/gate.sh` gets a check-ok loop and an eval loop for that directory
  (copies of the loops for `examples/`). The copies stay out of
  `examples/`, because the IR and Wasm loops refuse them before S3.
- `bindToken` and `unbindToken` become amendments (section 5), so they
  are not in S1. The trimmed mirror sets the bound token in the initial
  state.
- A run row becomes a nullary definition and an eval row. S1 has no `run`
  verb.
- Each unit adds its rows when they pass, so each gate stays EXIT 0. The
  restrict copy splits in two: the rules part (U4) and the credential
  part (U7).

| Unit | Content | C lines (est.) | Rows that pass |
|---|---|---|---|
| U0 | `probe/CAPABILITY.md`; `SPEC.md` sections 2 to 8; the two gate loops for `test/restrict/` | 0 | none (loops only) |
| U1 | Words: `U256` as four i64 limbs, `Addr`, the literals `Nu` and `0x` with 40 hex digits, add, sub, eq, le, `addrEq`, `addrToU256`, `toU256`, `toNat`, print | 500 | the word rows of the unit |
| U2 | The keyed map `Map K V`: `mapEmpty`, `mapGet`, `mapSet`, `mapOf` | 350 | the map rows of the unit |
| U3 | The `state` form; `Env` (`makeEnv`, `now`, `caller`, `self`); the `event` form and `Out`; the entry result `Option (Prod State (List Out))` | 450 | the mirror rows |
| U4a | The dependent eliminator `elim` (Q-S1-10) | 200 | the `elim` rows of the unit |
| U4b | The `rules` form, dotted names, `Empty`, `R.Dec` | 250 | the restrict rule and `canTransfer` rows |
| U5 | `hash` (keccak-256 of words) | 200 | the hash rows of the unit |
| U6 | BN254 Fp and G1 | 450 | the curve rows of the unit |
| U7a | bLSAG; `zkKey`, `zkHpAt`, `zkSignAt`, `zkVerifyAt` | 450 | the `zk` rows of the unit |
| U7b | `issue`, `register` and `isVerified` in `test/restrict/rules.lang` | 0 | the restrict credential rows |
| U8 | A trimmed `Charter` in `domain/domain.lang`; `active` by `fold` | 0 (about 50 lines of .lang) | the `active` rows |

S1 close (2026-11-25). U0 to U8 are DONE, each with a green gate. U7 is
split in two: U7a (the C half: bLSAG, `zkKey`, `zkHpAt`, `zkSignAt` and
`zkVerifyAt`) and U7b (the credential rows `issue`, `register` and
`isVerified` in `test/restrict/rules.lang`). U8 puts `Size`, `RuleSet`,
`ruleOf`, `Charter` and `active` in `domain/domain.lang`; the rows are in
`test/restrict/charter.lang`. The USER ruled the open findings on
2026-11-25:

- Finding 9 (keep public): `ecAdd`, `ecMul`, `zkKey`, `zkHpAt`,
  `zkSignAt` and `zkVerifyAt` stay public builtins (restrict-lang: kit
  only).
- Finding 12 (keep R4): an event field is a domain name, so a definition
  cannot have the name of an event field. The restrict row `regClass` is
  `regDaveClass` in `test/restrict/rules.lang`.
- Carry to S2: (1) the `EVAL_OVERFLOW` text names Nat for the U256 and
  curve traps (DONE U5); (2) the `REFUSE_NAME` text of an event says
  "domain constructor" (DONE U6); (3) a `Flag` value prints `1`,
  restrict-lang prints `flagYes` (DONE U6, a `SPEC.md` deviation); (4)
  the text of `elim-motive-dom` follows the motive domain (DONE U6);
  (6) `parse_rules` does not set `is_rec` (DONE U6); (7) `canTransfer`
  is a fixed name (DONE U6); (8) the test `State` keeps `decided`, which
  SPEC.md section 5 drops (DONE U6); (10) dead branches in the zk glue;
  (11) no independent oracle for bLSAG.

### S2 units (hand build, USER ruling 2026-11-25)

The rulings are Q-S2-1 to Q-S2-5 (section 1). A unit that makes a new
refusal also rewrites each fixture that the refusal hits, so each gate
stays EXIT 0. For this reason the check runs in report mode (a list of
open obligations, no refusal) from U1 to U4, and U5 makes it refuse.

| Unit | Content | C lines (est.) | Rows |
|---|---|---|---|
| U1 DONE | The interval pass in `check.c` on each definition alone (Q-S2-2): intervals from literals, closed terms and the branches of `natLe`, `u256Le` and `natEq` in `flagIf` only (`either` and `elim` give no facts). The fit tests `natAddOk`, `natMulOk`, `u256AddOk` and `u256MulOk` (check, eval, lower, Wasm); their true branch discharges the operation on the same operands. The obligations of `natAdd`, `natMul`, `u256Add`, `u256Mul` and `toNat`. Report mode: `langc obligations FILE` lists each open obligation with its fix hint | 500 | the fit test rows; the report rows of a new fixture |
| U2 DONE | `Entry A` (Q-S2-3): `ok`, `refused`, `underfunded`. The hooks of `test/restrict/` return `Entry (Prod State (List Out))`; the revert arm gives `refused`; `step` and `register` (`now + regD`) take fit tests | 250 | the mirror and hook rows print `ok` or `refused` in place of `some` or `none` |
| U3 DONE | The checked `G1` (Q-S2-4): `g1Of`, `g1X`, `g1Y`, the generator; total `ecAdd`, `ecMul` and `zkHpAt`; `zkSignAt` returns an `Option`; `zkVerifyAt` gives the false flag for a bad ring. Findings 10 and 11 | 350 | the bn254, zk and credential rows |
| U4 DONE | Fit tests or bounds in each fixture (`examples/`, `test/ir`, `test/eval`, `test/restrict`, `domain/`) until the report of U1 is empty on each file | 0 | the entries rows of the fit tests |
| U5 DONE | `REFUSE_TRAP` on: an open obligation refuses with its fix hint. Eval has no `trap` result (T-10); `EVAL_OVERFLOW` goes (finding 1); the trap branch of the restrict eval loop in `test/gate.sh` goes | 100 | the check refusal rows of the old trap definitions |
| U6 DONE | Findings 2, 4, 6, 7 and 8; finding 3 as a `SPEC.md` deviation (Q-S2-5); `SPEC.md` sections 5 and 6 give the S2 forms | 80 | the rows of each finding |

U1 has two parts. U1a DONE 2026-11-25: the fit tests `natAddOk`,
`natMulOk`, `u256AddOk` and `u256MulOk` (check and eval; `natAddOk` and
`natMulOk` lower to the carry test of `src/wasm.c` and `i64.eq 0`, with
no new IR op; the two U256 tests refuse with REFUSE_WORD until S3).
Rows: 7 eval rows (`entries addOk`, `entries mulOk`), 4 restrict eval
rows (`words addFitYes` to `words mulFitNo`), the Wasm grid of `addOk`
and `mulOk` at the u64 edges. Gate `S2-gate-u1a.log` EXIT 0: examples
10, parse 9, check 47, evals 39, restrict 10, restrict evals 68, ir 10,
wasm 13, differential 1013 cases, 0 mismatches.

U1b DONE 2026-11-26, so U1 is DONE: the interval pass
`check_obligations` in `check.c` (intervals with U256 bounds, the bound
facts of `natLe`, `u256Le` and `natEq` and the fit facts of the four fit
tests in their true branches, structural equality of operands on de
Bruijn levels, a memo for each global) and the verb
`langc obligations FILE`. The obligations are `natAdd`, `natMul`,
`u256Add` and `toNat`. `u256Mul` has no op in the signature, so its
obligation has no site until S3. `natSub` and `u256Sub` stop at 0, so
they have no obligation, and each gets the monus interval. Rows:
`test/r1/` (5 fixtures, 10 rows in `test/r1/expect.txt`: open 3, fit 1,
bound 3, closed 2, word 1). The closed fixture uses the name `peak`,
because `top` is a domain field (rule R4). Gate `S2-gate-u1b.log` EXIT 0:
examples 10, parse 9, check 47, evals 39, obligations 5 files, restrict
10, restrict evals 68, ir 10, wasm 13, differential 1013 cases, 0
mismatches, review and domain regressions passed. The report of each
fixture (the U4 work list, lines): `examples/` algebra 2, entries 8,
equality 1, formers 1, functions 2, monad 3, and 0 for inventory, laws,
sigma and universes (17 lines); `test/restrict/` mirror 4, rules 7,
words 3, and 0 for bn254, charter, elim, hash, maps, rules-small and zk
(14 lines). U2 is next.

U2 DONE 2026-11-26: the built-in `Entry A` with `ok A`, `refused Nat`,
`underfunded Nat` and the eliminator `entry f r u e` (one case for each
constructor in constructor order, the scrutinee last, as `option`). Five
ops at the end of the Op enum: `OP_ENTRY`, `OP_OK`, `OP_REFUSED`,
`OP_UNDERFUNDED`, `OP_ENTRY_ELIM`. `rule_some` is generic (the row gives
the type former and the constructor), so `ok` uses it. Two new rules:
RULE_CODE (`refused n`, `underfunded n`; a declared `Entry A` type is
necessary, as for `none`) and RULE_ENTRY. `Entry` is not a monad carrier
and no State field holds it. Lowering refuses each Entry value with
REFUSE_ENTRY until the S4 entry ABI. Row: `test/ir/entry.lang`, an
inline block in `test/gate.sh` in the form of the `tree.lang` block.
`langc ir` lowers only the defs with Nat or Flag parameters and a Nat or
Flag result, so the fixture returns Nat and the Entry is the scrutinee
of a stuck `entry`. The hooks of `test/restrict/` return
`Entry (Prod State (List Out))`. `stepT`, `stepM` and `regSet` return
`Entry State`, each add is in the true branch of its fit test, and the
false branch gives `refused 2`. The revert arm gives `refused 1`. The
rows that want a State use the helpers `stateOr` and `stepS`; `withOut`
adds the outputs. Changed form: mirror `out1`, `out8`, `out9`, `out10`
(`none` to `refused 1`), `out7`, `out11`, `out13` (`some` to `ok`), and
the rules refl rows `issueSets`, `issueNotIssuer`, `issueNoSlot2`. New
rows: `mirror fitMint => refused 2` (alice holds 2^256 - 1, then a mint
of 1u) and `rules fitReg => refused 2` (`now` = 2^64 - 1). Deviations
from the design: (1) `fitReg` calls `regSet`, not `register`, because
`register` takes the 5 signature words as separate arguments and the
kit has no list index to take them from `sigD`. (2) The `stepT` guard
covers the whole `makeState`, so a self-transfer (`f == t`) where
`bal t + x` is more than 2^256 - 1 gives `refused 2`, although the
`f == t` branch does not add (the U1 checker needs the guard on the
same operands as the add). Gate `S2-gate-u2.log` EXIT 0: examples 10,
parse 9, check 47, evals 39, obligations 5 files, restrict 10, restrict
evals 70, ir 10, the REFUSE_ENTRY row, wasm 13, differential 1013 cases,
0 mismatches, review and domain regressions passed. Reports (the U4
work list): mirror 4 to 1 (`inc`), rules 7 to 3 (`inc`, `slot` 2
times). U3 is next.

U3 DONE 2026-11-26: the checked `G1` (Q-S2-4). New built-ins: the type
`G1` (RULE_TYPE0, as `U256`), `g1Of : U256 -> U256 -> Option G1`,
`g1X : G1 -> U256`, `g1Y : G1 -> U256` and `g1Gen : G1` (the point
(1, 2)). Five ops at the end of the Op enum: `OP_G1`, `OP_G1_OF`,
`OP_G1_X`, `OP_G1_Y`, `OP_G1_GEN`. The rule_fixed table has a result
column. `ecAdd : G1 -> G1 -> G1`, `ecMul : G1 -> U256 -> G1` and
`zkHpAt : G1 -> U256 -> G1` are total. `zkSignAt` takes a `List G1` and
gives `Option (List U256)`. `zkVerifyAt` takes a `List G1` and gives a
`Flag`. Deviations from the design: (1) a `G1` keeps the pair-of-words
value and prints `pair X Y`, as `Flag` keeps its Nat value (Q-S2-5), so
the point rows keep their text. (2) A failure of the curve invariant in
eval gives `internal` (NULL), not a trap: the checker makes it
unreachable. (3) A bad ring, a bad key or a key image that is not on the
curve gives `none` from `zkSignAt` and `flagNo` from `zkVerifyAt`. The
zk_unroll path also puts a closed key image through the curve test; an
open key image stays stuck. (4) An H_p failure gives the point at
infinity (0, 0). (5) Finding 10: the dead trap branches go, and the
`ctx` parameter of zk_unroll goes (it was always equal to `poll`). (6)
`SPEC.md` lines 112, 133, 134 and 144 give the new types and results,
with no curve trap. Changed rows: the 4 bn254 trap rows become 6 rows
(`addBad 1 => 1`, `addBad 2 => 0`, `mulBad 0 => 0`, `mulBad 1 => 1`,
`coordP 2 => 1`, `coordBig 1 => 1`). New rows: the check row
`g1-pair.lang TYPE_MISMATCH` (a pair of words is not a `G1`); the bn254
refl rows `ofGen`, `ofInf`, `ofBad`, `genX`, `genY`; the zk refl rows
`signOut`, `signEmpty`, `verifyEmpty`, `badImg`, `sigOracle`; and the zk
def `badImgOpen` (an open key image; it must check). Finding 11, guest
part: `sigOracle` gets the key image of `sigA` from a second path
(`ecMul` and `zkHpAt`), not from the signer. The rest of finding 11 stays
open: the chain `c_1`, `s_i` has no independent oracle yet, because it
needs a keccak oracle. Gate `S2-gate-u3.log` EXIT 0: examples 10, parse
9, check 48, evals 39, obligations 5 files, restrict 10, restrict evals
72, ir 10, wasm 13, differential 1013 cases, 0 mismatches, review and
domain regressions passed. Reports: bn254 0, zk 0, rules 3 (`inc`,
`slot` 2 times; no change from U2). U4 is next.

U4 DONE 2026-11-26: the fit tests in each fixture. The U1 report is
empty on each of the 26 program files. Rulings (s2/u4/DESIGN.md sec 2):
(R1) A definition that can overflow only on a large input takes form F:
the operation goes in the true branch of its fit test on the same
operands, and the fallback has the same result type
(`flagIf (natAddOk a b) (natAdd a b) 0`; `n` for `inc` in mirror and
rules; `0u` for `slot` in rules). Lowering, the ABI and the grid do not
change. (R2) A deliberate trap test with a closed overflow moves to a
parking file in `test/r1/`: `spine-trap.lang` (`upTrap`, `trapHead`,
`trapSum`, `filterTrap`, `bindTrap`, `stackTrap`), `words-trap.lang`
(`wide`, `overNat`) and `entries-trap.lang` (the old forms of `addPrice`
and `scale`). `test/r1/expect.txt` pins their 12 report lines in
definition order. U5 changes each parked definition into a `test/check/`
`REFUSE_TRAP` row. Deviation: the table below gave the two words rows to
U5; U4 parks the two definitions, so the words report is empty. (R3)
`lazy` in `test/ir/lazy.lang` and `evidence` in `test/ir/proof-trap.lang`
are trap tests in name only: the trap is in an operand, not closed. They
take form F: `lazy 3 => 3` stays, `langc ir` lowers `lazy.lang`, and
proof-trap stays in the differential. (R4) `domain/domain.lang` takes
form F on its 3 operations (`lineTotal` natMul, `total` natAdd, `depth`
natAdd). The pass does not see domain definitions: `langc obligations
domain/domain.lang` gives `REFUSE_DATA` (rc 1). A copy with renamed
families (s2/u4/scratch/domain-defs-renamed-f.lang) gives rc 0 and an
empty report. The inventory rows `test/eval/expect.txt:20` to `:22` do
not change. (R5) Deviation: the fallback `0u` of `slot` in rules is slot
0 of class 0. The S2 review found that `issue` and `ringKey` could reach
that fallback. They now check that the slot index fits: `issue` gives
`refused 2` for a class at or above 2^255, and `ringKey` gives `none`.
(R6) Text fixes in this close: the comments of the two
words trap rows were swapped, and the U1 row names `flagIf` only
(`either` and `elim` give no facts). Small additions to the design:
`words.lang` has a 1-line comment where `wide` and `overNat` were;
`spine.lang` has a 2-line S2 U4 comment after its header; the
`lazy.lang` comment says "a lazy trap in name only"; `spine-trap.lang`
also holds the helpers `noNats` and `upFrom` (form F) and the 4 comments
of the moved definitions. Changed rows: `test/eval/expect.txt:2`
`entries addPrice 18446744073709551615 1 => 0` and `:3` `entries scale
4294967296 4294967296 => 0`; the restrict rows `words wide` and `words
overNat` go (restrict evals 72 to 70); the gate spine block goes from 13
calls to 5. The `EVAL_OVERFLOW` branch of the gate spine loop stays; U5
removes it. Gate `S2-gate-u4.log` EXIT 0: examples 10, parse 9, check
48, evals 39, obligations 8 files, restrict 10, restrict evals 70, ir
10, wasm 13, differential 983 cases (1013 in U3), 0 mismatches, review
and domain regressions passed. U5 point (R4): the obligations pass must
also walk the `ORIGIN_DOMAIN` definitions. U5 is next.

U5 DONE 2026-11-29: `REFUSE_TRAP` on. Rulings (s2/u5/DESIGN.md sec 2):
(R1) `main.c` runs `check_program` before each command, `obligations`
too, so the refusal is not in `check_program`: a new `check_traps` runs
for each command but `obligations`. (R2) One obligation walk with a
`refuse` field (`obl_run` is the shared runner); `obl_open`, the only
record point, gives `langc: REFUSE_TRAP: DEF: OP: open: HINT`. The first
failure wins. (R3) The walk also takes the domain definitions; the U1
report stays empty on the 26 program files, and `langc obligations
domain/domain.lang` stays `REFUSE_DATA` (rc 1). (R4) 9 rows
`test/check/trap-*.lang` (table below); `trapHead` has no row, because it
has no operation of its own; check refusals 48 to 57. The parking files
stay in `test/r1/` as fixtures of the obligations report, which does not
refuse. (R5) Deviation: `print_result` gives `INTERNAL` for a trap value,
and `m->overflowed` (no reader) goes, but `overflow()` in `src/front/eval.c`
still makes a trap value. Eval reduces the three operands of `flagIf`
before it picks one, so form F makes a trap value in the branch that it
drops; the U5 design made `overflow()` an internal error, and the gate then
failed on each form F call with a large input (10 failures, 83
differential mismatches). The trap value kinds and `IR_STMT_TRAP` stay
until S3. (R6) The trap branches of the eval and spine loops of
`test/gate.sh` go; the Wasm `Flag` trap text stays until S3. (R7)
`SPEC.md` rows 149 and 194 to 196 only. (R8) `lazy` and `proof-trap` keep
their names. Deviations: (D1, R4) `trapSum` calls `upTrap`, which has an
open `natAdd` of its own and refuses first, so `trap-sum.lang` calls
`upFrom` (form F) in place of `upTrap`; a header line says so. (D2, R6)
`test/gate.sh` runs `set -eu`, so the eval and spine loops lose their
`want_err` lines and the `$want_err` in each case pattern. (D3) The gate
compiles with `-Wextra`: `print_result` lost its only use of `err`, so it
takes `(void)err`. (D4) The eta regression of `test/review.sh` used an
open `natAdd`, which now refuses; it uses `natSub` (`value unit 9 4 =>
5`). Small additions: the `check.h` comment of `check_obligations` says
"each definition with a body (the domain ones too since S2 U5)";
`check_traps` passes `out = NULL` (`o->out` has 1 use, in report mode).
`overflowed` is gone from `src/`. Gate `S2-gate-u5.log` EXIT 0: examples
10, parse 9, check 57, evals 39, obligations 8 files, restrict 10,
restrict evals 70, ir 10, wasm 13, differential 983 cases, 0 mismatches,
review and domain regressions passed. U6 is next.

U6 DONE 2026-11-29: findings 2, 3, 4, 6, 7 and 8. Rulings
(s2/u6/DESIGN.md sec 2): (R1, finding 2) `CtorInfo` (`src/front/core.h`)
has a new `is_event` field: `check_event` sets it to 1 and `check_ctor`
sets it to 0 (the arena is not zeroed). `name_owner` gives "an event"
for an event name and "an event field" for a field of an event; the
other constructors keep "a domain constructor" and "a domain field".
(R2, finding 4) When an `elim` call has too few arguments, the checker
first checks the last argument against the motive domain, and a
mismatch gives the type text of that check. If the last argument
checks, the count text says where the count comes from: `elim: the
motive is on T, so it needs N cases before the scrutinee; found M`.
(R3, finding 6) `parse_decl` sets `is_rec` to 0. (R4, finding 7) A
program has one rules form: its view is `canTransfer`, the module export
(section 5). A second rules form refuses with `REFUSE_NAME`
(`canTransfer is already defined`). No C change. (R5, finding 8)
`decided` goes from the test `State` of `test/restrict/mirror.lang` and
`test/restrict/rules.lang`; 4 rows of `test/restrict/expect.txt` lose
one address word. (R6, finding 3) A `Flag` row in the `SPEC.md` section
5 table records the deviation (Q-S2-5 (a)): `langc eval` prints a Flag
result as `1` or `0`, the i64 of the Wasm target, and a Flag inside a
value as `flagYes` or `flagNo`. (R7) `SPEC.md` sections 2, 5 and 6 give
the S2 forms: `REFUSE_TRAP`, `Entry A`, the fit tests, the checked `G1`,
the refusal line form and the report mode. (R8) `lazy.lang` and
`proof-trap.lang` keep their names until S3. New rows
`test/check/expect.txt:58` `event-field-def.lang REFUSE_NAME` (`movedTo
is an event field (rule R4)`) and `:59` `rules-two.lang REFUSE_NAME`;
check refusals 57 to 59. Three new text pins in `test/gate.sh`: the
event text on `event-def.lang`, the event field text on
`event-field-def.lang` and the type text on `elim-motive-dom.lang`.
Deviations: (D1, R1) `test/check/event-field.lang` already exists (a
`REFUSE_EVENT` row), so the R1 row is `event-field-def.lang`, and its
event line comes from `event-proj.lang` (the event of `event-def.lang`
has no field). (D2, R2, open) When an `elim` call omits the scrutinee,
the last argument is a case, so the error is the type text of that
case, not the count text. Gate `S2-gate-u6.log` EXIT 0: examples 10,
parse 9, check 59, evals 39, obligations 8 files, restrict 10, restrict
evals 70, ir 10, wasm 13, differential 983 cases, 0 mismatches, review
and domain regressions passed. The S2 close is next.

The rows that expect `trap` at the start of S2 and the unit that changes
each one (plan; each unit records the final row):

| Row | Unit | New form |
|---|---|---|
| `test/restrict/expect.txt:2` `words wide => trap` (`toNat` of 2^256 - 1, above 2^64 - 1, closed) | U4 DONE (parked), U5 DONE | U4: the row goes and `wide` moves to `test/r1/words-trap.lang`; U5: final row `test/check/expect.txt:54` `trap-wide.lang REFUSE_TRAP` (`wide: toNat: open`) |
| `test/restrict/expect.txt:3` `words overNat => trap` (`toNat (u256Add big 1u)`: `u256Add` past 2^256 - 1, closed) | U4 DONE (parked), U5 DONE | U4: the row goes and `overNat` moves to `test/r1/words-trap.lang`; U5: final row `test/check/expect.txt:55` `trap-over-nat.lang REFUSE_TRAP` (`overNat: u256Add: open`) |
| `test/restrict/expect.txt:48` to `:51` `bn254 addBad`, `mulBad`, `coordP`, `coordBig` => trap | U3 DONE | `g1Of` gives `none`; final rows `test/restrict/expect.txt:49` to `:54`: `addBad 1 => 1`, `addBad 2 => 0`, `mulBad 0 => 0`, `mulBad 1 => 1`, `coordP 2 => 1`, `coordBig 1 => 1` |
| `test/eval/expect.txt:2` `entries addPrice 18446744073709551615 1 => trap` | U4 DONE | the fit test form; final row `test/eval/expect.txt:2` `entries addPrice 18446744073709551615 1 => 0`; the old form is parked in `test/r1/entries-trap.lang` |
| `test/eval/expect.txt:3` `entries scale 4294967296 4294967296 => trap` | U4 DONE | as `addPrice`; final row `test/eval/expect.txt:3` `entries scale 4294967296 4294967296 => 0` |
| `test/r1/spine-trap.lang` `upTrap`, `trapHead`, `trapSum`, `filterTrap`, `bindTrap`, `stackTrap` (parked in U4; U4 removed the 8 gate spine calls of the last five) | U5 DONE | final rows `test/check/expect.txt:49` to `:53`: `trap-up.lang`, `trap-sum.lang`, `trap-filter.lang`, `trap-bind.lang`, `trap-stack.lang`, each `REFUSE_TRAP` on `natAdd`; `trap-sum.lang` calls `upFrom` (form F) in place of `upTrap` (deviation D1); `trapHead` has no row (no operation of its own) |
| `test/r1/entries-trap.lang` the old forms of `addPrice` and `scale` (parked in U4) | U5 DONE | final rows `test/check/expect.txt:56` `trap-add-price.lang REFUSE_TRAP` (`natAdd`) and `:57` `trap-scale.lang REFUSE_TRAP` (`natMul`) |

S2 close (2026-11-29). U1 to U6 are DONE, each with a green gate. R1
holds in the checker: an open arithmetic obligation refuses with
`REFUSE_TRAP` and its fix hint, a hook returns `Entry (Prod State (List
Out))`, the curve operations are total on the checked `G1`, and no eval
row gives `trap`. Each row of the table above that expected `trap` at
the start of S2 now refuses or gives a typed result. Close gate
`S2-gate-close.log` EXIT 0 with the U6 counts. Carry to S3: (a) eval
reduces the three operands of `flagIf`, so the trap value kinds and
`IR_STMT_TRAP` stay (U5 R5): S3 makes eval `flagIf` lazy or keeps the
trap value as the value of a dropped branch; (b) the reverse `elim`
case (a motive on `Unit`, a `Sum` scrutinee, 2 cases) still gives "a
function is not a term of type Unit", because extra arguments are legal
and the count cannot tell; (c) U6 D2: an `elim` call that omits the
scrutinee gets the type text of its last case, not the count text; (d)
`u256Mul` has no eval built-in, so `SPEC.md` has no row for it until
S3; (e) the S1 carry items (10) and (11) have no unit yet. S3 is next.

## 8. Open questions (S1, RULED 2026-11-23)

Each question has a recommended answer (a). The USER ruled all nine on
2026-11-23 and chose (a) for each. Section 1 holds the answers.

- Q-S1-1. The arithmetic form. (a) One form for each operation, with a
  no-overflow obligation that the checker discharges or that the program
  proves; the fix hint names the missing bound. (b) Checked operations
  that return a sum. (c) Saturating operations.
- Q-S1-2. The cost unit of the bound. (a) Wasm instructions executed, one
  unit each (the wasmtime fuel model). (b) A weighted table for each
  opcode.
- Q-S1-3. A floor on t. (a) The checker requires t > n / 2. (b) Any t from
  1 to n. (c) t >= 2n / 3.
- Q-S1-4. What `amend` can change on the target. (a) It moves among the
  rule sets and parameters that are in the artifact; new code needs a new
  artifact whose chain extends the stored epoch. (b) Parameters only.
- Q-S1-5. Key generation and signing. (a) `langc` subcommands in C for
  offline key generation, signing and aggregation, tested with the RFC
  9591 vectors. (b) An external FROST tool; `langc` only verifies.
- Q-S1-6. The x402 endpoint. (a) A native `langc serve` that TinyCC
  builds. (b) A Cloudflare Worker that runs the ES module target. The USER
  supplies the prices, the payee address and the facilitator.
- Q-S1-7. `funding.json` and `FUNDING.yml`. The USER supplies the entity,
  the contact and the channels. (a) Until then, the account-wide
  `MavenRain/.github/FUNDING.yml` applies and the repo has no
  `funding.json`.
- Q-S1-8. `U256` on Wasm. (a) Four i64 limbs that the kit lowers. (b) Only
  u64, with bound obligations.
- Q-S1-9. The credential curve. (a) Keep the BN254 G1 bLSAG of
  restrict-lang, in C. (b) Move to secp256k1 and share the FROST code.
- Q-S1-10 (asked 2026-11-25, in U4). How `R.decide` decides a rule. (a)
  Port the dependent `elim` of restrict-lang. (b) A new primitive
  `decide : (f : Flag) -> Dec (Holds (lift f))`. (c) Defer `R.Dec`.

## 9. Open questions (S2, RULED 2026-11-25)

Each question has a recommended answer (a). The USER ruled all six on
2026-11-25 and chose (a) for each. Section 1 holds the answers.

- Q-S2-1. How the checker discharges an arithmetic obligation (Q-S1-1
  (a)) on a term that is not closed. (a) Intervals and fit tests: the
  checker gives each `Nat` and `U256` term an interval from literals,
  closed terms and the branches of a test (`natLe x K`, `u256Le x K`,
  `natEq x K`). New total tests `natAddOk`, `natMulOk`, `u256AddOk` and
  `u256MulOk` (each `-> Flag`) discharge the operation on the same two
  operands in their true branch. `toNat x` needs `x` at most 2^64 - 1.
  Else `REFUSE_TRAP` names the operation, the operand and the test to
  add. (b) Intervals only, no fit tests. (c) A proof argument on each
  operation: an `Eq` that the fit test gives the true flag.
- Q-S2-2. The scope of the check. (a) Each top-level definition alone:
  each parameter, state word and map value has the full range of its
  type, so a definition that checks is total for each argument. (b) The
  residual of each entry after partial evaluation: a helper is checked
  at each use.
- Q-S2-3. The entry sum in S2. (a) A built-in type `Entry A` with the
  constructors `ok A`, `refused Nat` and `underfunded Nat`. The hooks
  return `Entry (Prod State (List Out))` in place of `Option (...)`. The
  false branch of a fit test gives `refused code`. Only the S4 prologue
  makes `underfunded`. (b) Keep `Option` in S2 and add the sum in S4.
- Q-S2-4. The curve and credential traps. (a) `G1` becomes a base type
  with one check `g1Of : U256 -> U256 -> Option G1`, the projections
  `g1X` and `g1Y`, and the generator. `ecAdd`, `ecMul` and `zkHpAt` are
  then total. `zkSignAt` returns `Option (List U256)`. `zkVerifyAt` gives
  the false flag for a bad ring. (b) Each curve operation returns an
  `Option`. (c) The checker refuses each curve operation on an open
  point.
- Q-S2-5. Finding 3, the print form of a `Flag`. (a) Keep `1` and `0`:
  the Wasm ABI gives an i64 and the differential grid compares the two
  outputs directly. `SPEC.md` records the deviation from restrict-lang.
  (b) Print `flagYes` and `flagNo`, as restrict-lang does.
- S2 build tier. (a) Hand build, as in S1. (b) wf-builder Fable xhigh
  after the Fable reset (2026-11-27 07:00 PT). (c) wf-builder opus xhigh
  now (the Tiers fallback).
