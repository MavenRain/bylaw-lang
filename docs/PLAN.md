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

USER answers to the S3 questions of section 10 (AskUserQuestion,
2026-11-29, verbatim option labels):

- Q-S3-1. "(a) Lazy flagIf (Recommended)". (a): eval evaluates the flag,
  then only the selected branch; partial application and `flagIf` as a
  value stay. The trap value kinds then go.
- Q-S3-2. "(a) Heap block (Recommended)". (a): each live `U256` or `Addr`
  value is a four-slot heap block in fixed linear memory; the value is
  its pointer.
- Q-S3-3. "(a) Hand build (Recommended)". This ruling covers S3 only.
- Q-S3-4. "(b) S3 unit". (b): the two `elim` diagnostics (S2 carry (b)
  and (c)) and their regression rows get an S3 unit.
- Q-S3-5. "(a) Add in S3 (Recommended)". (a): `u256Mul` gets its eval
  built-in and its Wasm lowering in S3, with the checker obligation and a
  `SPEC.md` row.
- Q-S3-6. "(b) S3 unit". (b): the S1 items (10) (dead branches in the zk
  glue) and (11) (no independent oracle for bLSAG) get an S3 unit.
- Q-S3-7. "(a) First S3 unit (Recommended)". (a): the fixes of findings A
  and B go in the first S3 unit, with one regression row each.
- Q-S3-8. "(a) Allocation bound pass (Recommended)". (a): a pass on the
  lowered IR gives each entry a constant number of heap words; an entry
  with no constant bound refuses with `REFUSE_LOWER` and a fix hint; the
  memory minimum = maximum = the largest entry bound; S4 reuses the pass.
- Q-S3-16. "Guest oracle in zk.lang (Recommended)". (a), USER
  2026-12-01: the independent bLSAG oracle is bylaw-lang code in
  test/restrict/zk.lang (the chain from the scheme text with `hash`,
  `ecAdd`, `ecMul`, `g1X`, `g1Y` and `zkHpAt` only); no new host
  harness.
- Q-S3-9 (2026-11-29, S3 s5, one more AskUserQuestion). "Stuck value
  (Recommended)". A closed `natAdd`, `natMul`, `U256` operation or
  narrowing that overflows stays a stuck operation (`VAL_STUCK` with its
  arguments), as an open term does. The type check continues,
  `check_traps` then refuses with `REFUSE_TRAP` and the fix hint, and
  each fixture row stays the same. No trap kind comes back.
- Q-S3-10 (2026-11-29, S3 s6, AskUserQuestion). "Edit fixture line 4
  (Recommended)". In `test/r1/types.lang`, each side of the equality
  of `erased` gets the form `(fun (n : Nat) => 0) (...)`. `refl` then
  checks, and the 6 obligation rows of the file stay the same. `refl`
  does not prove that two different operations that overflow are
  equal: such a program gets `TYPE_REFL`.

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
| S6 | The credentials on Wasm and the full ERC-3643 surface; the Wasm lowering of `hash`, the G1 operations, `ecAdd`, `ecMul` and the four zk operations (Q-S3-15 (a), USER 2026-12-01) | the restrict-lang credential tests pass on Wasm |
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

### S3 units (hand build, USER ruling 2026-11-29)

The rulings are Q-S3-1 to Q-S3-10 (section 1). Each unit keeps each gate
EXIT 0. The differential grid keeps 0 mismatches and at least the 1013
cases of the S2 baseline (`s2/S2-gate-oo.log:16`). The opcode scan
starts in report mode: U1 compares the counts of each module with
`test/scan/expect.txt`, each later unit lowers its counts, and U5 sets
each count to 0. From U5 on, the scan row refuses each trap opcode.
Loads and stores stay: under Q-S3-8 (a) each access is in range.

| Unit | Content | C lines (est.) | Rows |
|---|---|---|---|
| U0 DONE | Findings A and B (Q-S3-7): `stepT` tests `addrEq f t` first and returns the unchanged state; `stepM` tests `u256Eq x 0u` first. Both in `test/restrict/mirror.lang` and `test/restrict/rules.lang` | 0 | one regression row each in `test/restrict/expect.txt`: a self-transfer whose `bal + x` overflows gives `ok` with the unchanged state; a zero mint at `now = 2^64 - 1` gives `ok` |
| U1 DONE | The opcode scan: `langc scan FILE` (`src/scan.c`) decodes the code section with the immediates and lists each trap opcode of section 2 with its function and offset. T-8: the `natMul` overflow test puts 1 in place of a 0 divisor with `select` (`src/wasm.c:184`), and the scan admits `i64.div_u` only in that shape. The gate row runs the scan on each module of the grid loop | 250 | the scan row; `test/scan/expect.txt` with the current count of each module |
| U2 DONE | Lazy `flagIf` in eval (Q-S3-1, S2 carry (a)): evaluate the flag, then the selected branch only. `VAL_TRAP`, `SCRUT_TRAP` and `CORE_TRAP` go, with the `trap` text of the value printer and the `VAL_TRAP` arm of `print_result` | 120 | the eval rows stay the same; a new eval row where the dropped branch holds an overflow |
| U3a DONE | T-1, T-2 and T-3: the trap flag goes from each lowered value, from the IR and from the heap layout; `natAdd` and `natMul` lower to plain `i64.add` and `i64.mul` (the checker proved the fit); `IR_STMT_TRAP` and its trap block go (`ir.h`, `lower.c`, `wasm.c:269`) | 250 | the grid; the scan counts of the trap statement go to 0 |
| U3b DONE | T-7: typed blocks give each body a value on each path; the filler `unreachable` goes (`wasm.c:237`, `wasm.c:315`) | 150 | the grid; the filler counts go to 0 |
| U4 DONE | T-4 (Q-S3-8): the allocation bound pass on the lowered IR; an entry with no constant bound refuses with `REFUSE_LOWER` and a fix hint; the fixtures that the refusal hits get `natLe` bounds; memory minimum = maximum = the largest bound; no `memory.grow` and no growth `unreachable` | 350 | the `REFUSE_LOWER` rows; `wasm-objdump -x` shows minimum = maximum; the grid |
| U5 DONE | T-5 and T-6: total argument decode; a `Flag` larger than 1 and a tag out of range give a typed `refused` result (the unit design fixes the ABI form of `refused`); `gate.sh:268-270` expects the `refused` text in place of `trap`; each scan count is 0 | 150 | the decode rows; the scan row refuses |
| U6a DONE | Words on Wasm (Q-S3-2): each `U256` or `Addr` value is a four-slot heap block; the literals, add, sub, eq, le, `addrEq`, `addrToU256`, `toU256`, `toNat`, `u256AddOk`; the word arguments and results at the host boundary. `REFUSE_WORD` goes (`lower.c:579-581`, `:718-739`, `:1330-1351`, `:1360-1367`) | 500 | the word rows of a new fixture `test/ir/words.lang`; the grid |
| U6b DONE | `u256Mul` (Q-S3-5, S2 carry (d)): the eval built-in, the Wasm lowering, `u256MulOk` on Wasm and the `SPEC.md` row. Grid parameters for words: `test/grid.awk` gives `U256` the values 0, 1, 2^64 - 1, 2^64, 2^128 and 2^256 - 1, and `Addr` the values 0x0, 0x01 and 0xff..ff (40 digits); `test/run-wasm.mjs` writes and reads words with BigInt | 250 | the grid target is 1211 cases, 0 mismatches (1013 + 198 from `test/ir/words.lang`: five two-argument `U256` entries at 6 x 6, one one-argument entry at 6, `addrEq` at 3 x 3, `addrToU256` at 3). If the design changes the fixture, it records the new target before the build |
| U7 DONE | The two `elim` diagnostics (Q-S3-4, S2 carry (b) and (c)): the reverse case (a motive on `Unit`, a `Sum` scrutinee, 2 cases) and an `elim` call that omits the scrutinee get the count text | 100 | two check refusal rows in `test/check/expect.txt` |
| U8 DONE | The S1 items (10) and (11) (Q-S3-6): the dead branches of the zk glue go; an independent oracle for bLSAG gives the test vectors that the zk rows compare | 80 | the zk and credential rows stay the same; the oracle rows |
| U9 DONE | The documents of the flag layout (Q-S3-11 (a), one pass after U8): `docs/host/README.md` (the `Nat` text at `:105`, the proof text at `:112`, the section "Lazy traps", the heap layout at `:151`), `docs/host/CAPABILITY.md:33`, `SPEC.md` (`:78` and `:169`), `probe/CAPABILITY.md:145`, `domain/README.md:36` and `formers/tcc-wasm.md:10` get the text of the S3 lowering; the comments with "trap tail" in `test/check/trap-up.lang`, `test/check/trap-bind.lang` and `test/r1/spine-trap.lang` get a check | 0 | the gate; `rg` for the flag layout text gives no line in these documents |

Each T-row of section 2 from T-1 to T-8 has exactly one unit: T-1, T-2
and T-3 in U3a, T-4 in U4, T-5 and T-6 in U5, T-7 in U3b, T-8 in U1.

U0 DONE (2026-11-29, S3 session 3). In both restrict files, `stepT`
tests `addrEq f t` first and `stepM` tests `u256Eq x 0u` first. Each
true branch gives `ok s`. The `u256AddOk` and `natAddOk` guards stay on
the other path only. The checker reports no open obligation for the two
files. The rows are `selfMax` (alice holds 2^256 - 1 and sends 1u to
alice) and `zeroLate` (a zero mint at now = 2^64 - 1) for `mirror` and
for `rules`, 4 rows in all; `rules` gets its own `sMax`. Each row gives
`ok` with the unchanged state. Before the fix, each row gave `refused 2`
(`s3/u0/U0-prefix-eval.txt`). Gate EXIT 0: restrict evals 74 (70 + 4),
differential 1013 cases with 0 mismatches (`s3/u0/U0-gate.log`). The
gate ran at 27 GiB free, below the floor, on a USER yes. No deviation.

U1 design (2026-11-29, S3 session 4). `langc scan MODULE.wasm` reads a
built module. The front end does not run. `src/target.h` declares
`target_scan`, and `src/scan.c` (in the Makefile `TARGET` list) defines
it. Exit 0: no trap opcode. Exit 1: one or more trap opcodes. Exit 2:
usage, IO or a decode error. The decoder walks the header and the
sections (id 0 to 11, each size in bounds). It counts the function
imports (section 2) for the function index. It decodes each body of
the code section: the local declarations, then each Wasm 1.0
instruction with its immediates (LEB128 u32, s32 and s64 with the
length and unused-bit limits, the block type 0x40 or one value type,
memarg, br_table, call_indirect with its 0x00 byte, the 0x00 byte of
`memory.size` and `memory.grow`, 4 or 8 bytes for an f32 or f64
constant). An opcode that is not in Wasm 1.0 (also 0xC0 to 0xC4 and the
0xFC prefix) is a decode error with its offset. The decoder never skips
an opcode. Each body must end with `end` at depth 0, exactly at its
size. The trap opcodes are `unreachable`, `call_indirect`,
`memory.grow`, the 8 integer `div` and `rem` opcodes and the 8
float-to-integer `trunc` opcodes. Loads and stores are not in the list
(the S3 units header above, Q-S3-8 (a)). The T-8 window: the 5
instructions before `i64.div_u` are `i64.const 1`, `local.get X`,
`local.get X`, `i64.eqz` and `select`, with the same X. Then the
divisor is X when X is not 0, else 1. The dividend (`local.get t + 1`
and `i64.const -1`, `wasm.c:184`) does not change the trap of
`i64.div_u`, so the window does not include it. The 5 are plain
instructions, so no branch target is in the window. The output: one
line for each site, `FUNC OFFSET OPNAME` (FUNC is the function index
with the imports, OFFSET is the file offset in hex), with `admitted` at
the end of a T-8 site. Then `count OPNAME N` for each opcode with
N > 0, `count i64.div_u-T8 N` for the admitted sites and
`count total N` (the trap sites, not the admitted sites).
`test/scan/expect.txt` has one line `FILE OPNAME N` for each count line
of each module (FILE is the module name without `.wasm`). The first run
gives the baseline, not a target. The gate row runs the scan in the
grid loop after the validate step. Exit 2 is a failure. Exit 0 and
exit 1 are reports in U1 to U4. After the loop, the gate compares the
count lines with `test/scan/expect.txt` and prints
`scan: N modules compared, T trap sites`.

U1 DONE (2026-11-29, S3 session 4). `src/scan.c`, `target_scan` in
`src/target.h`, the `scan` command in `src/main.c`, `src/scan.c` in the
Makefile `TARGET` list, the gate row and `test/scan/expect.txt` (42
lines). The baseline over the 13 modules: 121 trap sites,
`unreachable` 108 and `memory.grow` 13 (one in each allocator). The
scan admits 13 `i64.div_u` sites in the T-8 shape (`entries` 9, `spine`
2, `lazy` 2). No other trap opcode is in a module. For each module, the
site offsets are the same as the `wasm-objdump -d` offsets
(`s3/u1/U1-objdump-cross.txt`). Hand-made modules
(`s3/u1/U1-bad-modules.txt`): a bare `i64.div_u`, a window with two
different locals, a window with `i64.const 2` and an `i64.rem_u` are
reported, the T-8 window is admitted, exit 1. Opcode 0xC2, the 0xFC
prefix, a cut module, a missing file and two arguments each give
exit 2. Gate EXIT 0 (`s3/u1/U1-gate.log`): restrict evals 74, wasm 13
modules valid, differential 1013 cases with 0 mismatches, scan 13
modules compared with 121 trap sites. No deviation from the design.

U2 design (S3 s5, 2026-11-29). `eval_op` sends a full `flagIf` (three
arguments) to the new `eval_flag_if`: it evaluates the flag, then only
the branch that the flag selects. An open flag evaluates both branches
into the stuck operation, so quote and conv get the same terms as
before. `VAL_TRAP`, `SCRUT_TRAP` and `CORE_TRAP` go with each switch
arm, the `trap` text of the value printer, `val_trap`, `trap_arg`,
`point_trap` and the trap out-parameter of `closed_list`. The
`VAL_TRAP` arm of `print_result` (`src/front/check.c`), the two
`CORE_TRAP` arms of the obligation walk and the `VAL_TRAP` arm of
`lower_value` (`src/front/lower.c`) go because the kinds go. `overflow`
gives a stuck operation (Q-S3-9, S3 s6): `val_op` with `VAL_STUCK`, the
operation and its arguments, the form that an open term has. The first
form gave `internal` (NULL), as a curve invariant failure does (S2 U3
deviation (2)), and the gate was RED on `test/r1/types.lang`: the event
`Counted` holds the closed term `natAdd 18446744073709551615 1` in a
type, and the checker evaluates a type before `check_traps` runs. The
result was `INTERNAL`, and the 6 obligation lines of the file were
lost. With the stuck operation the type check continues, and
`check_traps` refuses the obligation with `REFUSE_TRAP`. The rows of
`test/r1/expect.txt` stay the same. Line 4 of the same fixture changes
(Q-S3-10): `erased` had `refl` between `natAdd 18446744073709551615 1`
and `natMul 18446744073709551615 2`. In S2 each side was the trap
value, so `refl` passed. As stuck operations the two sides are
different terms (`TYPE_REFL`). Each side now has the form
`(fun (n : Nat) => 0) (...)`, as lines 2 and 3 have: the two sides
normalize to 0, and the two operations stay in the original core
term, where the obligation walk finds them. New eval rows, with
no new definition, so the Wasm modules and the scan baseline do not
change: `entries dbl 9223372036854775807 => 18446744073709551614` (the
selected branch) and `entries dbl 9223372036854775808 => 0` (the
dropped branch holds the overflow of `natAdd`). Output before the
change: `bylaw-lang-work/s3/u2/U2-before-eval.txt`.

U2 DONE (2026-11-29, S3 session 6). `eval_flag_if` evaluates the flag,
then only the selected branch. `VAL_TRAP`, `SCRUT_TRAP` and `CORE_TRAP`
are gone, with 3 arms in `src/front/check.c` (the `VAL_TRAP` arm of
`print_result` and the two `CORE_TRAP` arms of the obligation walk) and
1 arm in `src/front/lower.c` (`lower_value`). `overflow` gives a stuck
operation (Q-S3-9) at its 4 call sites: `natAdd`, `natMul`, the `U256`
operation table and `toNat`. Line 4 of `test/r1/types.lang` has the
Q-S3-10 form; `test/r1/expect.txt` did not change. The two new eval
rows: `entries dbl 9223372036854775807 => 18446744073709551614` and
`entries dbl 9223372036854775808 => 0`. Gate: 0 failures; examples 10,
parse refusals 9, check refusals 59, evals 41, obligations 9 files,
restrict 10, restrict evals 74, ir 10 lowered, wasm 13 modules valid,
differential 1013 cases with 0 mismatches, scan 13 modules compared
with 121 trap sites (the scan baseline did not change). Deviations from
the design: the two rulings Q-S3-9 and Q-S3-10.

U3a design (S3 s7, 2026-11-29). Design only: this session changed no
code. A lowered value is one word. `Operand` keeps `w` only, and `Slot`
is one local. A heap block is word 0 = the tag, then the word of field
K at 1 + K (before: the word at 1 + 2K and its flag at 2 + 2K). A chain
cell is `[1, word, rest]` (before: `[1, word, flag, rest, 0]`), so
`chain_end` reads the next cell at word 2. `ex_or`, `trap_value`,
`guard` and `unfold_stop` go. Each `guard` call (13 sites) becomes the
`splice` of its inner block. A constant flag 0 gives that form today,
so each `Buf` keeps its parent and the memo scopes stay the same. The
`end` local of a walk goes: the WHILE condition starts at 1, and only a
node without a recursive field sets it to 0. `tail_init` gives nil. An
arm of `fam_switch` that is not reached is empty. `nat_bin` loses its
carry parameter: `natAdd` and `natMul` are plain `IR_OP_ADD` and
`IR_OP_MUL` (T-1; rule R1 proved the fit). `IR_OP_ADD_CARRY` and
`IR_OP_MUL_CARRY` stay for `nat_fit` only (`natAddOk`, `natMulOk`).
`IR_OP_OR` goes from `src/ir.h`, from `op_word` and from `emit_op`,
with `OP_I64_OR`: only flags used it (T-2). `IR_STMT_TRAP` goes from
`src/ir.h`, from `stmt_print`, from `emit_stmt` (`src/wasm.c:269`) and
from `lower_entry`, which ends in `RETURN` of the result word (T-3).
`proof_op` and `transport` still lower each proof argument, so the set
of lowered values and each refusal stay the same; the result of
`proof_op` is the constant 0. The open point of `src/wasm.c:184`: it is
the `IR_OP_MUL_CARRY` case of `emit_op`. Today `nat_bin` (`natMul`) and
`nat_fit` (`natMulOk`) use it. After U3a only `natMulOk` uses it, and
T-8 stays for that test. Expected scan change: `unreachable` goes down
by 1 for each entry whose result flag is not a constant today (the
`IR_STMT_TRAP` of `lower_entry`; a constant flag 0 gives no trap
statement). `i64.div_u-T8` goes down by the number of `natMul` sites
(`entries`, `spine`, `lazy`). `memory.grow` stays 1 for each module.
The `unreachable` of each `emit_switch` (`src/wasm.c:237`), of the
function end (`:315`), of the allocator and of the `Flag` argument
test stay (U3b, U4, U5). No count goes up. The site list for the apply
script: `bylaw-lang-work/s3/u3a/U3a-sites.md`. Not settled: the
documents that describe the flag layout (`docs/host/README.md:105` and
`:120`, `SPEC.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`,
`domain/README.md`, `formers/tcc-wasm.md`) and `test/grid.awk`.

U3a DONE (2026-11-30, S3 session 8). The apply script
`bylaw-lang-work/s3/u3a/u3a_apply.py` changed `src/front/lower.c` (172
lines out, 96 lines in), `src/ir.h` (10 out, 6 in) and `src/wasm.c` (5
out). Gate: EXIT 0, 0 failures; examples 10, parse refusals 9, check
refusals 59, evals 41, obligations 9 files, restrict 10, restrict evals
74, ir 10 lowered, wasm 13 modules valid, differential 1013 cases with
0 mismatches, scan 13 modules with 95 trap sites (before: 121). The
scan delta is in `bylaw-lang-work/s3/u3a/U3a-scan-delta.txt`.
`unreachable` goes down by 26: `algebra` 3 to 2, `entries` 22 to 14,
`formers` 8 to 7, `functions` 7 to 6, `spine` 42 to 32, `lazy` 3 to 2,
`proof-trap` 9 to 5. `i64.div_u-T8` goes down by 6: `entries` 9 to 5,
`spine` 2 to 1, `lazy` 2 to 1; each count that stays is a `natMulOk`
test. `memory.grow` stays 1 for each module. No count goes up, and
`test/scan/expect.txt` has the new counts. Rulings of the apply: (1)
`two_arms` loses its `res` parameter, because `check-clang` refuses a
parameter with no use; (2) `atoms` becomes `atom_to`, with one word;
(3) `unfold_step` loses the `stop`, `stop_some`, `push` and `tag`
blocks, and `unfold_push` writes into the `some` block; (4) in
`list_bind`, the `guard` on the inner walk goes with its empty block.
Q-S3-11, RULED (a) by the USER on 2026-11-30: the documents that
describe the flag layout change in one step at the S3 close (row U9),
not in U3a. The comment of `test/grid.awk:4` stays: `ADD_CARRY` and
`MUL_CARRY` are still the fit tests of `natAddOk` and `natMulOk`.

U3b DONE (2026-11-30, S3 session 9). The apply script
`bylaw-lang-work/s3/u3b/u3b_apply.py` changed `src/wasm.c` (382 to 386
lines) and one comment of `src/ir.h` (:64). The IR form did not change.
T-7 has two sites. (1) The function end: `lower_entry` ends each body
with `RETURN` at the top level, and the stack is polymorphic after
`return`, so `part_entry` emits `end` with no filler. (2) The switch:
the trap block is gone. `br_table` has the labels 0 to n - 2 and the
default label n - 1, and the 64-bit clamp gives n - 1 for each value of
n - 1 or more. Thus a value above `arm_count - 1` runs the last arm,
and no value traps. A switch with no arm emits no code. No block needs
a result type: each arm sets its locals, and the last `RETURN` gives
the value.
T-6: the PLAN text says that a tag from inside the module is in range
by construction. The clamp makes the statement total for each other
value, and the differential row (1013 cases, 0 mismatches) shows no
change of a result. The decode of an argument from the host (T-5, row
U5) comes before each switch and stays in U5.
Scan: 95 to 27 trap sites. `unreachable` is now 1 for each module (the
allocator trap, T-4, row U4), and 2 for `entries` (the allocator trap
and one `Flag` argument test, T-5, row U5). `u3b_build.py` reads the 5
bytes before each `unreachable`: 13 allocator traps, 1 `Flag` test and
0 fillers. `memory.grow` (1 for each module) and `i64.div_u-T8`
(`entries` 5, `spine` 1, `lazy` 1) did not change, and no count went
up. `test/scan/expect.txt` has the new counts; the table is
`bylaw-lang-work/s3/u3b/U3b-scan-delta.txt`.
Gate (`bylaw-lang-work/s3/u3b/u3b-gate.sh`): EXIT 0, 0 failures;
examples 10, parse refusals 9, check refusals 59, evals 41, obligations
9 files, restrict 10, restrict evals 74, ir 10 lowered, wasm 13 modules
valid, differential 1013 cases with 0 mismatches, scan 13 modules with
27 trap sites.
For row U9: `docs/host/README.md:152` ("A tag out of range traps") is
not correct after U3b. It changes with the other host documents at the
S3 close (Q-S3-11 (a)). No new ruling was necessary in U3b.

U4 part a DONE (2026-11-30, S3 session 10; the design, no code change).
The IR census of the 13 gate modules (`bylaw-lang-work/s3/u4/ir/`)
shows that only `spine` (77 ALLOC) and `lazy` (2 ALLOC) allocate. Each
list walk (fold, map, filter, bind; `lower.c:849`, one site) is a WHILE
with the fuel 2^63 that allocates one cons block (24 bytes) for each
run. A `natLe` bound on the argument does not bound a walk, so a pure
interval pass refuses all 10 entries of `test/ir/spine.lang`.
`REFUSE_LOWER` has 0 sites before U4.
Q-S3-12, RULED (a) by the USER on 2026-11-30: heap-relative fuel. A
new IR expression `cells` (the heap bytes in use divided by 24)
replaces the fuel 2^63. No list is longer, because each entry sets the
heap to 0, parameters are scalars and the module has no data section;
the results stay the same. The pass bounds `cells` from the heap bound
at that statement. An entry with a walk inside a loop (`bindUp`,
`bindSkip`: the bound grows geometrically) refuses with `REFUSE_LOWER`
and moves to a refusal fixture; `bind` on a run-time list is a
HOST-LIMIT until S4. The options not taken: (b) (a) and length
threading in the lowering, (c) the pure interval pass, (d) Q-S3-8 (b).
The design (D1 to D13) and the site list are in
`bylaw-lang-work/s3/u4/U4-sites.md`. The model
`bylaw-lang-work/s3/u4/u4_model.py` (7 hand controls) gives these heap
bounds with `natLe n 8`: `lazy` 216 bytes, the 8 spine entries that
stay 392 to 4224 bytes, each other entry 0. Part b applies the design.

U4 DONE (2026-11-30, S3 session 11; T-4 with the rulings Q-S3-8 (a) and
Q-S3-12 (a)). The allocation bound pass is in the new files
`src/bound.c` and `src/bound.h`. `ir_heap_bound` walks the IR of an
entry one time and gives a constant upper bound of the heap bytes of one
call. `lower_entry` calls it and puts the result in the new field
`IrFunc.heap_bytes`. An entry with no bound refuses with `REFUSE_LOWER`
("the heap of a call has no constant bound" and the reason) in `langc
ir` and in `langc build`. The reasons are: a list walk is in a loop; a
loop that allocates has no constant count (the hint is "add a natLe
bound"); the bound is larger than the heap limit (`IR_HEAP_LIMIT`, 1
GiB).
The new IR expression `cells` (`IR_EXPR_CELLS`, the heap bytes in use
divided by 24) is the fuel of a list walk, and `SPINE_FUEL` is gone. In
Wasm it is `global.get 0`, a shift right by 3, a multiplication by
2863311531 and a shift right by 33, with no `i64.div_u`. The allocator
only adds to the heap pointer: it has no test, no `memory.grow` and no
`unreachable`. The memory has minimum = maximum = the pages for the
largest `heap_bytes` of the module. `WASM_MAX_PAGES` and the 4 opcode
names with no use are gone from `src/wasm.c`.
Differences from the design of part a. D1: the result type is the enum
`IrHeapBound` (OK, NONE, OOM), not an `int`, because out of memory is
not a refusal. D7: the reasons have a rank (walk, count, limit) and the
pass reports the reason of the highest rank, because a walk in a loop
also makes the count of its inner loop unknown. D8: the limit is a
parameter of the pass, and the lowering gives `IR_HEAP_LIMIT`. The pass
has no depth guard for its recursion (`src/wasm.c` keeps
`WASM_DEPTH_MAX`): this is a point for the review at the S3 close.
Fixtures. The 8 entries of `test/ir/spine.lang` and the entry of
`test/ir/lazy.lang` have the form `flagIf (natLe n 8) (BODY) 0`.
`bindUp` and `bindSkip` are in the new file `test/ir/bind-walk.lang`:
they refuse (a list walk is in a loop), and their `langc eval` rows
stay. The new file `test/ir/unbounded.lang` has a loop that allocates
with a count from a bare argument. `test/gate.sh` has the 2
`REFUSE_LOWER` rows and, for each module, the check that `wasm-objdump
-x` shows the same minimum and maximum.
Gate (`make check-clang`, then `sh test/gate.sh`): EXIT 0, `gate: 0
failures`. The count lines: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 59 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
74 checked`; `ir: 10 lowered`; `wasm: 13 modules valid`; `differential:
1001 cases, 0 mismatches`; `scan: 13 modules compared, 1 trap sites`.
Before U4 the differential had 1013 cases and the scan had 27 trap
sites. `test/scan/expect.txt` has 17 rows (before: 42): no `memory.grow`
row, `unreachable` only in `entries` (1, the `Flag` test of U5), and
`i64.div_u-T8` as before (entries 5, spine 1, lazy 1).
The hypotheses of part a. D4 (the `natLe` fact): proven on the IR of the
fixtures (`l2 := le(l0, 8)`, then the whole old body in the true block
of `if l2`); the 9 entries get a bound, and `spine` and `lazy` get 1
page each. D7 (a walk in a loop): proven, `bindUp` and `bindSkip` refuse
(`bindSkip` also alone, in a scratch file). D9 (a memory of 0 pages):
valid for `wasm-validate` and for node; the 10 examples and `proof-trap`
have 0 pages. D13 (K = 8): the results for n from 0 to 8 are the old
results, and n = 9 gives 0. Page rounding: scratch entries with the
`natLe` bounds 1365, 1366 and 3000 on the body of `unbounded` get 1, 2
and 3 pages (the hand bound is 8 + 48 * K bytes) and give the correct
results at n = K.
Limits. `langc ir` does not print `heap_bytes` (the `func` line stays as
it is for `test/grid.awk`), so the byte bounds of the model of part a
have no direct check; the page counts agree with them. The gate sees
only the first refusal of `test/ir/bind-walk.lang` (`bindUp`). The
allocator has no test: the pass is the proof that each block fits. If a
bound were too small, a store after the end of the memory would trap;
the opcode scan does not count such a trap. `bind` on a run-time list
stays a HOST-LIMIT until S4 (Q-S3-12 (a)).
For row U9 (Q-S3-11 (a)): `docs/host/README.md` :144-146 (the allocator
text) is stale after U4. No new ruling was necessary in part b.

Q-S3-13, RULED by the USER on 2026-11-30 (two questions, each time the
recommended answer): the typed refusal at the Wasm boundary has the form
of two results. Each exported entry has the result type `(result i64
i64)`. The first result is the status and the second result is the
value. Status 0 is `ok`: the value is the result of the entry. Status 1
is `refused`: the value is the code. The code of a bad argument is the
1-based position of the first bad argument. Status 2 stays free for
`Underfunded need` (S4). This rules the `Refused code` part of the
reading "The entry result is a sum" (near the T rows) for the Wasm
boundary. A host needs the multi-value feature of Wasm 2.0. The probe
before the ruling had a control (a module with one result): wabt 1.0.39
validates a two-result module, node v23.10.0 gives an array of two
BigInt values, and `langc scan` exits 0.

U5 DONE (2026-11-30, S3 session 12; T-5 and the host part of T-6 with
the ruling Q-S3-13). The apply script
`bylaw-lang-work/s3/u5/u5_apply.py` made 12 literal edits in 3 files and
one new fixture. `src/wasm.c`: `part_types` gives each entry type two
`i64` results. `IR_STMT_RETURN` emits `i64.const 0` (`WASM_OK`), the
value and `return`. For a `Flag` parameter K (0-based) with a value
larger than 1, `flag_guard` emits `i64.const 1` (`WASM_REFUSED`),
`i64.const K + 1` and `return` in place of `unreachable`. The guards run
in parameter sequence before the body, so the first bad argument gives
the code. `OP_UNREACHABLE` goes from the opcode enum.
`test/run-wasm.mjs` reads the two results: status 0 prints the value
(the text of each old case does not change), status 1 prints `refused
CODE`, and an unknown status is an error. `trap` stays as the text of a
`WebAssembly.RuntimeError`, so a trap shows as a mismatch.
`test/gate.sh`: the scan of each module is in refuse mode (only exit 0
passes; before U5 exit 1 was a report). The `pick 2 4 9` row is now a
loop of 13 decode rows with the new count line `decode: 13 rows
checked`: 3 rows on `entries` and 10 rows on the new fixture
`test/ir/decode.lang` (`mix (flag, nat, flag)` and `late (nat, flag,
flag)`). The rows have the codes 1, 2 and 3, the value 2^64 - 1, two bad
arguments in one call (the first position gives the code) and 4 control
rows that give a number. The gate does the check, the build,
`wasm-validate` and the scan of `decode.lang` before the rows.
`test/scan/expect.txt` (by `u5_expect.py`) has 16 rows: the row `entries
unreachable 1` goes and `entries total` is 0. The three `i64.div_u-T8`
rows stay (entries 5, spine 1, lazy 1).
T-6: no edit was necessary. The clamp of U3b makes each `br_table`
total, and no tag comes from the host: the scalar kinds of `src/ir.h`
are `IR_SCALAR_NAT` and `IR_SCALAR_FLAG` only, so each parameter is a
`Nat` (each `i64` is a value) or a `Flag`. The total decode of a new
argument type is work for the unit that brings the type to the boundary
(U6a for `U256` and `Addr`).
Gate (`bylaw-lang-work/s3/u5/U5-gate.log`): EXIT 0, `gate: 0 failures`,
and `make check-clang` passes. `differential: 1001 cases, 0 mismatches`
(no change: `langc eval` refuses a bad `Flag` with `EVAL_ARGS`, so the
grid has no bad argument). `scan: 13 modules compared, 0 trap sites`
(before U5: 1). `decode: 13 rows checked` (new). Each other count line
is as in U4. The diff of the tracked files grew by 46 insertions and 11
deletions, and the new fixture has 6 lines (row: 150 lines).
Deviations: (1) `s3/u5/u5_build.py` is a new small script, not a copy of
`u4_build.py`. It runs `make build`, then the build, `wasm-validate` and
the scan of the 13 gate modules and of `decode.lang`, and 6 decode rows.
The `extra` checks of U4 (the memory pages, the node instantiate, the 5
refusals, the 3 `big` entries) did not run again after U5. (2) The gate
ran in the same foreground call as the apply. (3) The row cites
`gate.sh:268-270`; the lines were `:310-312` before U5.
NOT proven: no host other than node ran a two-result entry. No mutant of
`flag_guard` ran: the rows `refused 2` and `refused 3` are the only
check of the code K + 1. The unknown-status error of `test/run-wasm.mjs`
has no row. The `extra` checks of U4 did not run on the new ABI.
Open point for S4: a rule code `refused n` of a program can be equal to
a position code of the decode. The S4 design must keep them apart (for
example with a different status). Status 2 is free for `Underfunded
need`.
For row U9 (Q-S3-11 (a)): `docs/host/README.md` :103 (one `i64` result),
:149 (an entry traps on a bad `Flag`) and the table of the gate lines at
:172 (the counts, the scan line, the new `decode:` line) are stale after
U5. `probe/CAPABILITY.md` names the runner or WebAssembly: examine it at
the S3 close. Row U6b computes the grid target 1211 from 1013 cases; the
count is 1001 after U4, so the U6b design must compute the target again.

U6a design (2026-11-30, S3 session 13; words on Wasm, Q-S3-2 and Q-S3-14).

Session 13 (2026-11-30) made the design of row U6a. It changed no code
file and ran no gate (disk free was below the floor; the USER permitted
read-only work). The full design is in
`bylaw-lang-work/s3/u6a/U6a-design.md` and the sites are in
`U6a-sites.md` of the same folder. Each point is a hypothesis until its
apply part checks it.

- Q-S3-14, USER 2026-11-30, "Limbs in, pointer out (Recommended)": a
  word argument is four i64 parameters, limb 0 (the least significant)
  first, and the entry makes the heap block; a word result is (status,
  pointer), and the host reads four little-endian i64 limbs at the
  pointer in the exported memory before the next call. Options not
  taken: a checked pointer argument; five results. Probe with a control
  before the ruling (wabt 1.0.39, node v23.10.0): each form gave 36 of
  36 correct sums.
- IR: a word value is the address of a block of four words, limb 0
  first, no tag. No new IR kind and no new `IrOp`: ALLOC with 4 fields,
  LOAD, ADD, ADD_CARRY, SUB, MUL, EQ. Heap words: a literal 4, `toU256`
  4, `u256Add` 4, `u256Sub` 4; `u256Le`, `u256Eq`, `addrEq`,
  `addrToU256`, `toNat` and `u256AddOk` 0.
- R1: the checker closes "u256Add" and "toNat" (check.c :2525,
  :2447-2451). The lowering has no test and no trap opcode: the sum
  wraps and `toNat` takes limb 0.
- T-5: each four-limb tuple is a `U256`. An `Addr` argument above 2^160
  - 1 gives (1, POSITION): the position of the argument in the entry,
  not the index of a Wasm parameter.
- `IrScalar` gets `IR_SCALAR_U256` and `IR_SCALAR_ADDR`; the `func` line
  prints `u256` and `addr`; `test/grid.awk` skips such an entry in U6a;
  each module exports `memory`.
- Parts: b = words in an entry (the IR comment, `lower.c`, the fixture
  `test/ir/words.lang` with Nat and Flag entries; the 13 old modules
  stay byte-identical); c = the host boundary (entry kinds, `wasm.c`,
  the runner, the grid skip, word rows, T-5 rows); d = the
  `word_refused` cleanup and the note "U6a DONE".
- Targets: part b = 1001 + the grid count of the fixture dump, recorded
  before the gate. Row U6b: its 1211 is stale (it came from 1013); the
  new target is 1001 + the part b count + 198.
- Open: O1 which row owns the G1, hash, EC and ZK cases that keep
  `word_refused`; O2 the text of a word in `langc eval` and in the
  runner; O3 each gate row or example that expects `REFUSE_WORD` today
  and lowers after part b.
- For row U9: docs/host/README.md and SPEC.md O8 need the ABI of
  Q-S3-14, the `memory` export and the life of a result pointer.

U6a part b DONE (2026-11-30, S3 session 15; words in an entry).

- Code: `src/front/lower.c` lowers the U6a word operations in
  `lower_stuck` with the helper `word_op` (with `word_block`,
  `word_lit`, `word_limb`, `word_chain` and `word_eq_at`). A word value
  is the address of a block of four IR words with no tag word (D1; the
  comment of `src/ir.h`). The literal (`VAL_WORD`) is an ALLOC of four
  CONST. `u256MulOk` and the G1, hash, EC and ZK cases keep
  `word_refused`. No edit of `src/wasm.c`, `src/bound.c`, `Entry`,
  `IrScalar`, the runner or the grid.
- H4 corrected (session 14): `lower_canon` gets an operation with too
  few arguments (a function value). Its U6a cases give `closure(l)`, as
  the Nat cases do. Only `lower_stuck` lowers a word operation. The
  design file has the correction (section 2 and H4 of section 8).
- H1, H2 and H6 are true (session 14): `u256_sub` truncates at 0;
  `alloc_block` counts 4 words for a word block; the fixture closes.
- The fixture `test/ir/words.lang` (6 entries, Nat or Flag at the
  boundary) is in the wasm, scan and differential loop of
  `test/gate.sh`. `test/scan/expect.txt` has the new row
  `words total 0`.
- Controls: the 13 old modules are byte-identical after the apply. The
  target 1405 (1001 + the grid count 404) was recorded before the gate.
- Gate GREEN: `wasm: 14 modules valid`, `scan: 14 modules compared, 0
  trap sites`, `differential: 1405 cases, 0 mismatches`. Each other
  count line is as in session 12. check-clang passes.
- Row U6b target: 1405 + 198 = 1603 if part c adds no grid case (HYP).
- For row U9: part b makes no host document site stale.
- Next: part c (the host boundary, design sections 4 to 6).

U6a part c DONE (2026-12-01, S3 session 17; words at the host boundary).

- Code: `Entry` has the kinds `EntryKind` (Nat, Flag, U256, Addr) in
  `param_kind` and `result_kind` (`src/front/check.h`). `entry_of` uses
  the helper `entry_kind`. `langc eval` reads a U256 argument as the
  literal text (digits and `u`, or `0x`, 1 to 64 hex digits and `u`)
  and an Addr argument as `0x` and 40 hex digits (`word_arg`, c1). A
  word result prints as its normal form (`print_normal`).
- `IrScalar` has `IR_SCALAR_U256` and `IR_SCALAR_ADDR` (`langc ir`
  prints `u256` and `addr`). `src/bound.c` adds 32 heap bytes for each
  word parameter (`param_bytes`, D6).
- `src/wasm.c` (Q-S3-14): a word parameter is four i64 limbs, limb 0
  first. In an entry with a word parameter, the IR locals come after
  the Wasm parameters (the field `base` of `Sink`; `op2` adds it to each
  local index). The prologue does the T-5 guards on the Wasm parameters
  (Flag above 1; Addr with limb 3 above 0 or limb 2 above 2^32 - 1;
  each gives (1, K + 1)). Then it copies each parameter to its IR local
  (a word goes to a new block of four limbs). A word result is the
  pointer to its block. Each module exports its memory as `memory` (D7).
- `test/run-wasm.mjs` (c2): an argument with a final `u` or the prefix
  `0x` gives four limbs. `NAME@u256` and `NAME@addr` read the result
  block in the exported memory. `test/grid.awk` skips an entry with a
  `u256` or `addr` scalar.
- The fixture `test/ir/words.lang` has 8 new entries (wAdd, wSub, wLe,
  wEq, wNat, aEq, aU, wMix). `test/gate.sh` has the new `words` rows: 19
  rows compare `langc eval` and the Wasm result with a literal, and 7
  rows are T-5 for a word entry (Wasm only).
- H7 is 0: no def of an old gate file has a U256 or Addr type, so the
  set of entries of each old file does not change.
- Controls: the HYP of session 15 (an old module stays byte-identical)
  is false, because the memory export (D7) changes the export section
  of each module. The control is the `langc ir` dump: the 13 old
  modules are byte-identical, and the old 6 entries of `words.lang` are
  a byte-identical prefix of its new dump. The grid count of
  `words.lang` stays 404. The target `words: 26 rows checked` was
  recorded before the gate.
- Gate GREEN: each of the 13 old count lines is as in session 15
  (`differential: 1405 cases, 0 mismatches`, `wasm: 14 modules valid`,
  `scan: 14 modules compared, 0 trap sites`). New line `words: 26 rows
  checked`. check-clang passes.
- Row U6b target: 1405 + 198 = 1603 (part c adds no grid case).
- For row U9 (Q-S3-11: no host document edit now), the stale sites:
  `docs/host/README.md:100-103` (the entry types; "each parameter and
  the result is an `i64`"; no memory export) and `docs/PLAN.md:924`
  (the runner reads the two results; now also `@u256` and `@addr`).
- Next: part d (the text and the cases of `word_refused`, O1; the scan
  baseline; the header comment of `test/ir/words.lang`, which says that
  the grid covers each entry; the note "U6a DONE").

U6a DONE (2026-12-01, S3 session 18; part d closes the unit).

- Code: `word_refused` (`src/front/lower.c`) keeps its two groups of
  cases (`lower_canon` and `lower_stuck`): `u256MulOk` (row U6b) and
  the G1, hash, EC and zk operations. Its text now names these
  operations ("a u256MulOk, G1, hash, EC or zk operation has no Wasm
  lowering yet"); the old text said that words have no Wasm lowering.
  The row text "`REFUSE_WORD` goes" is true for the word operations of
  U6a only: the code stays for the cases above.
- O1: no S3 row owns the G1, hash, EC and zk cases. The slice table
  gives the credentials on Wasm to S6; no row names `hash` on Wasm.
  This stays open for the USER (the U6b design asks it).
- The scan baseline (`test/scan/expect.txt`) does not change: its row
  `words total 0` came in part b.
- The header comment of `test/ir/words.lang` now says that the grid
  covers the 6 entries of part b; the 8 entries of part c have word
  parameters or results, and the grid skips them (lines 10-11).
- Controls: the `langc ir` dumps of the 14 modules are byte-identical
  (the edits change a refusal text and two comment lines). A probe with
  `u256MulOk` on run-time values refuses with `REFUSE_WORD` and the new
  text (before the apply: the old text). Gate GREEN: each of the 14
  count lines is as in session 17. check-clang passes.
- For row U9 (Q-S3-11: no host document edit now), the stale sites:
  `docs/host/README.md:100-103` and `docs/PLAN.md:924` (part c);
  `SPEC.md:131` (`u256AddOk` and `u256MulOk` refuse with `REFUSE_WORD`
  until S3) and `SPEC.md:184` (lowering refuses each run-time word).
- Next: row U6b (`u256Mul`). Target 1405 + 198 = 1603 (the row value
  1211 is stale); the U6b design computes it again from the dump.

U6b part a (2026-12-01, S3 session 20; part b closes the unit).

- Code: `u256Mul : U256 -> U256 -> U256` in check (a row; the
  obligation of `u256Add` with `u256_mul`, the guard `u256MulOk` on the
  same operands and `OBL_HINT_U256_MUL`) and in eval (`overflow` past
  2^256 - 1, as `u256Add`). The new IR op `IR_OP_MUL_HIGH` (`src/ir.h`)
  is the high word of the 128-bit product. `src/wasm.c` lowers it from
  32-bit halves with `i64.shr_u`, `i64.mul`, `i64.sub` and `i64.add`
  only (no trap opcode, no new opcode, no new local). `word_mul`
  (`src/front/lower.c`) adds the limb products with a carry count for
  each limb: `u256Mul` gives the product modulo 2^256, and `u256MulOk`
  gives EQ of the overflow count and 0. `word_refused` keeps the G1,
  hash, EC and zk cases with the text "a G1, hash, EC or zk operation
  has no Wasm lowering until S6".
- Q-S3-15 (a), USER 2026-12-01: S6 owns the Wasm lowering of `hash`,
  the G1 operations, `ecAdd`, `ecMul` and the four zk operations, with
  the credentials on Wasm (the S6 row of the slice table). O1 closes.
- Fixture and gate: `wMul` and `wMulOk` at the end of
  `test/ir/words.lang`; 7 rows at the end of the first words list of
  `test/gate.sh` (eval and node): the carry out of limb 3, a product
  that fits, the largest product that fits ((2^128 - 1)(2^128 + 1)),
  MUL_CARRY of limbs 3 and 0, and the term of limbs 1 and 3.
- Controls: the 13 other `langc ir` dumps are byte-identical, and the
  old words dump is a prefix of the new one. P1: an unguarded `u256Mul`
  refuses at check with `OBL_HINT_U256_MUL`. P3: `hash` on run-time
  words refuses with `REFUSE_WORD` and the new text (before the apply:
  the old text). check-clang passes. Gate GREEN: the count lines of
  session 18, with `words: 33 rows checked`.
- test/scan/expect.txt: the line `words i64.div_u-T8 8` before
  `words total 0`. These are the guarded `i64.div_u` sites of
  MUL_CARRY (4 for each `u256MulOk`: wMul and wMulOk); the trap sites
  stay 0. The U6b design (e) said that the file does not change: wrong.
- P2: `langc eval` of the unguarded `u256Mul` refuses at check, before
  eval (TRAPS 39); the eval control is the guarded rows of `wMul`.
- For row U9 (Q-S3-11: no host document edit now): a new `SPEC.md`
  row after :125 ("`u256Mul` | `U256 -> U256 -> U256` | The product.
  Trap in restrict-lang past 2^256 - 1; `u256MulOk a b` discharges
  it."); `SPEC.md:131` (both now lower on Wasm); `SPEC.md:184`.
- Next: part b, the grid for words. Target 1405 + 246 = 1651.

U6b DONE (2026-12-01, S3 session 21: part b, the grid for words).

- test/grid.awk: the skip of the word entries goes. A `u256` parameter
  takes 0u, 1u, (2^64 - 1)u, (2^64)u, (2^128)u and (2^256 - 1)u, and an
  `addr` parameter the 40-digit text of 0, 1 and 2^160 - 1 (the table
  `vals` in BEGIN). An entry with a `u256` or `addr` result prints
  `NAME@u256` or `NAME@addr`; test/run-wasm.mjs reads the result block.
- test/gate.sh: the grid loop gives `langc eval` the name without
  `@KIND` (`name=${call%% *}`, then `${name%@*} ${call#"$name"}`; the
  second part is empty for an entry with no parameter). The comments of
  test/grid.awk (the `func` rule), test/ir/words.lang :3 and :10-11 and
  the `words` rows of test/gate.sh change; the rows stay (they test
  values off the grid). The comment of test/grid.awk :4 stays (Q-S3-11).
- Controls: no C code changes, and the 14 `langc ir` dumps are
  byte-identical. The old grid gives 1405 cases on the old dumps (the
  control), and the new grid gives 1651 on the new dumps before the
  gate: 1405 + 246 (wAdd, wSub, wLe, wEq, wMul and wMulOk at 6 x 6, wNat
  6, aEq 3 x 3, aU 3, wMix 2 x 3 x 2). The cases of test/ir/words.lang
  have 111 `@u256` lines and 12 `@addr` lines. check-clang passes. Gate
  GREEN: `differential: 1651 cases, 0 mismatches`, the other count lines
  of part a.
- The target in the U6b row (1211 = 1013 + 198) is stale: the U6b design
  (c) gives 1651.
- For row U9 (Q-S3-11: no host document edit now), the list of design
  (d): a new `SPEC.md` row after :125 for `u256Mul` (its text is in the
  note "U6b part a"); `SPEC.md:131` (`u256Mul` and `u256MulOk` now lower
  on Wasm); `SPEC.md:184`. An rg of the host documents for `1405` and
  `grid.awk`: `docs/host/README.md:18`, `docs/host/README.md:172`,
  `docs/host/CAPABILITY.md:45`.
- Next: row U7, the two `elim` diagnostics.

U7 DONE (2026-12-01, S3 session 22: the two `elim` diagnostics).

- src/front/check.c: `try_check` (a check that leaves no diagnostic on a
  failure, as `try_infer`) and `elim_count` (the count text, with `1
  case` for a motive on Unit) come before `rule_elim`. (b) The reverse
  case: when the motive is on Unit, the argument after the case does not
  check as a Unit and the next argument is a Sum, the count text gives
  `found 2`. (c) With too few arguments, a last argument that does not
  check against the motive domain but checks as the case at its position
  shows that the call omits the scrutinee: the count text ends in `found
  2 and no scrutinee`. Otherwise the S2 U6 R2 order stays (the type text
  of the scrutinee first). Each new path fires only where the old code
  refused with `TYPE_MISMATCH`.
- test/check: `elim-reverse.lang` and `elim-no-scrutinee.lang`, two
  `TYPE_MISMATCH` rows in `expect.txt` (check refusals 59 to 61). Both
  files refused before U7 with the same code and the type text, so
  test/gate.sh pins the count text of each (two text pins after the
  `elim-motive-dom.lang` pin).
- Controls: the 14 `langc ir` dumps are byte-identical. Probes
  (s3/u7/U7-probe-pre.txt and U7-probe-post.txt): c0 (Sum, two cases, a
  scrutinee) and c1 (a motive on Unit with a function result and an
  extra argument) check before and after; p3 (a motive on Unit, one
  case, no scrutinee) keeps `TYPE_ARITY` (the min arity of `elim` is 3);
  the texts of elim-case-count, elim-case-type and elim-motive-dom do
  not change. check-clang passes. Gate GREEN: `check refusals: 61
  checked`, the other count lines of U6b.
- No USER choice: the tail ` and no scrutinee` and the singular `1 case`
  follow the row. Q-S3-16 stays free.
- For row U9 (Q-S3-11: no host document edit now): an rg of the host
  documents for `check refusals`, `59 checked`, `elim: the motive` and
  the S2 carry names gives `docs/host/README.md:168`.
- Next: row U8, the S1 items (10) and (11).

U8 DONE (2026-12-01, S3 session 23: the S1 items (10) and (11)).

- Dead branches of the zk glue (S1 item (10)): src/front/blsag.c and
  blsag.h lose `blsag_sign`, `blsag_verify` and `blsag_hash_point` (no
  caller since S2 U3: eval.c calls only the `_at` forms) and
  `ring_point`, whose `w == NULL` arm only those wrappers reached; the
  signer and the check call `blsag_hash_point_at`, and the nonce roles
  are the literals 2 and 3 (the `w == NULL` arms 0 and 1 had no input).
  The header comments of the `_at` forms carry the scheme text.
  src/front/eval.c: `verdict_yes` names each verdict (no default), so
  the dead tail `internal("an unknown bLSAG verdict")` goes. KEPT:
  `internal("a G1 value off the curve")` (the status of
  `g1_from_words`), `BLSAG_TRAP` (the row `badImg` reaches it).
- The oracle (S1 item (11), Q-S3-16 (a), USER 2026-12-01, recorded in
  section 1 (after Q-S3-8)): test/restrict/zk.lang gets `tagO`,
  `digestO`, `chalO` and `linkO` from the scheme text, with `hash`,
  `ecAdd`, `ecMul`, `g1X`, `g1Y` and `zkHpAt` only (not the digest,
  challenge, link or verify code of blsag.c; the primitives are tied to
  the keccak and BN254 rows; the c values are raw hash words, so no mod
  r). Rows: `chainA` (the oracle closes `sigA`: c_3 = c_1), `chainMsg`
  and `chainCtx` (message 8 or context 6 does not close), and the eval
  row `zk c3A` (restrict evals 74 to 75). Not covered: H_p (Fp square
  roots) and the signer nonces (mod r products).
- Controls: the 14 `langc ir` dumps are byte-identical (the zk ops have
  no Wasm lowering). Probes (s3/u8/U8-probe-pre.txt, U8-probe-post.txt):
  zk, rules and charter check before and after; the eval of `sigA`, `k0`
  and `p0` is the same; `c3A` gives c_1 after and is refused before.
  check-clang passes. Gate GREEN: `restrict evals: 75 checked`, the
  other count lines of U7.
- For row U9 (Q-S3-11): an rg of the host documents for the removed
  names, `keccak oracle`, `independent oracle`, `restrict evals` and `74
  checked` finds no line, so U8 adds nothing for row U9.
- Next: row U9, the S3 close.

U9 DONE (2026-12-01, S3 session 24: the documents of the flag layout).

- Q-S3-11 (a), one pass. docs/host/README.md: the `eval` text (no
  `trap` result), the entry types (`U256` and `Addr`, the `memory`
  export, four limbs in, a pointer out; Q-S3-14), the two results
  (Q-S3-13), the `Nat` obligation, the proof text, the section "Lazy
  traps" (now "No traps (rule R1)", with the USER rulings as the
  decision record), the Wasm layout (a fixed memory with no
  `memory.grow`, the allocation bound, the decode of a `Flag`, field K
  in word 1 + K, the total tag switch) and the gate table (the 14 count
  lines of session 23). docs/host/CAPABILITY.md: the `natAdd`
  obligation, one word for each value, the grid text, the gate count (1651
  cases on 14 modules). SPEC.md: the
  deviation text (now none), the `u256Mul` row, the `u256AddOk` row
  (both lower on Wasm), the entry and memory text, the type table
  (`Addr`, `Map K V`, the entry result), the `REFUSE_WORD` text (the
  G1, hash, EC and zk operations until S6) and the probe facts.
  probe/CAPABILITY.md:76 and :145 (the trap sites in the past tense),
  domain/README.md:36 and formers/tcc-wasm.md:10 (no trap flag).
- Fix call: the wide host rg of run 1 found two old lines outside the
  row list (probe/CAPABILITY.md:76, an `eval` `trap` result;
  docs/host/CAPABILITY.md:72, the old gate counts). Run 2 is GREEN.
- The comments with "trap tail" in test/check/trap-up.lang,
  test/check/trap-bind.lang and test/r1/spine-trap.lang now name the
  open overflow obligation (REFUSE_TRAP); the line counts stay.
- KEPT: the DONE notes of earlier sessions (for example :924) are
  records of their sessions; the comment of test/grid.awk:4 (Q-S3-11).
- Controls: U9 changes no code. The 14 `langc ir` dumps are
  byte-identical; check-clang passes; an rg of the six host documents
  for the old flag layout text finds no line. Gate GREEN: the 14 count
  lines of session 23 (`restrict evals: 75 checked`, `differential:
  1651 cases, 0 mismatches`, `scan: 14 modules compared, 0 trap
  sites`, `gate: 0 failures`).

S3 CLOSED (2026-12-01, S3 session 24). Each S3 row is DONE (U0 to U9).
The commit message is bylaw-lang-work/s3/S3-commit-msg.txt, and the
USER commits. Next: slice S4 (section 7: the cost bound, `budget_left`,
`Underfunded`, the bound in the ABI); its units and its questions
(section 11) come in the S4 design session.

### S4 units (hand build, USER ruling 2026-12-01)

S4 base (USER ruling 2026-12-01). The USER committed S3 as ec0a6a3 on
00aaab4. Its tree is 596d2262, not the staged tree 4c6b8008: the commit
has 7 more file changes (+33/-20). `src/front/check.c` reads upper-case
hex digits; `src/wasm.c` exports the memory as `$memory` when an entry
has the name `memory`; `test/ir/decode.lang` has the new entry `memory`
(U256 to U256); `test/gate.sh` has one new row and two changed word
rows; `test/run-wasm.mjs` reads `$memory` first; `SPEC.md` and
`docs/host/README.md` changed too. S4 builds on ec0a6a3. U1 measures the
gate count lines of ec0a6a3 before its first edit (the new entry can
change the lines of S3 session 24).

The rulings are Q-S4-1 to Q-S4-5 (section 11), each (a). Each unit keeps
each gate EXIT 0, the differential grid at 0 mismatches and the opcode
scan at 0 trap sites. `langc eval` does not change (Q-S4-4 (a)). The
`func` line of `langc ir` and `test/grid.awk` do not change. The cost
unit is the IR step (Q-S4-1 (a)): the cost of a call is the count of IR
statements that it runs, plus a constant for the prologue. The bound B
of an entry is the largest cost of a call. The pass gives B in the walk
of the heap bound (`src/bound.c`), and the meter build measures the
cost. The import is `env.budget_left`, type `() -> i64` (T5). The
prologue calls it before the parameter guards: when the result is less
than B, the entry returns status 2 and the value B (`Underfunded need`,
Q-S3-13); else it continues. The bound of each entry is an exported
immutable i64 global `NAME$cost` and a line of `langc cost FILE`
(Q-S4-2 (a)).

| Unit | Content | C lines (est.) | Rows |
|---|---|---|---|
| U1 DONE | The cost pass: `ir_cost_bound` beside `ir_heap_bound` in `src/bound.c`, in the same walk (a steps field in the state). A statement costs 1. A loop adds its count times the steps of one walk of its test and body. An IF or a SWITCH adds the larger arm. The prologue costs 1, plus 1 for each parameter. An entry with no constant steps bound, or with a bound above `IR_COST_LIMIT`, refuses with `REFUSE_LOWER` (new why texts). `langc cost FILE` prints `NAME steps=S heap=H depth=D` for each entry (T-9: D from the call graph; H removes the S3 limit "`langc ir` does not print `heap_bytes`") | 150 | the base count lines of ec0a6a3; `langc cost` rows with hand-counted bounds for 3 small entries; one refusal row; new count line `cost: N rows checked` |
| U2 DONE | The meter (Q-S4-1 (a)): `langc build --meter FILE -o OUT` adds a mutable i64 global and the export `$steps`. It adds the prologue constant at the start of each entry and 1 before each IR statement. The plain build does not change (cmp of each plain module) | 90 | each grid case of each gate module runs on its meter module, and `$steps` <= the steps of `langc cost`; new count line `metered: N cases, 0 over bound`; the scan passes on each meter module |
| U3a DONE | `budget_left` and `Underfunded`: the type and the import; the function indices move up by 1 (the allocator is function 1, entry K is function 2 + K); the prologue test above; `src/scan.c` reads the import section; `test/run-wasm.mjs` takes `--budget N` (default 2^64 - 1) and prints `underfunded NEED` for status 2 | 80 | the grid and the differential do not change (budget 2^64 - 1); node rows (Q-S4-4 (a)): each entry of `test/ir/decode.lang` at the budget B - 1 gives `underfunded B`, and at the budget B the normal result; new count line `underfunded: N rows checked` |
| U3b DONE | The `Entry A` result ABI (Q-S4-5 (a)): an entry whose result type is `Entry A` returns (0, v) for `ok v`, (1, c) for `refused c` and (2, n) for `underfunded n`, so the source `underfunded` and the prologue share status 2. `REFUSE_ENTRY` stays only for an Entry value that is not the result of an entry. The `func` line of such an entry and the result text of each form: decide them in the U3b design (S3 TRAPS 14 and 47) | 80 | an `Entry A` fixture on the grid and the differential; node rows for each status; the steps bound covers each path |
| U4 DONE | The bound in the ABI (Q-S4-2 (a)): each entry gets the exported immutable i64 global `NAME$cost` with the value B. A source name cannot contain `$` | 40 | for each gate module, each `NAME$cost` equals the steps of `langc cost`; the `$memory` row passes |
| U5 DONE | `bind` on a run-time list (Q-S4-3 (a)): the pass walks a loop with a constant count K (a `natLe` guard, K at most `IR_UNROLL_CAP`) K times, so a list walk in the loop gets the `cells` bound of each run. `bindUp` and `bindSkip` leave `test/ir/bind-walk.lang` for a grid fixture when their heap and steps bounds fit the limits | 120 | the two entries on the grid, the meter row and the differential; the refusal fixture keeps one entry above the cap |
| U6 DONE | The host documents in one step (as Q-S3-11 (a)): `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`, `formers/tcc-wasm.md`, `domain/README.md`: the import, status 2, the cost unit, `langc cost`, `--meter`, `NAME$cost`, the `Entry A` result, the end of the `bind` HOST-LIMIT; the wide host rg comes in STEP 1. Then the S4 close | 0 | the old texts find no line; gate GREEN |

The S4 row of the slice table closes at U2: from U2 on, the gate
measures the cost of each grid case and compares it with the bound. U3a
to U5 keep that row green. Each unit that makes a host text stale puts
the site in its DONE note for row U6.

U1 DONE (S4 session 3, 2026-12-01). The base count lines of ec0a6a3
(equal to S3 session 24): `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1651 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `words: 33 rows checked`; `gate: 0 failures`.

The U1 files: src/bound.c, src/bound.h, src/ir.h, src/front/lower.c,
src/main.c, test/gate.sh, test/ir/steps.lang (new),
examples/algebra.lang and examples/entries.lang. D1: a call costs the
prologue constant plus 1 for each IR statement that it runs, with the
statements and the nesting that `emit_block` of src/wasm.c walks, so the
U2 meter counts the same unit. D2: SET, ALLOC and RETURN cost 1; an IF
or a SWITCH costs 1 plus its largest arm (a SWITCH with 0 arms costs 1);
a REPEAT or a WHILE costs 1 plus the bound of its count at the loop
start times the steps of one walk of its body; the WHILE test costs 0.
D3: the prologue costs 1 plus 1 for each parameter. D4: the State of
src/bound.c has the field `steps`, `walk_stmt` adds 1 before its switch,
`join` takes the larger value, a loop sets base + R * (body - base) as
the heap does (R = TOP with a body that has steps sets `open_steps`),
and `ir_cost_bound` uses the walk of `ir_heap_bound`, so the heap result
does not change. D5: `IR_COST_LIMIT` is 2^32 (src/bound.h);
src/front/lower.c runs the cost pass after the heap pass and refuses
with REFUSE_LOWER "the steps of a call have no constant bound: WHY",
where WHY is "a loop has no constant count; add a natLe bound" or "the
bound is larger than the steps limit of the host; make the natLe bound
smaller", so test/ir/unbounded.lang keeps its heap message. D6: `langc
cost FILE` prints `NAME steps=S heap=H depth=D` for each entry in the
`langc ir` sequence, with H = `heap_bytes` and D = 1 (the IR has no call
statement, PLAN T-9); `IrFunc` has the field `steps` (src/ir.h), and the
`func` line of `langc ir` does not change. D7: the hand counts are `mix
steps=9 heap=0 depth=1` and `memory steps=3 heap=32 depth=1`
(test/ir/decode.lang) and `proofMove steps=11 heap=0 depth=1`
(test/ir/proof-trap.lang). D8: the gate checks one well-formed `langc
cost` line for each `func` line of `langc ir` for the 5 files that lower
and the 3 pins of D7 (the new count line `cost: 8 rows checked`), and
the refusal fixture test/ir/steps.lang (a Nat fold with no allocation
and no natLe test) is in the REFUSE_LOWER rows of `langc ir` and `langc
build`.

Ruling Q-S4-U1-1 (a), USER 2026-12-01: the gate ir and wasm rows also
lower examples/algebra.lang and examples/entries.lang, where the entry
`square` (a Nat fold with no natLe test and no allocation) refused; it
is now `flagIf (natLe n 65536) (fold (fun (acc : Nat) => flagIf
(natAddOk acc n) (natAdd acc n) 0) 0 n) 0` (the form of
test/ir/spine.lang), and a result for n > 65536 changes to 0. `langc
cost` gives algebra.lang `square steps=327688 heap=0 depth=1` and
entries.lang `square steps=327688 heap=0 depth=1`.

The gate count lines after U1: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1651 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `words: 33 rows checked`; `cost: 8 rows
checked`; `gate: 0 failures`.

For row U6: SPEC.md and docs/host/*.md do not name `langc cost`,
`IR_COST_LIMIT` or the cost refusal.

U2 DONE (S4 session 5, 2026-12-02). The U2 files: src/target.h,
src/wasm.c (also the module layout comment), src/main.c,
test/run-wasm.mjs and test/gate.sh. D1: the flag is `langc build PROG -o
OUT --meter` (it follows PROG, as `--runtime` does; the order `--meter
FILE` of the U2 row is not the parser order); `Options` has `meter`, the
usage line names `[--meter]`, and the flag selects the part
`TARGET_PART_METER` of src/target.h; with `--runtime` too, the meter
part wins (`build_part` of src/main.c). D2: `Sink` of src/wasm.c has
`uint32_t meter`, which `target_write` sets from the part and `sized`
copies into its counting sink; with meter 0 each emitter writes the
bytes of ec0a6a3. D3: with the meter, global 1 is a mutable i64 with the
start value 0, exported as `$steps` (kind 3, after the memory export); a
source identifier cannot contain `$`. D4: the first code of each entry,
before the heap reset and the parameter guards, is `i64.const 1 + P;
global.set 1` (P = the IR parameters), so a refused call counts its
prologue. D5: `meter_add` writes `global.get 1; i64.const 1; i64.add;
global.set 1` before each statement that `emit_block` walks; the WHILE
test costs 0, so on each path `$steps` is at most the steps of `langc
cost`. D6: no new scan row: global.get, global.set, i64.const and
i64.add are known to src/scan.c, and i64.add wraps (R1). D7:
test/run-wasm.mjs ends each line with ` steps=N` when the module exports
`$steps`, read after each call; a plain module has no `$steps`, so the
differential output does not change. D8: the gate row after the cost
row: for each of the 14 modules of the wasm loop, the plain and the
meter build, wasm-validate and `langc scan` of the meter module, and
node on both modules for each grid case; each meter result equals the
plain result and each N is at most the steps of the entry in `langc
cost` (count line `metered: N cases, 0 over bound`). D9:
s4/u2/u2-gate.sh builds the 14 modules and test/ir/decode.lang with the
old and the new build/langc and compares the bytes: `plain cmp: 15
modules same, 0 differ`.

Ruling Q-S4-U2-1 (a), USER 2026-12-01: each entry SETS `$steps` to 1 + P
at its start (a reset, as for the heap pointer), so after a call
`$steps` is the steps of that call and the host never writes it; the
gate reads `$steps` after each call.

The gate count lines after U2: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1651 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `words: 33 rows checked`; `cost: 8 rows
checked`; `metered: 1651 cases, 0 over bound`; `gate: 0 failures`;
`plain cmp: 15 modules same, 0 differ`. The bounds of `langc cost` do
not change.

For row U6: these lines name `langc build` with no `--meter`:
formers/tcc-wasm.md:9, probe/CAPABILITY.md:45, formers/FORMERS.md:273,
docs/host/CAPABILITY.md:74, docs/host/README.md:82,
docs/host/README.md:189; no host document names `$steps` or the meter
part.

U3a DONE (S4 session 6, 2026-12-02). The U3a files: src/wasm.c (also the
module layout comment), test/run-wasm.mjs and test/gate.sh; src/scan.c
does not change. D1: The type section has 2 + N types: type 0 is () ->
i64 (the import), type 1 is the allocator (i32) -> i64, type 2 + K is
entry K, so function I has the type I; the function section writes
FUNC_ALLOC + i for the allocator and each entry. D2: The import section
(id 2, after the type section, `part_imports`) has one import: module
`env`, name `budget_left`, kind 0 (function), type 0. It is function 0
(FUNC_BUDGET); the allocator is function 1 (FUNC_ALLOC: each `call` of
the allocator in `emit_alloc` and `param_copy`); entry K is function 2 +
K (FUNC_ENTRY: the export of entry K). The code section keeps 1 + N
bodies (an import has no body). D3: `budget_test` writes `call 0;
i64.const B; i64.lt_u; if; i64.const 2; i64.const B; return; end`, with
B the `steps` field of the IrFunc (U1 D6, the bound of `langc cost`) and
WASM_UNDERFUNDED = 2 (Q-S3-13). The compare is unsigned: the default
budget 2^64 - 1 is the i64 value -1. D4: The prologue order: the meter
code (U2 D4 stays the first code), the budget test, the heap reset, the
parameter guards. An underfunded call does not change the heap pointer,
and with the meter `$steps` is 1 + P after it. The budget test adds no
meter step (the prologue constant 1 + P of U1 D3 covers it), so the
bounds of `langc cost` do not change. D5: No scan change: src/scan.c
decodes the import section since S3 U1 (`scan_imports` counts the
function imports for the function index), and call, i64.const, i64.lt_u,
if, return and end do not trap; test/scan/expect.txt has counts only and
does not change. D6: test/run-wasm.mjs takes `--budget N` as its first
argument (default 2^64 - 1), gives the instance the imports `{ env: {
budget_left: () => N } }`, and prints `underfunded NEED` for status 2
(then ` steps=N` for a meter module). The grid, differential, decode,
words and meter rows use the default budget, so their output does not
change. D7: The gate row after the `memory` row of test/ir/decode.lang
(the gate removes `$tmp`, with decode.wasm, before the meter row): for
the first grid case of each entry of test/ir/decode.lang, with B from
`langc cost`, the budget B - 1 gives `underfunded B`, and the budget B
gives the result of the default budget, which is not empty,
`underfunded`, `trap` or an error (the control); new count line
`underfunded: 6 rows checked`.

The gate count lines after U3a: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1651 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `underfunded: 6 rows checked`; `words: 33
rows checked`; `cost: 8 rows checked`; `metered: 1651 cases, 0 over
bound`; `gate: 0 failures`. The bounds of `langc cost` do not change.

For row U6: docs/host/README.md:114 (status 2 stays free for
`Underfunded`), docs/host/README.md:155 to 164 (function 0 is the
allocator, function 1 + K is entry K), SPEC.md:188 (`2 Underfunded
(slice S4)`); no host document names `env.budget_left`, the import
section or `--budget`.

U3b DONE (S4 session 8, 2026-12-02). The U3b files: src/front/check.h,
src/front/check.c, src/ir.h, src/front/lower.c, src/wasm.c,
test/grid.awk, test/run-wasm.mjs, test/gate.sh, examples/entries.lang
and test/ir/entry.lang; src/bound.c and src/scan.c do not change. D1:
src/front/check.h has `typedef enum { RESULT_VALUE, RESULT_ENTRY }
ResultForm;` and the field `ResultForm result_form;` of `Entry` (the
memset of `entry_of` gives RESULT_VALUE). `entry_of` of
src/front/check.c also takes a result `Entry A` with A an entry kind
(`val_is(t, OP_ENTRY)`, then `entry_kind(t->args[0], ...)`) and sets
RESULT_ENTRY; an `Entry A` with A a domain type
(test/restrict/mirror.lang and rules.lang) is still not an entry. `langc
eval FILE NAME ARGS` of such an entry prints with `print_normal`, the
form of a def that is not an entry: `ok 2`, `refused 7`, `underfunded
9`, `ok 5u`. D2: src/ir.h has `typedef enum { IR_RESULT_VALUE,
IR_RESULT_ENTRY } IrResultForm;` and the field `IrResultForm form;` of
IrFunc; `lower_entry` sets it with `form_of` (a switch, each case). The
RETURN comment: with field_count 1 (an Entry result, S4 U3b), fields[0]
is the status. The only users of `IrFunc.result` are src/front/lower.c
:559 and :1619 (src/target.h has none). D3: src/front/lower.c: OP_OK,
OP_REFUSED and OP_UNDERFUNDED lower to a heap block of the tag and 1
field, with the tag 0, 1 and 2 (the status of Q-S4-5): `ctor_full(l, b,
v, 0, 1, TAG, out)`, as OP_SOME does. For RESULT_ENTRY, `entry_return`
emits RETURN with expr `ex_load(l, w, 1)` and fields {`ex_load(l, w,
0)`} (an IR expression is pure, so two loads of w are safe).
OP_ENTRY_ELIM still refuses with REFUSE_ENTRY and the new message "an
entry on an Entry value at run time has no Wasm lowering; only the
result of an entry can be an Entry value (HOST-LIMIT)"; the comment of
`entry_refused` and the comment of test/ir/entry.lang change to match.
D4: The func line of an Entry entry is `func NAME (PARAMS) -> entry
KIND, N locals` (`form_word` gives "" or "entry "); the func line of
each old entry does not change (TRAP 14). A RETURN with a status prints
`return STATUS, EXPR`. D5: src/wasm.c RETURN writes the status
`i64_const(s, WASM_OK)` when field_count is 0, else `emit_expr` of
fields[0], then the value and `return`; `part_types` gives each entry 2
i64 results already, so the types do not change, and the U3a budget test
stays (status 2, B). src/bound.c does not change: RETURN costs 1, and
the ALLOC of the block costs 1 and 16 heap bytes on its path. D6:
test/grid.awk gives the result `entry nat` or `entry flag` the name
`NAME@entry`, and `entry u256` or `entry addr` the name
`NAME@entry-u256` or `NAME@entry-addr`. test/run-wasm.mjs: a kind
`entry` or `entry-W` prints status 0 as `ok ` and the VALUES text of W
(W empty for `entry`), and status 1 and 2 as before; `call` accepts
these kinds. No fixture has an `Entry Flag` entry: eval prints `ok
flagYes` and node would print `ok 1` (open for a later row). D7: The
fixture is in examples/entries.lang (no new module, so no new scan
line): `tier : (n : Nat) -> Entry Nat` with the body `flagIf (natLe n 3)
(ok n) (flagIf (natLe n 5) (refused 7) (underfunded 9))`, and `wtier :
(x : U256) -> Entry U256` with the body `ok x`; the name `pick` of the
session 7 draft is an old entry of the file. The grid gives tier 10
cases and wtier 6, so the differential and the metered row go to 1667
cases. D8: The gate row before `rm -rf "$tmp"` (TRAP 80) runs node on
$tmp/entries.wasm: `tier@entry 2` gives `ok 2`, `tier@entry 5` gives
`refused 7`, `tier@entry 7` gives `underfunded 9`; with B the steps of
tier in `langc cost examples/entries.lang`, the budget B - 1 gives
`underfunded B` and the budget B gives `ok 2`; the new count line `entry
status: 5 rows checked` follows the `words` line. `ir: 10 lowered`,
`wasm: 14 modules valid`, `scan: 14 modules compared` and `underfunded:
6 rows checked` stay; `langc cost examples/entries.lang` has the 2 new
lines tier and wtier at its end, and each old bound stays.

The gate count lines after U3b: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1667 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `underfunded: 6 rows checked`; `words: 33
rows checked`; `entry status: 5 rows checked`; `cost: 8 rows checked`;
`metered: 1667 cases, 0 over bound`; `gate: 0 failures`. `langc cost
examples/entries.lang` adds `tier steps=10 heap=16 depth=1` and `wtier
steps=4 heap=48 depth=1`; each old bound does not change.

For row U6: SPEC.md and docs/host/*.md on the Entry result of an entry
(status 0 ok, 1 refused, 2 underfunded; the value or the code) and the
new REFUSE_ENTRY text; SPEC.md:188 (`2 Underfunded (slice S4)`).

U4 DONE (S4 session 9, 2026-12-02). The U4 files: src/wasm.c (also the
module layout comment), test/run-wasm.mjs and test/gate.sh; src/scan.c,
src/bound.c and src/front/lexer.c do not change. D1: src/wasm.c adds
helper put_cost_name (writes length-prefixed NAME followed by "$cost"
without a buffer) and put_global (writes TYPE_I64, mutability, i64.const
value, OP_END). A source identifier cannot contain '$'
(src/front/lexer.c is_ident_start and is_ident_char), so NAME$cost
cannot collide with any entry export NAME, "memory", "$memory" or
"$steps". D2: part_global of src/wasm.c takes const IrProgram *prog
(target_write passes prog instead of NULL) and writes 1 + s->meter +
prog->func_count globals: global 0 is the mutable i64 heap pointer (init
0), global 1 with --meter is the mutable i64 $steps (init 0), and global
1 + s->meter + K is the immutable i64 bound of entry K with init
i64.const fn->steps. Keeping global 0 and global 1 unchanged leaves
part_alloc, meter_add and part_entry unchanged (zero code-section
change). D3: part_exports of src/wasm.c writes 2 * prog->func_count + 1
+ s->meter exports: entry K as function FUNC_ENTRY + K, the memory as
"memory" (or "$memory" if an entry is named "memory"), "$steps" as
global 1 when s->meter is 1, and NAME$cost as global 1 + s->meter + K
for each entry K. The module layout comment of src/wasm.c documents
global 1 + meter + K and NAME$cost. D4: src/scan.c,
test/scan/expect.txt, src/bound.c, src/front/lexer.c and langc abi do
not change: scan_section skips the global and export sections, the code
section bytes are unchanged, and langc cost bounds do not change. D5:
test/run-wasm.mjs adds the flag --costs FILE: it instantiates FILE with
env.budget_left, checks that each export ending in "$cost" is an
immutable i64 WebAssembly.Global (typeof value is bigint, and writing
value throws TypeError), and prints "NAME VALUE" in export order. D6:
test/gate.sh checks --costs against langc cost for all 15 gate modules
(the 14 wasm loop modules plus test/ir/decode.lang, whose $memory row
runs above) before rm -rf "$tmp" (new count line "cost globals: 15
modules, 66 entries checked"), and also checks --costs on all 14 --meter
modules in the meter loop (covering global indices shifted by +1).

The gate count lines after U4: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1667 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `underfunded: 6 rows checked`; `words: 33
rows checked`; `entry status: 5 rows checked`; `cost globals: 15
modules, 66 entries checked`; `cost: 8 rows checked`; `metered: 1667
cases, 0 over bound`; `gate: 0 failures`. The bounds of `langc cost` do
not change.

For row U6: docs/host/README.md:102-106 and :153 (exports and globals
list no NAME$cost), SPEC.md:167-176 (exports and "one heap pointer
global"); no host document names NAME$cost or the immutable cost
globals.

U5 DONE (S4 session 11, 2026-12-02). The U5 files: src/bound.h,
src/bound.c, test/ir/spine.lang, test/ir/bind-walk.lang and
test/gate.sh; src/wasm.c, src/scan.c, src/front/lower.c, src/ir.h,
test/run-wasm.mjs and test/scan/expect.txt do not change. D1:
`src/bound.h` defines `#define IR_UNROLL_CAP ((uint64_t)16)` (Q-S4-3
(a), Q-S4-U5-2 (a)), and `src/bound.c` defines `#define IR_UNROLL_WORK
((uint64_t)1024)` (total unrolled iterations per pass against deeply
nested loops). `Pass` gets `uint64_t unrolls;` initialized to 0 in
`ir_heap_bound` and `ir_cost_bound`. D2: `src/bound.c` adds
`expr_has_cells`, `stmt_has_cells` and `block_has_cells` (exhaustive
enum switches with no default) to check whether a loop body contains
`IR_EXPR_CELLS`, so loops without `cells` keep the existing O(1)
`run_loop` and all 66 old bounds do not change. D3: `src/bound.c` adds
`unroll_loop(Pass *p, State *s, const IrStmt *st, unsigned loops,
uint64_t runs, State *iter)`: for `i = 0 .. runs - 1` (while `!p->oom`),
copy `s` to `iter`, call `walk_block(p, iter, &st->body, loops)` (with
`loops` = 0, so each inner `IR_EXPR_CELLS` uses `iter->heap /
CELL_BYTES` of that run), and `join(p, s, iter)` (sound for any runtime
count `0 .. runs`). D4: `walk_loop` of `src/bound.c` computes `int
unroll = loops == 0 && runs <= IR_UNROLL_CAP &&
block_has_cells(&st->body) && p->unrolls <= IR_UNROLL_WORK - runs;`.
When `unroll` is true it adds `runs` to `p->unrolls` and calls
`unroll_loop` without allocating `Writes`; otherwise it runs
`run_loop(..., loops + 1)`, so an open count or count above
`IR_UNROLL_CAP` (or over `IR_UNROLL_WORK`) hits `IR_EXPR_CELLS` with
`loops > 0` and refuses with `WHY_WALK`. D5: `why_text(WHY_WALK)` in
`src/bound.c` becomes `"a list walk is in a loop whose count is open or
above the unroll cap; add a smaller natLe bound"`, and the top comment
of `src/bound.c` updates to describe unrolling up to `IR_UNROLL_CAP`.
`src/wasm.c`, `src/scan.c`, `src/front/lower.c`, `src/ir.h`,
`test/run-wasm.mjs` and `test/scan/expect.txt` do not change. D6: Under
Q-S4-U5-1 (a), `bindUp` and `bindSkip` move from
`test/ir/bind-walk.lang` back to `test/ir/spine.lang` with `natLe n 2`
(exact bounds: `bindUp steps=713108 heap=1901528 depth=1` and `bindSkip
steps=508791 heap=1744136 depth=1`; `spine.wasm` memory is 30 pages, min
= max). `test/ir/bind-walk.lang` keeps one refusal entry `bindBig`
(`natLe n 8`, `K = 29 > 16`). D7: `test/gate.sh` adds `bindUp 2:23`,
`bindUp 3:0`, `bindSkip 2:1` and `bindSkip 3:0` to the `spine.lang` eval
loop, checks `bind-walk` against `"a list walk is in a loop whose count
is open or above the unroll cap"`, and checks `bindBig 3:36` on
`test/ir/bind-walk.lang`. Count lines change only for the 2 new
`spine.lang` entries: `differential: 1679 cases, 0 mismatches`, `cost
globals: 15 modules, 68 entries checked`, `metered: 1679 cases, 0 over
bound`; all other counts and all 66 old `langc cost` bounds stay the
same.

Ruling Q-S4-U5-1 (a), USER 2026-12-02: with `upFrom n` and `natLe n 8`,
`cells = 29` and ~3^K growth exceeds `IR_HEAP_LIMIT` (2^30) and
`IR_COST_LIMIT` (2^32); `bindUp` and `bindSkip` return to
`test/ir/spine.lang` with `natLe n 2` (`K = 7`; 30 pages / 1.81 MiB;
`bindUp 2 = 23`, `bindSkip 2 = 1`, while `bindUp 3` and `bindSkip 5`
change to 0), and `test/ir/bind-walk.lang` keeps `bindBig` (`natLe n 8`,
`K = 29 > cap`). Ruling Q-S4-U5-2 (a), USER 2026-12-02: `IR_UNROLL_CAP =
16` (`IR_UNROLL_WORK = 1024`), unrolling only loops whose body contains
`IR_EXPR_CELLS`.

The gate count lines after U5: `examples: 10 checked, 0 failed`; `parse
refusals: 9 checked`; `check refusals: 61 checked`; `evals: 41 checked`;
`obligations: 9 files checked`; `restrict: 10 checked`; `restrict evals:
75 checked`; `ir: 10 lowered`; `wasm: 14 modules valid`; `differential:
1679 cases, 0 mismatches`; `scan: 14 modules compared, 0 trap sites`;
`decode: 13 rows checked`; `underfunded: 6 rows checked`; `words: 33
rows checked`; `entry status: 5 rows checked`; `cost globals: 15
modules, 68 entries checked`; `cost: 8 rows checked`; `metered: 1679
cases, 0 over bound`; `gate: 0 failures`. `langc cost
test/ir/spine.lang` adds `bindUp steps=713108 heap=1901528 depth=1` and
`bindSkip steps=508791 heap=1744136 depth=1`; each old bound does not
change.

For row U6: docs/host/README.md:157-158 (heap bound / `REFUSE_LOWER`
text does not mention loop unrolling or `IR_UNROLL_CAP`),
formers/tcc-wasm.md:18 (F5 Monad `bind` cites `test/ir/spine.lang:10`),
and the S3 U4 HOST-LIMIT note for `bind` on a run-time list is now
lifted (up to `IR_UNROLL_CAP` and the heap/steps limits).

U6 DONE (S4 session 13, 2026-12-02). The U6 files: SPEC.md,
docs/host/README.md, docs/host/CAPABILITY.md, probe/CAPABILITY.md and
formers/tcc-wasm.md (no C, IR, Wasm or test file changes;
domain/README.md and formers/FORMERS.md stay unchanged). D1: `SPEC.md`
(sections 5, 7, 8, 9): update the `Entry result` row in section 5 (:113)
so both the S4 `env.budget_left` prologue and the `Entry A`
`underfunded` constructor return status 2; update section 7 (:165-193)
with `Entry A` entries, the `env.budget_left` import (function 0, `() ->
i64`; allocator function 1; entry K function `2 + K`), globals (`0` heap
pointer, `1` `$steps` with `--meter`, `1 + meter + K` immutable
`NAME$cost`), `langc cost`, `IR_HEAP_LIMIT` (2^30), `IR_COST_LIMIT`
(2^32), `IR_UNROLL_CAP = 16` (`IR_UNROLL_WORK = 1024`), status 0/1/2 in
the `Entry result` row, and `REFUSE_ENTRY` for non-result run-time
`Entry` values; add the S4 checks to section 8 (:213); update O2
(:224-225) to Q-S4-1 (a) (IR step cost unit, done in S4). D2:
`docs/host/README.md` (CLI, Entries, Compilation, Wasm layout, Gate,
Known limits): add `cost`, `--meter`, `obligations` and `scan` to CLI
(:78-96); update Entries (:100-115) for `Entry A` entries, `NAME$cost`
and `$steps` exports, status 0/1/2, `env.budget_left`, and
`test/run-wasm.mjs --budget` and `--costs`; update Compilation
(:127-132) to include `REFUSE_ENTRY` (and note `REFUSE_WORD`,
`REFUSE_MAP`, `REFUSE_ELIM`); update Wasm layout (:150-168) for globals,
function indices (`0` import, `1` allocator, `2 + K` entry K), prologue
order (meter init, `budget_left` test, heap reset, argument decode),
`IR_COST_LIMIT`, `IR_UNROLL_CAP = 16`, `IR_UNROLL_WORK = 1024`, and the
lifted `bind` HOST-LIMIT; update Gate (:189-200) to all 19 count lines
(`differential: 1679`, `underfunded: 6`, `entry status: 5`, `cost
globals: 15 modules, 68 entries`, `cost: 8`, `metered: 1679`, 15
`spine.lang` eval cases, `entry.lang`, `bind-walk.lang`,
`unbounded.lang`, `steps.lang`); update Known limits (:209-214) to
replace the stale no-step-limit statement with `IR_COST_LIMIT`,
budget-free `EVAL_FUEL` (Q-S4-4 (a)), `Entry A`, and `cost`. D3:
`docs/host/CAPABILITY.md` (Toolchain, Overflow tests, Limits, Measured
numbers, HOST-LIMIT reasons): add `import` to the written Wasm sections
(:21); update `src/wasm.c` line citations (:38-39 -> :242, :245) and
differential count (:46 -> 1679); update Limits (:50-68) line citations,
replace the stale `memory.grow`/allocator-trap and `2^63` spine fuel
bullets with fixed memory (`IR_HEAP_LIMIT`, `src/bound.h:10`), static
IR-step bound (`IR_COST_LIMIT`, `src/bound.h:11`, `env.budget_left`,
`NAME$cost`, `langc cost`, `--meter`), and heap-relative `cells`
(`src/front/lower.c:1103`) with `IR_UNROLL_CAP = 16` (`src/bound.h:12`)
and `IR_UNROLL_WORK = 1024` (`src/bound.c:31`); update Measured numbers
(:72-75 -> 1679 differential and 1679 metered cases, 68 cost globals
across 15 modules, 2530 bytes plain for 14 entries in
`examples/entries.lang`); update HOST-LIMIT reasons (:84-90) line
citations (`src/front/lower.c:593`, `:1317`), add `REFUSE_ENTRY`
(`:614`, `test/ir/entry.lang`), note
`REFUSE_WORD`/`REFUSE_MAP`/`REFUSE_ELIM`, and record `bind` lowering up
to `IR_UNROLL_CAP` (`test/ir/spine.lang:28-29`, refusal in
`test/ir/bind-walk.lang:10`). D4: `probe/CAPABILITY.md` (sections 1, 4,
6): keep the 2026-11-24 probe log measurements at `0020ab5`, adding the
S2/S3/S4 updates in place (as S3 U9 did at :76-80): Build (`[--meter]`,
`env.budget_left`, `NAME$cost`, 2530 bytes plain for 14 entries), Run
(`[--budget N]`, `--costs`), the 8 subcommands (`cost`, `obligations`,
`scan`), section 4 (:86-87) past tense for Wasm overflow and bad-flag
traps, and section 6 (:106-109) noting S4 static IR-step bounds (`langc
cost`, `NAME$cost`, `env.budget_left`, `IR_COST_LIMIT`, `--meter`). D5:
`formers/tcc-wasm.md` (:8-10, :17-21, new `F5:` note before :30): update
DONE definition to cover `langc cost`, `langc build` (plain or
`--meter`), and constant heap and IR-step limits; update
`test/ir/spine.lang` evidence lines (`:13` F4, `:14` and `:28` F5, `:16`
F6, `:12` F7, `:15` F8); add an `F5:` note recording that `bind` on a
run-time list lowers up to `IR_UNROLL_CAP = 16` (`IR_UNROLL_WORK =
1024`) within `IR_HEAP_LIMIT` and `IR_COST_LIMIT`
(`test/ir/spine.lang:28-29`; refusal `test/ir/bind-walk.lang:10`). D6:
Kept unchanged: `domain/README.md` (0 stale lines after full read),
`formers/FORMERS.md` (`:273` describes `tcc-js`, not `tcc-wasm`), and
historical DONE notes in `docs/PLAN.md`. D7: Stale-text gate check: `rg
-n` over `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`,
`probe/CAPABILITY.md`, `formers/tcc-wasm.md` and `domain/README.md`
returns 0 matches for every retired pattern listed in section
"Stale-text rg patterns" below, and `rg -n '[^\x00-\x7F]'` returns 0
matches on the five changed documents and `docs/PLAN.md`. D8: No C, IR,
Wasm or test file changes: `make -B build`, `make check-clang` and `sh
test/gate.sh` stay GREEN with all 19 count lines and all 68 `langc cost`
bounds unchanged. Close S4 in `docs/PLAN.md` (`| U6 DONE |`, `U6 DONE`
note, `S4 CLOSED` note naming S5), write `s4/S4-commit-msg.txt` (no
`Co-Authored-By`), stage all 24 S4 files (`git add`, never commit, never
push), record `git write-tree`, and write `S5-PROMPT.md`.

The gate count lines after U6 (unchanged from U5): `examples: 10
checked, 0 failed`; `parse refusals: 9 checked`; `check refusals: 61
checked`; `evals: 41 checked`; `obligations: 9 files checked`;
`restrict: 10 checked`; `restrict evals: 75 checked`; `ir: 10 lowered`;
`wasm: 14 modules valid`; `differential: 1679 cases, 0 mismatches`;
`scan: 14 modules compared, 0 trap sites`; `decode: 13 rows checked`;
`underfunded: 6 rows checked`; `words: 33 rows checked`; `entry status:
5 rows checked`; `cost globals: 15 modules, 68 entries checked`; `cost:
8 rows checked`; `metered: 1679 cases, 0 over bound`; `gate: 0
failures`. All 68 `langc cost` bounds stay unchanged;
`s4/u6/U6-host-rg.txt` has 0 stale-text hits and 0 non-ASCII bytes.

S4 CLOSED (2026-12-02, S4 session 13). Each S4 row is DONE (U1 to U6).
The commit message is bylaw-lang-work/s4/S4-commit-msg.txt, and the USER
commits. Next: slice S5 (section 7: Governance: the chain check, the C
verifier, `amend`); its units and its questions (section 12) come in the
S5 design session.

### S5 units (hand build, USER ruling 2026-12-02)

S5 base (USER ruling 2026-12-02). The USER committed S4 as f88141a on
ec0a6a3. Its tree is e168c80f (e168c80f0ec4797df5b06491a1b61545227ffa0a),
not the staged tree 94387b44: the commit has 3 more file changes
(+19/-2). `test/gate.sh` (+16) adds an `Entry Flag` gate check
(`verdict : (f : Flag) -> Entry Flag`); `test/grid.awk` (+2/-2) keeps
the `flag` payload tag (`@entry-flag`); `test/run-wasm.mjs` (+1) maps
`"flag"` payload values `0n`/`1n` to `"flagNo"`/`"flagYes"`. S5 builds
on f88141a. U1 measures the base gate count lines of f88141a before its
first edit.

The rulings are Q-S1-3 (a) (`t > n / 2`), Q-S1-4 (a) (`amend` moves
among the rule sets and parameters in the artifact), Q-S1-5 (a) (`langc`
FROST subcommands in C tested with the RFC 9591 vectors), and Q-S5-1 to
Q-S5-6 (section 12), each (a). Each unit keeps `make -B build`, `make
check-clang`, `sh test/gate.sh`, `sh test/review.sh` and
`build/fronttool` EXIT 0, the differential grid at 0 mismatches, the
opcode scan at 0 trap sites, and non-governed Wasm modules unchanged.
Governance is opt-in per program via top-level `constitution` and
`amendment` declarations (Q-S5-1 (a)), with canonical SHA-256 hashing
(`members_hash`, `constitution_hash` and `amend_msg`). Threshold rules:
`2 <= t <= n`, `2 * t > n`, `n <= 64`, chain length at most 256 (Q-S1-3
(a), Q-S5-5 (a)). Programs read the active constitution with `govEpoch :
Nat`, `govRuleset : Nat` and `govParam : Nat -> U256` (Q-S5-3 (a)): in
`langc eval` they read the last verified link of the source chain; on
Wasm they read a persistent constitution slot in fixed linear memory
initialized from a Section 11 Data segment before the per-call scratch
heap. Governed Wasm modules carry a self-contained, zero-trap Wasm MVP
RFC 9591 `FROST(secp256k1, SHA-256)` verifier and the `amend` export
with `amend$cost`, `env.budget_left` check and `--meter` support
(Q-S5-2 (a)); the parameterized `fe_*` and `ec0_*` Wasm helpers stay
reusable for S6 BN254. Offline key generation, signing, aggregation and
verification live under `langc frost <subcmd>` (Q-S5-4 (a)).

| Unit | Content | C lines (est.) | Rows |
|---|---|---|---|
| U1 DONE | Cryptographic primitives in C: `src/front/sha256.c` and `.h` (SHA-256 and RFC 9380 `expand_message_xmd` SHA-256) and `src/front/secp256k1.c` and `.h` (`SECP256K1_FP`, `SECP256K1_FR`, `SECP256K1_G`, SEC1 33-byte compressed point encode and decode, point ops reusing `fe_*` and `ec0_*` of `src/front/bn254.c`). Unit tests in `test/fronttool.c` (NIST SHA-256 vectors, `expand_message_xmd`, secp256k1 curve, compression, generator order, bad-point refusals) | 380 | base count lines of f88141a; `build/fronttool` SHA-256 and secp256k1 tests pass; gate GREEN |
| U2 DONE | RFC 9591 `FROST(secp256k1, SHA-256)` in C and `langc frost` CLI (Q-S1-5 (a), Q-S5-4 (a)): `src/front/frost.c` and `.h` (`H1` to `H5`, `frost_verify`, Appendix C.1 trusted-dealer keygen and VSS verification, Round 1 `commit`, Round 2 `sign`, `aggregate` with share verification) and `src/front/frost_cli.c` plus `src/main.c` (`CMD_FROST`: `keygen`, `commit`, `sign`, `aggregate`, `verify`, `amend-msg`; OS entropy by default, `--seed HEX` for deterministic runs, hex-line I/O) | 520 | official RFC 9591 Appendix E.5 `FROST(secp256k1, SHA-256)` vectors pass byte-for-byte in `build/fronttool` (plus tamper and bad-encoding refusals); `langc frost` end-to-end shell test in `test/gate.sh`; new count line `frost: N vectors checked` |
| U3 DONE | Governance declarations, compile-time chain check and `eval` readers (Q-S5-1 (a), Q-S5-3 (a), Q-S5-5 (a)): top-level `constitution` and `amendment` declarations in `src/front/lexer.c`, `src/front/parser.c`, `src/front/ast.h`, `src/front/check.c` and `src/front/gov.c` / `.h`; canonical SHA-256 `members_hash`, `constitution_hash` and `amend_msg`; chain checks (`2 <= t <= n`, `2 * t > n`, `n <= 64`, chain length <= 256, valid distinct compressed secp256k1 keys, declared rulesets and `U256` params, epoch = prev + 1, valid RFC 9591 signature under previous group key); `REFUSE_GOV` with fix hints; `govEpoch`, `govRuleset`, `govParam` in `check.c` and `eval.c`. Existing non-governed `.lang` files stay unchanged | 450 | valid multi-epoch governance fixtures (genesis, rule-set switch, param update, key and threshold self-amendment) check and eval; bad-chain fixtures in `test/gov/` (bad sig, skipped epoch, replayed epoch, `t <= n/2`, `t < 2`, `t > n`, bad point, duplicate member, unknown ruleset, amendment without constitution, wrong signer key) refuse with `REFUSE_GOV`; new count line `governance: N chains checked, M bad chains refused` |
| U4a DONE | Wasm lowering of governance state and readers (Q-S5-2 (a), Q-S5-3 (a)): persistent constitution slot in fixed linear memory (Section 11 Data segment before the per-call scratch heap), lowering `govEpoch`, `govRuleset` and `govParam` in `src/front/lower.c`, `src/bound.c` and `src/wasm.c`; non-governed modules stay byte-identical | 220 | governed fixture lowers, passes `wasm-validate`, `langc scan` (0 trap sites), differential grid, `cost globals` and `--meter` (0 over bound); non-governed modules byte-identical |
| U4b DONE | Zero-trap Wasm MVP RFC 9591 verifier core (Q-S5-2 (a)): `src/wasm_frost.c` emitting Wasm MVP SHA-256, `expand_message_xmd`, parameterized `fe_*` (mod `SECP256K1_FP` and `SECP256K1_FR`, reusable for S6 BN254), Jacobian `secp256k1` (`secp_decompress`, `secp_double`, `secp_add`, `secp_mul`) and internal `frost_verify`, with zero trap opcodes and fixed memory | 450 | Wasm verifier test checks the RFC 9591 Appendix E.5 `FROST(secp256k1, SHA-256)` vector and tamper refusals on Wasm (`node test/run-wasm.mjs`), passing `wasm-validate` and `langc scan` (0 trap sites) |
| U4c DONE | Wasm `amend` export and live self-amendment (Q-S5-2 (a), Q-S1-4 (a)): wire `amend` export, `amend_buf` memory export, `amend$cost` immutable i64 global, `langc cost` line for `amend` (exact call depth `D`, T-9), `env.budget_left` prologue check, `--meter` accounting, packet checks, in-Wasm canonical `constitution_hash` and `amend_msg`, `frost_verify` call and persistent slot update returning `(0, next_epoch)`, `(1, code)` or `(2, amend$cost)`; `test/run-wasm.mjs` amendment helper | 250 | Wasm `amend` advances epoch, switches active rule set and params visible to subsequent entry calls, rotates group key and accepts epoch + 2 under the new key; bad sig, bad epoch, `t <= n/2`, `t < 2`, bad ruleset id and underfunded budget return typed `(1, code)` or `(2, need)`; `wasm-validate`, `langc scan` (0 trap sites), `cost globals` and `--meter` all GREEN; new count line `amend: N rows checked` |
| U5 DONE | Host documents in one step (as Q-S3-11 (a)): `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`, `formers/tcc-wasm.md`, `domain/README.md`: `constitution` and `amendment` forms, `REFUSE_GOV`, `langc frost`, `govEpoch`, `govRuleset`, `govParam`, Wasm Data segment layout, `amend` export and ABI, `amend$cost`, updated gate count lines; wide host `rg` and ASCII check. Then the S5 close | 0 | 0 stale doc lines; 0 non-ASCII bytes; gate GREEN |

U1 DONE (S5 session 2, 2026-12-02). STEP 0b measured the base gate of f88141a before the first edit; its 19 count lines equal S4 session 13 (examples 10, 0 failed; parse refusals 9; check refusals 61; evals 41; obligations 9; restrict 10; restrict evals 75; ir 10; wasm 14; differential 1679, 0 mismatches; scan 14, 0 trap sites; decode 13; underfunded 6; words 33; entry status 5; cost globals 15 modules, 68 entries; cost 8; metered 1679, 0 over bound; gate 0 failures). New files: `src/front/sha256.h` and `.c` (stream SHA-256 `sha256_init`, `sha256_update`, `sha256_final`, one-shot `sha256`, and `expand_message_xmd`, which refuses ell > 255 and a DST above 255 bytes) and `src/front/secp256k1.h` and `.c` (`SECP256K1_FP`, `SECP256K1_FR`, `SECP256K1_G`, `secp_is_identity`, `secp_on_curve`, `secp_compress`, `secp_decompress`, `secp_scalar_from_bytes`, `secp_scalar_from_wide`, `secp_scalar_to_bytes`, `secp_add`, `secp_neg`, `secp_mul` over `fe_*` and `ec0_*`). `Makefile` `FRONT` takes both files. `test/fronttool.c` adds `sha256_tests` (38: FIPS 180-4 vectors, stream splits, RFC 9380 K.1 SHA-256 vectors for 32 and 128 bytes, ell and DST refusals) and `secp_tests` (60: curve, k G for k = 1 to 8, compression parity, `q G` = identity, `(q - 1) G` = -G, scalar and wide reduction, prefix, `x >= p` and non-square refusals). After U1 the 19 gate count lines are unchanged and `build/fronttool` prints `sha256: 38 vectors checked` and `secp256k1: 60 checks passed`. Hashes: src/front/sha256.h ac764f46, src/front/sha256.c 3e02c7a2, src/front/secp256k1.h a0e12f68, src/front/secp256k1.c cbcac1f9, Makefile cf0edc43, test/fronttool.c 0f8659e2. Row U5: no host-doc site is stale (U1 adds library code and fronttool tests only; `langc` output and the Wasm modules are unchanged).

U2 DONE (S5 session 3, 2026-12-02). New files: `src/front/frost.h` and `.c` (RFC 9591 section 6.5 `FROST(secp256k1, SHA-256)` `H1` to `H5`, streaming two-part 48-byte XMD challenge, Appendix A 65-byte `frost_sig_encode`/`frost_sig_decode`, Appendix B `frost_verify`, Appendix C.1/C.2 `frost_keygen_with_coeffs`, `frost_vss_verify`, `frost_derive_member_pk`, `frost_combine_shares`, section 4/5 `frost_nonce_generate`, `frost_commit`, `frost_binding_factors`, `frost_group_commitment`, `frost_sign`, `frost_verify_share`, `frost_aggregate` with identifiable abort, plus canonical governance digests `frost_members_hash`, `frost_constitution_hash` and `frost_amend_msg`) and `src/front/frost_cli.c` wired into `src/main.c` (`CMD_FROST`: `keygen`, `commit`, `sign`, `aggregate`, `verify`, `amend-msg`; `/dev/urandom` by default, `--seed HEX` SHA-256 counter DRBG for deterministic runs, hex-line I/O). `Makefile` adds `src/front/frost.c` to `FRONT` and `src/front/frost_cli.c` to `SRC`. `test/fronttool.c` adds `frost_tests` (73 checks: all official RFC 9591 Appendix E.5 step-by-step outputs byte-for-byte, VSS verify, share combine, 3-of-5 round-trip, tamper and bad-encoding refusals, identifiable abort and canonical governance hash vectors). `test/gate.sh` adds 9 `langc frost` end-to-end CLI checks (RFC 9591 E.5 verify and bad-msg refusal, deterministic `--seed` repeatability, OS-entropy distinctness, `amend-msg`, 2-of-3 commit/sign/aggregate `--members`/verify, `FROST_BAD_SHARE` identifiable abort, tampered sig refusal, usage exit 2). All 19 base gate count lines stay unchanged, `test/gate.sh` adds `frost cli: 9 rows checked`, and `build/fronttool` adds `frost: 73 vectors checked`. Hashes: src/front/frost.h 3fb438b7, src/front/frost.c bde8ad26, src/front/frost_cli.c 6418cbf7, src/main.c ef202052, Makefile 1ac6822b, test/fronttool.c 790a0ca2, test/gate.sh 2b32940c. Row U5 stale host-doc sites: `docs/host/README.md:78-85` (add `langc frost` command), `docs/host/README.md:244-245` (add `frost cli: 9 rows checked` gate row), `SPEC.md:255-256` (O5 `langc frost` subcommands done in S5 U2).

U3 DONE (S5 session 5, 2026-12-02). New files: `src/front/gov.h` and `.c` (`GovActive`, `gov_check` validating chain length <= 256, single genesis constitution before amendments, `2 <= t <= n`, `2 * t > n`, `n <= 64`, valid SEC1 compressed secp256k1 group and distinct member keys via `secp_decompress`, `ruleset < rulesets` with `rulesets >= 1`, up to 64 `WORD_U256` params encoded big-endian, epoch 0 genesis and `epoch = prev + 1` amendments, and RFC 9591 `frost_verify` over `frost_amend_msg` under the previous group key, refusing with `REFUSE_GOV` and fix hints). `src/front/lexer.h` and `.c` add `TOK_BYTES` (66 or 130 hex digits without `u`), `TOK_KW_CONSTITUTION` and `TOK_KW_AMENDMENT`. `src/front/ast.h`, `src/front/parser.c` and `src/front/front.c` add `GovLink` and the `DeclList` side array (`gov`, `gov_count`, `gov_cap`) without altering `DeclKind`. `src/front/core.h`, `src/front/check.c`, `src/front/eval.c` and `src/front/lower.c` add `Machine.gov`, `OP_GOV_EPOCH`, `OP_GOV_RULESET`, `OP_GOV_PARAM` (`govEpoch : Nat`, `govRuleset : Nat`, `govParam : Nat -> U256` with total `0u` out-of-range fallback; `REFUSE_GOV` on non-governed programs; `REFUSE_LOWER` in `lower.c` until row U4a). `Makefile` adds `src/front/gov.c` to `FRONT`. `test/gov/` adds 16 deterministic FROST fixtures (5 valid chains: genesis, rule-set switch, param update, 2-of-3 to 3-of-5 rekey, 4-epoch multi-amendment chain; 11 bad chains: bad-sig, bad-skip, bad-replay, bad-half, bad-t1, bad-tn, bad-point, bad-dup, bad-ruleset, bad-orphan, bad-signer). `test/gate.sh` verifies all 16 chains, 20 `eval` reader rows, specific `REFUSE_GOV` hints for all 11 bad chains, non-governed reader refusals and `REFUSE_LOWER` on dynamic `govParam`. All 20 U2 gate count lines stay unchanged, `test/gate.sh` adds `governance: 16 chains checked, 11 bad chains refused`, and `build/fronttool` stays unchanged. Hashes: src/front/gov.h 34549a79, src/front/gov.c 92244cce, src/front/lexer.h 3017a99a, src/front/lexer.c ac5b7a82, src/front/ast.h b9f15c54, src/front/parser.c 1530e9d3, src/front/front.c 633d486b, src/front/core.h b84036ed, src/front/check.c 42ef5e6f, src/front/eval.c e97ce77f, src/front/lower.c 2595b787, Makefile b761b27f, test/gate.sh d6183139. Row U5 stale host-doc sites: `docs/host/README.md:68-74` (add `REFUSE_GOV` rule), `docs/host/README.md:244-245` (add `governance: 16 chains checked, 11 bad chains refused` gate row), `SPEC.md:250-251` (O3 `t > n / 2` enforced in S5 U3; add `constitution`/`amendment` syntax and `govEpoch`/`govRuleset`/`govParam` readers).

U4a DONE (S5 session 7, 2026-12-02). `src/front/gov.h` and `.c` extend `GovActive` with tip `t`, `n`, `group[33]` and `members_hash[32]` and define the 2232-byte persistent governance slot layout (`GOV_W_EPOCH`..`GOV_W_N` at words 0..5, `GOV_AT_ZERO` at 48, `GOV_AT_PARAMS` 64 x 32-byte limb-LE at 80, `GOV_AT_HASH` at 2128, `GOV_AT_GROUP` at 2160, `GOV_AT_MEMBERS_HASH` at 2200, `GOV_SLOT_BYTES` = 2232). `src/front/core.h` and `src/front/eval.c` add `Machine.gov_snapshot`: while it is 0 (type checking and lowering) `reduce_op` leaves `OP_GOV_EPOCH`, `OP_GOV_RULESET` and `OP_GOV_PARAM` as `VAL_STUCK`; `eval_command` in `src/front/check.c` sets it, clears the folded `d->value` caches and evaluates them against `Machine.gov`. `src/ir.h` adds `IrProgram.data` and `IrProgram.heap_base` (0 without governance). `src/front/lower.c` adds `gov_slot` (allocates and populates the 2232-byte slot when `m->gov.governed`), lowers `OP_GOV_EPOCH` and `OP_GOV_RULESET` via `IR_EXPR_LOAD` at address 0, lowers `OP_GOV_PARAM` via a branch-free overflow-safe address expression falling back to `GOV_AT_ZERO`, and keeps `gov_refused` in `lower_canon` for unapplied `govParam`. `src/wasm.c` adds `SECTION_DATA = 11` (active segment at offset 0 of memory 0, no DataCount id 12), `Sink.heap_base` in both `sized()` and `target_write()` initializers, entry heap reset to `s->heap_base`, `IR_EXPR_CELLS` minus `s->heap_base` when non-zero, and memory pages `(bytes + prog->heap_base + 65535u) >> 16`; `src/bound.c` needs no change. `test/gate.sh` turns the `dynParam` check positive and adds the `gov wasm:` block over 6 governed modules (5 `test/gov/ok-*.lang` plus `ok-chain.lang` + `dynParam`: plain and `--meter` builds, `wasm-validate`, min == max pages, `langc scan` 0 trap sites, 34 differential cases against `langc eval`, `NAME$cost` globals and `--meter` 0 over bound). All 21 U3 gate count lines and `build/fronttool` stay unchanged, `test/gate.sh` adds `gov wasm: 6 modules, 34 cases, 0 mismatches, 0 over bound`, and all 30 non-governed Wasm files (15 sources plain and `--meter`) are byte-identical (`ident rc 0`). Hashes: src/front/core.h c995d758, src/front/gov.h f33cc414, src/front/gov.c 86a9ffb3, src/front/eval.c e0841c94, src/front/lower.c 3cf9c615, src/ir.h 05f6fbe7, src/wasm.c c84622b7, test/gate.sh 23c2d63e. Row U5 stale host-doc sites: `docs/host/README.md:179-214` (Wasm layout: add Section 11 Data segment persistent governance slot at address 0..2231 before per-call scratch heap and `heap_base` reset/cells offset for governed modules), `docs/host/README.md:244-245` (add `gov wasm: 6 modules, 34 cases, 0 mismatches, 0 over bound` gate row), `docs/host/CAPABILITY.md` and `SPEC.md` (governed readers lower to Wasm via Section 11 slot; non-governed modules stay byte-identical).

U4b DONE (S5 session 9, 2026-12-02). New files: `src/wasm_frost.h` and `.c` implement a position-independent, zero-trap Wasm MVP RFC 9591 `FROST(secp256k1, SHA-256)` verifier core (`WF_FUNC_COUNT` = 21 functions: `sha256_block`, `sha256`, `xmd48`, parameterized Montgomery CIOS `fe_mul`, `fe_add`, `fe_sub`, `fe_copy`, `fe_select`, `fe_is_zero`, `fe_eq`, `fe_pow`, `fe_from_bytes`, `fe_to_plain`, `bytes_to_limbs`, `sc_from_wide`, Jacobian `secp_decompress`, `secp_double` (`dbl-2009-l`, a = 0), `secp_add` (`add-2007-bl`), `secp_mul` (256 fixed double-and-add steps), `secp_eq`, and `frost_verify`; emitter API `wf_types`, `wf_func_type`, `wf_code`, `wf_data`, `wf_test_module`). Field arithmetic uses 136-byte modulus records (`m`, `R^2`, `R^3`, `R`, `-m^-1 mod 2^32`) for `SECP256K1_FP` and `SECP256K1_FR` (reusable for S6 BN254). Fixed 8-aligned memory map: `WF_DATA_BYTES` = 0x360 constant blob (`MOD_FP`, `MOD_FR`, SHA-256 `K` and `H0`, `G` in Montgomery Jacobian form, curve `b = 7`, `EXP_SQRT = (p + 1) / 4`, `EXP_INV = p - 2`, `DST_CHAL`, `PLAIN_ONE`, `ZERO`), disjoint per-function scratch and IO buffers ending at `WF_MEM_BYTES` = 0x1B80, with length clamps `WF_MSG_MAX` = 1024 and `WF_SHA_MAX` = 1280 (covering 1187-byte XMD `b0` preimages). `Makefile` adds `src/wasm_frost.c` to `TARGET` and `FRONT_TOOL`; `src/wasm.c`, `src/ir.h` and `src/front/lower.c` are untouched. `test/fronttool.c` adds `--frost-wasm DIR` (layout assertions, standalone `frost.wasm` without imports, and 26 vectors with C positive controls: 11 SHA-256 vectors across NIST and pad edges up to 1024 bytes, RFC 9591 Appendix E.5 plus 3 deterministic signatures for message lengths 0, 1 and 1024, and 11 tamper refusals). `test/run-wasm.mjs` adds `--frost FILE VECTORS`, and `test/gate.sh` adds the `frost wasm:` block (`wasm-validate`, `wasm-objdump`, min == max pages, `langc scan` 0 trap sites, and node run). All 22 U4a gate lines and `build/fronttool` stay unchanged, `test/gate.sh` adds `frost wasm: 26 vectors checked, 11 refusals, 0 mismatches` (23 lines total), `langc scan` reports `count total 0` on `frost.wasm`, and all 30 non-governed Wasm files stay byte-identical (`ident rc 0`). Hashes: src/wasm_frost.h 855d17d5, src/wasm_frost.c d4987192, Makefile dc357ee5, test/fronttool.c f7848502, test/run-wasm.mjs 7333c4a4, test/gate.sh dcde50ad. Row U5 stale host-doc sites: `docs/host/README.md:244-245` (add `frost wasm: 26 vectors checked, 11 refusals, 0 mismatches` gate row), `docs/host/CAPABILITY.md` and `SPEC.md` (zero-trap Wasm MVP RFC 9591 verifier core in `src/wasm_frost.c`; standalone module passes `wasm-validate` and `langc scan` with 0 trap sites).

U4c DONE (S5 session 11, 2026-12-03). Design updated in `s5/u4c/U4c-design.md` before coding to record verified call depth `D = 6` (corrected from initial expectation 5 because `emit_secp_add` calls `WF_FN_SECP_DOUBLE` at `src/wasm_frost.c:1153`: `amend -> frost_verify -> secp_mul -> secp_add -> secp_double -> fe_mul`), exact worst-case step constants (`WF_DEC_STEPS = 517`, `WF_VERIFY_STEPS = 12845`, `WF_AMEND_COST = 13406`), resolved R1/R2/R4/R5, and the 15-row fixture matrix. `src/wasm_frost.h` adds the governed amend memory map (`WF_AM_MEM_BASE = 2232`, `WF_AM_BUF = 9272`, `WF_AM_PRE = 11496`, `WF_AM_MPRE = 13672`, `WF_AM_ST = 13800`, `WF_AM_CHASH = 13832`, `WF_AM_MSG = 13864`, `WF_AM_PT = 13896`, `WF_AM_HEAP = 13992`), 2224-byte packet ABI offsets (`WF_AM_OFF_*`), and cost/depth enums (`WF_DEC_STEPS`, `WF_VERIFY_STEPS`, `WF_AMEND_COST`, `WF_AMEND_DEPTH`); `src/wasm_frost.c` is untouched so the U4b standalone `frost.wasm` stays byte-identical (5783 bytes). `src/wasm.c` wires governed modules (`prog->heap_base != 0`): splits `prog->heap_base` (2232 slot bytes) from `heap_start()` (13992 for `Sink.heap_base` and `part_memory`), extends Section 11 active data segment 0 to 3096 bytes (`2232 + WF_DATA_BYTES`, no DataCount id 12), emits the 21 `wf_code` functions and zero-trap `part_amend` (`() -> (i64, i64)`), exports `amend`, immutable i32 `amend_buf` (9272), and immutable i64 `amend$cost` (13406) with `$`-prefixed clash names when an entry is named `amend` or `amend_buf`. `part_amend` runs `$steps := 1`, `env.budget_left` check returning `(2, 13406)`, checks c1..c6 (`(1, 1..6)`), `secp_decompress` (`(1, 7)`), streamed `sha256_block` canonical `constitution_hash` (supporting up to 64 params / 2155 B / 34 blocks with dynamic `+nb` metering) and `amend_msg` (2 blocks), `frost_verify` against the current slot group key (`(1, 8)`), and atomic slot commit (leaving `GOV_W_RULESETS` intact, byte-reversing active BE params into limb-LE, zeroing inactive params) returning `(0, next_epoch)`. `src/main.c` appends `amend steps=13406 heap=0 depth=6` (or `$amend` on clash) to `langc cost` for governed programs. `test/fronttool.c` adds `check_amend_layout` asserting all offsets, 8-alignment, packet ABI, and step/depth derivations. `test/gov/amend/amend-rows.txt` (generated by `s5/u4c/u4c_fixtures.sh`) holds 15 deterministic rows on `test/gov/ok-genesis.lang` (4 accepted: ruleset+multi-limb param update, G1->G2 rekey with param shrink zeroing, G2 epoch+2 accept, and tight pc=64 accept at exact budget 13406; 11 refusals covering G1-after-rekey, skip, replay, t<=n/2, t<2, t>n, n>64, bad ruleset, pc>64, off-curve group key, and underfunded budget 13405, verifying all 4 readers unchanged after every refusal). `test/run-wasm.mjs` adds `--amend MODULE ROWS [--meter]` (verifying immutable globals, stateful persistence, 0 over bound on all rows, and exact `$steps == amend$cost` on the tight pc=64 row). `test/gate.sh` keeps `cost globals: 15 modules, 68 entries checked` on the 15 non-governed modules (while `gov wasm:` validates `amend$cost` against `langc cost` on all 6 governed modules plain and `--meter`) and adds the `amend:` block after `frost wasm:`. All 23 U4b gate lines and `build/fronttool` stay unchanged, the 24th gate line is `amend: 15 rows checked, 11 refusals, 0 mismatches, 0 over bound`, `wasm-validate` and `langc scan` (`count total 0`) pass plain and `--meter` (including clash spot-check), and all 30 non-governed Wasm binaries stay byte-identical (`ident rc 0`). Hashes: src/wasm_frost.h d4aa6ac7, src/wasm.c d57daa91, src/main.c e31a93c1, test/fronttool.c 1d55408c, test/run-wasm.mjs fede4c38, test/gate.sh b7984eba, test/gov/amend/amend-rows.txt c52d5409. Row U5 stale host-doc sites: `docs/host/README.md:179-214,242-245` (governed Wasm memory map 0..13992, `amend`/`amend_buf`/`amend$cost` exports and `$`-clash rule, 2224-byte packet ABI, refusal codes `(1, 1..8)` and `(2, 13406)`, `langc cost` `amend steps=13406 heap=0 depth=6`, `run-wasm.mjs --amend`, and 24th gate row `amend: 15 rows checked, 11 refusals, 0 mismatches, 0 over bound`), `docs/host/CAPABILITY.md`, `SPEC.md`, `formers/tcc-wasm.md`, `probe/CAPABILITY.md`, and `domain/README.md`.

U5 DONE (S5 s12 and s13, 2026-12-03, claude9; main-loop hand build). `bylaw-lang-work/s5/u5/u5_apply.py` (fail-closed anchors, backups in `s5/u5/pre/`) updated the 6 host documents in one step (Q-S3-11 (a)): `docs/host/README.md` (governance readers and keywords, `REFUSE_GOV` row G1 to G12, `langc frost` command, `amend` cost line, a new Governance section with the 2224-byte packet ABI, refusal codes `(1, 1..8)` and `(2, 13406)`, the `amend`, `amend_buf` and `amend$cost` exports and the `$`-clash rule, a governed Wasm layout bullet for the memory map 0..13992, and 5 new gate rows), `SPEC.md` (opt-in constitution chain, `REFUSE_GOV` row, `govEpoch`/`govRuleset`/`govParam` row, governed module paragraph, S5 gate sentence, O3, O4 and O5 done, status line), `docs/host/CAPABILITY.md` (governance limits, non-IR `amend` at depth 6 and bound 13406, S5 measured numbers), `probe/CAPABILITY.md` (consequence 6), `formers/tcc-wasm.md` (`REFUSE_GOV` mutants, governance paragraph) and `domain/README.md` (keep domain names apart from the governance names). One hand fix after the source check: the `langc cost` `$amend` clash covers `amend` and `amend_buf` (`src/main.c:166-168`). Gate (`s5/u5/u5-gate.sh`): apply rc 0, 0 non-ASCII bytes, 0 stale lines, `make -B build`, `make check-clang`, `sh test/gate.sh`, `sh test/review.sh` and `build/fronttool` EXIT 0, the 24 gate lines equal `s5/u4c/g1.txt`, the `build/fronttool` lines unchanged, `design/DESIGN.md` untouched.

S5 CLOSE (2026-12-03). U1 to U5 DONE: SHA-256 and secp256k1 in C (U1), RFC 9591 `FROST(secp256k1, SHA-256)` and `langc frost` (U2), the `constitution` and `amendment` chain check with `REFUSE_GOV` and the `eval` readers (U3), the governed Wasm readers over the Section 11 slot (U4a), the standalone zero-trap Wasm verifier (U4b), the `amend` export (U4c) and the host documents (U5). Gate: 24 count lines GREEN, 0 trap sites, non-governed Wasm modules byte-identical. The USER commits S5. S6 follows.

The S5 row of the slice table closes in two halves: U2 closes the RFC
9591 vectors, U3 closes the bad-chain refusals, and U4a to U4c deliver
the Wasm `amend` export and embedded zero-trap verifier (T4, Q-S1-4 (a),
Q-S5-2 (a)). Each unit that makes a host text stale records the site in
its DONE note for row U5.

### S6 units (hand build, USER ruling 2026-12-03)

S6 base (2026-12-03). S5 was committed and pushed as `4180992` on
`f88141a` (`S5: offline t-of-n FROST self-amending governance`). Its
tree is `ca7fa834` (`ca7fa83474dc94480db417e000c9096d7ffd7b09`), not the
pre-review staged tree `242b8a6a`: the commit adds the S5 `oo` review
fixes across 11 files (+86/-52): `docs/PLAN.md` (+1/-1),
`docs/host/README.md` (+8/-4), `src/front/check.c` (+17/-4),
`src/front/core.h` (+1/-1), `src/front/eval.c` (+3/-3),
`src/front/frost_cli.c` (+11/-6), `src/front/lower.c` (+1/-6),
`src/wasm.c` (+9/-3), `src/wasm_frost.c` (+7/-8), `test/gate.sh`
(+22/-4) and `test/run-wasm.mjs` (+6/-12). S6 builds on `4180992`. U1
measures the 24 base gate count lines of `4180992` before its first
edit.

The rulings are O9 / Q-S1-9 (a) (BN254 G1 bLSAG in C), Q-S2-4 (a)
(checked `G1`, total `ecAdd`, `ecMul` and `zkHpAt`, `Option` from
`zkSignAt`, `Flag` from `zkVerifyAt`), Q-S3-15 (a) (S6 owns the Wasm
lowering of `hash`, the `G1` operations, `ecAdd`, `ecMul` and the four
`zk` operations, lifting `REFUSE_WORD`), T5 (neutral Wasm host with one
import `env.budget_left`), T6 and section 5 (full ERC-3643 Wasm export
surface: `canTransfer`, `transferred`, `created`, `destroyed`,
`isVerified`, `issue`, `register` and `amend`), Q-S4-1 (a) to Q-S4-5
(a), Q-S5-2 (a) (reusable `fe_*` and `ec0_*` Wasm MVP helpers), and
Q-S6-1 to Q-S6-7 (section 13), each (a). Each unit keeps `make -B
build`, `make check-clang`, `sh test/gate.sh`, `sh test/review.sh` and
`build/fronttool` EXIT 0, the differential grid at 0 mismatches, `langc
scan` at 0 trap sites, `--meter` at 0 over bound, and all 30 existing
non-governed S4 Wasm modules byte-identical.

| Unit | Content | C lines (est.) | Rows |
|---|---|---|---|
| U1 DONE | Shared `fe_*` and `ec0_*` Wasm crypto core, Keccak-256 and BN254 G1 primitives (Q-S6-1 (a), Q-S6-2 (a)): share the parameterized Montgomery CIOS `fe_*` and `a = 0` Jacobian `ec0_*` emitters of `src/wasm_frost.c` (adding `fe_lt`, `fe_neg`, `blsag_reduce` mod `BN254_FR`, `BN254_FP`/`BN254_FR` 136-byte modulus records, `b = 3` and `G = (1, 2)`), add zero-trap Wasm MVP Keccak-256 (`keccak_hash2` over 64 big-endian bytes matching `src/front/keccak.c`), `bn254_on_curve` (`g1Of`), `bn254_to_affine` (`fe_pow(..., p - 2)`), `bn254_add`, `bn254_mul`, `bn254_hp_at` (`BLSAG_HP_TRIES = 256` loop matching `src/front/blsag.c`), and standalone `bn254_test_module` in `src/wasm_bn254.h`/`.c` (`build/fronttool --bn254-wasm DIR`) | 550 | base 24 count lines of `4180992` measured first; `bn254.wasm` passes `wasm-validate`, `wasm-objdump`, min == max pages, `langc scan` (0 trap sites) and `node test/run-wasm.mjs --bn254` against C-controlled vectors (Keccak-256, `g1Of` valid/infinity/off-curve/`>= p`, `ecAdd`, `ecMul` 0/1/2/3/`r-1`/`r`/`> r`, `zkHpAt`); S5 `frost wasm: 26` and `amend: 15` stay GREEN; new count line `bn254 wasm: N vectors checked, M refusals, 0 mismatches` |
| U2 DONE | Zero-trap Wasm MVP bLSAG core (`zkKey`, `zkSignAt`, `zkVerifyAt`) in `src/wasm_bn254.c` (O9, Q-S1-9 (a), Q-S6-1 (a), Q-S6-2 (a)): emit `blsag_key`, `blsag_digest`, `blsag_challenge`, `blsag_nonce`, `blsag_link`, `blsag_sign_at` (ring `1 <= n <= 28`, deterministic nonces, `n + 3` output words or failure flag) and `blsag_verify_at` (ring `1 <= n <= 28`, infinity and off-curve key image refusal, `s_i < r`, chain close `c_(n+1) == c_1`, 0 traps, fixed scratch memory); extend `build/fronttool --bn254-wasm` and `test/run-wasm.mjs --bn254` with C-controlled `blsag.c` vectors | 450 | `bn254.wasm` passes `wasm-validate` and `langc scan` (0 trap sites); `bn254 wasm:` grows to cover `zkKey`, `zkSignAt` (including `test/restrict/zk.lang` `sigA` exact words, rings 1/2/4/28, signer not in ring, bad key, empty and > 28 rings) and `zkVerifyAt` (accept, tampered msg/ctx/ring order/length, infinity and off-curve key image, `s_i >= r`) with 0 mismatches; prior 24 gate lines and 30 S4 Wasm modules unchanged |
| U3 DONE | IR crypto intrinsics, lowering of all 11 `REFUSE_WORD` ops, weighted cost/heap/depth bounds and Wasm wiring (Q-S3-15 (a), Q-S6-3 (a), Q-S6-5 (a)): add `IR_STMT_CRYPTO` (`HASH`, `G1_OF`, `EC_ADD`, `EC_MUL`, `ZK_KEY`, `ZK_HP_AT`, `ZK_SIGN_AT`, `ZK_VERIFY_AT` with optional static ring bound) and `IrProgram.uses_bn254` in `src/ir.h`; lower `hash`, `g1Gen`, `g1X`, `g1Y`, `g1Of`, `ecAdd`, `ecMul`, `zkKey`, `zkHpAt`, `zkSignAt` and `zkVerifyAt` in `src/front/lower.c` (`G1` as 2-word pair `[0, ptr_x, ptr_y]`; remove `word_refused` / `REFUSE_WORD`, moving unapplied ops to `REFUSE_RUNTIME_CLOSURE`); add constant worst-case heap bounds, weighted `fe_mul` + `keccak_perm` cost ticks and exact call depth `D` (T-9) in `src/bound.c` and `src/main.c`; emit shared `fe_*`/`ec0_*` + BN254/Keccak/bLSAG code and Section 11 data on demand in `src/wasm.c` (unifying cleanly with S5 governance when both are present, with `--meter` support); add `test/ir/crypto.lang` and `test/ir/zk-wasm.lang` scalar wrapper fixtures | 500 | `test/ir/crypto.lang`, `test/ir/zk-wasm.lang`, `test/restrict/hash.lang`, `test/restrict/bn254.lang` and `test/restrict/zk.lang` scalar entries lower, pass `wasm-validate`, min == max pages, `langc scan` (0 trap sites), differential grid against `langc eval` (0 mismatches), `NAME$cost`, `env.budget_left` underfunded checks and `--meter` (0 over bound); `REFUSE_WORD` gone; 30 S4 Wasm modules byte-identical; new count line `crypto wasm: N modules, M cases, 0 mismatches, 0 over bound` |
| U4 DONE | Lowering `OP_ENTRY_ELIM` (lifting `REFUSE_ENTRY`) and bounded `Map K V` (`OP_KMAP_OF`, `OP_KMAP_GET`, `OP_KMAP_SET`, lifting `REFUSE_MAP`) (Q-S6-4 (a)): lower `entry f r u e` via a 3-arm `IR_STMT_SWITCH` in `src/front/lower.c` (removing `entry_refused` / `REFUSE_ENTRY`); lower `Map K V` in `src/ir.h`, `src/front/lower.c`, `src/bound.c` and `src/wasm.c` using per-call scratch overlay nodes (uniform 32-byte key/value slots, set-to-zero removal, bounded walk via static set count / `IR_EXPR_CELLS`, plus optional base-table fallback hook for U5) | 380 | `test/ir/entry.lang` turns positive (replaces `REFUSE_ENTRY` check in `test/gate.sh`); new `test/ir/maps.lang` and `test/restrict/maps.lang` scalar entries lower and pass `wasm-validate`, `langc scan` (0 trap sites), differential grid (0 mismatches across missing keys, overwrites, set-to-zero delete and Nat/Flag/U256/Addr keys and values), `NAME$cost` and `--meter` (0 over bound); type-check `REFUSE_MAP` rows (`map-key.lang`, `map-value.lang`) stay intact; 30 S4 Wasm modules byte-identical |
| U5 DONE | Stateful ERC-3643 contract ABI on Wasm and governed reference module `examples/erc3643.lang` (T5, T6, section 5, Q-S6-4 (a), Q-S6-6 (a)): extend `entry_of` (`src/front/check.c`) and lowering/back-end (`src/front/lower.c`, `src/ir.h`, `src/bound.c`, `src/wasm.c`, `src/main.c`) for opt-in stateful programs (`state State` + `def init : State`): persistent `State` slot in fixed linear memory (Section 11 Data segment before per-call scratch heap, coexisting with the S5 governance slot and crypto constants), immutable `env_buf` (104 B) and `out_buf` globals (with `$`-clash naming), bounded `MAP_CAP = 64` persistent map tables per map field with atomic pre-checked commit returning typed `(1, code)` if full (zero traps), views `(env : Env) -> (s : State) -> ... -> Scalar` reading without mutating, hooks returning `Entry (Prod State (List Out))` committing on `ok` and serializing `Out` events to `out_buf` (`(0, event_count)`) while leaving `State` untouched on `refused`/`underfunded`; add governed `examples/erc3643.lang` exporting all 8 section 5 entries (`canTransfer`, `transferred` with `Broken` on forced transfer, `created`, `destroyed`, `isVerified`, `issue`, `register`, `amend`) backed by `govRuleset`/`govParam`; add `--erc3643` stateful scenario runner in `test/run-wasm.mjs` and `test/gate.sh` | 550 | `examples/erc3643.lang` builds plain and `--meter`, exports all 8 section 5 entries + `memory` + `env_buf` + `out_buf` + `amend_buf` + all `NAME$cost` globals, passes `wasm-validate`, min == max pages and `langc scan` (0 trap sites); end-to-end stateful Wasm scenario (mint, caps, lock-up, `issue`, bLSAG `register`, replay/bad-sig/wrong-class refusal, `isVerified` before/after expiry, forced `transferred` emitting `Broken`, `destroyed`, live FROST `amend` updating caps/bound/ruleset, underfunded refusal and `MAP_CAP` refusal leaving state unchanged) matches `langc eval` with 0 mismatches and 0 over bound; new count line `erc3643 wasm: N steps checked, M refusals, 0 mismatches, 0 over bound`; 30 S4 Wasm modules byte-identical |
| U6 DONE | Host documents in one step (as Q-S3-11 (a)): `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`, `formers/tcc-wasm.md`, `domain/README.md`: O9 done, `REFUSE_WORD` and `REFUSE_ENTRY` removed, `Map K V` lowering and `MAP_CAP`, BN254/Keccak/bLSAG Wasm crypto core and weighted cost/depth model, stateful ERC-3643 ABI (`env_buf`, `out_buf`, persistent `State`, all 8 exports), `examples/erc3643.lang`, updated gate count lines; wide host `rg` and ASCII check. Then the S6 close | 0 | 0 stale doc lines; 0 non-ASCII bytes; gate GREEN |

The S6 row of the slice table closes across U1 to U5: U1 to U3 lift
`REFUSE_WORD` and run the BN254 G1 and bLSAG credential operations on
Wasm (O9, Q-S1-9 (a), Q-S3-15 (a)), while U4 and U5 deliver `Map K V`,
`OP_ENTRY_ELIM`, persistent `State` and the full 8-export ERC-3643
governed module under T5 and T6. Each unit that makes a host text stale
records the site in its DONE note for row U6.

U1 DONE (S6 session 3, 2026-12-03). Shared Wasm emitter helpers moved from `src/wasm_frost.c` into new `src/wasm_emit.h` as `static inline` (with `i64.load/store/or/xor/shl/rotl` accepted by `src/scan.c`), and `fill_mod_record` exposed as `wf_fill_mod_record` in `src/wasm_frost.h`; all 21 WF function bodies in `src/wasm_frost.c` keep their exact emitted bytes, with WF 16..19 aliased as `WB_FN_EC0_DOUBLE/ADD/MUL/EQ` in new `src/wasm_bn254.h`. New `src/wasm_bn254.c` emits the 10-function BN block (`WB_FUNC_COUNT = 10`: `keccak_f`, `keccak_hash2`, `fe_lt`, `fe_neg`, `blsag_reduce` with 6 fixed conditional subtractions, `bn254_on_curve`, `bn254_to_affine`, `bn254_add`, `bn254_mul`, `bn254_hp_at` with `BLSAG_HP_TRIES = 256`; emitter API `wb_types`, `wb_func_type`, `wb_code`, `wb_data`, `wb_test_module`) over a fixed 8-aligned memory map (`WB_DATA_BYTES = 0x290` holding `BN254_FP`/`BN254_FR` 136-byte modulus records, `b = 3` Mont, `G = (1, 2)` Jacobian Mont, `(p + 1) / 4`, `p - 2`, and Keccak `RC[24]`; disjoint scratch and IO to `WB_MEM_BYTES = 0x858`; standalone `WB_TEST_BASE = 0x1B80`, 1 fixed page, 9210 bytes). `Makefile` links `src/wasm_bn254.c` into `FRONT_TOOL` (`src/ir.h`, `src/front/lower.c`, `src/bound.c`, and `src/wasm.c` untouched). `test/fronttool.c` adds `check_wb_layout` and `--bn254-wasm DIR` (40 C-controlled vectors: 6 Keccak-256 `hash2`, 6 `blsag_reduce`, 8 `bn254_on_curve` with 5 refusals, 6 `bn254_add`, 9 `bn254_mul` including 0/1/2/3/`r-1`/`r`/`r+1`/`2^256-1`/infinity, and 5 `bn254_hp_at`); `test/run-wasm.mjs` adds `--bn254 FILE VECTORS`; `test/gate.sh` adds the `bn254 wasm:` block. All 24 base gate lines of `4180992` (including `frost wasm: 26`, `amend: 15`, `amend$cost = 13406`, depth 6) and `build/fronttool` stay GREEN, `test/gate.sh` grows 24 -> 25 lines with `bn254 wasm: 40 vectors checked, 5 refusals, 0 mismatches`, `langc scan` reports `count total 0` on `bn254.wasm`, and byte identity holds across all 30 non-governed S4 modules, all governed modules, and `frost.wasm` (before=41 after=41 ng=30 gov=10 frost=1 post_ok=0, `ident rc 0`). Hashes: src/wasm_emit.h 351a0086, src/wasm_bn254.h 38e45770, src/wasm_bn254.c 0f60dee7, src/wasm_frost.h 2e61d3b8, src/wasm_frost.c 3e08969d, Makefile d46e253c, test/fronttool.c 6b937a59, test/run-wasm.mjs 99267ef3, test/gate.sh 2671002a. Row U6 stale host-doc sites: `docs/host/README.md:226,340` (mention `build/fronttool --bn254-wasm DIR`, `test/run-wasm.mjs --bn254`, and add the `bn254 wasm:` gate table row, 24 -> 25 count lines), `docs/host/CAPABILITY.md:104` (standalone `bn254.wasm` / `--bn254-wasm DIR` zero-trap Keccak-256 and BN254 G1 core in `src/wasm_bn254.c`).

U2 DONE (S6 session 5, 2026-12-03). Extended `src/wasm_bn254.h` and `src/wasm_bn254.c` with the 7 zero-trap Wasm MVP bLSAG functions (`WB_FUNC_COUNT = 17`: `WB10 blsag_key`, `WB11 blsag_digest`, `WB12 blsag_challenge`, `WB13 blsag_nonce`, `WB14 blsag_link`, `WB15 blsag_sign_at`, `WB16 blsag_verify_at`; no `i32.rem_u` or trap opcodes; `mod n` by compare/subtract). Added `WB_OFF_BLSAG_TAG = 0x290` populated from the C constant `BLSAG_TAG` (`WB_DATA_BYTES = 0x2B0`), disjoint bLSAG scratch (`BK`, `CH`, `NC`, `LK`, `SG`, `HB`, `CB`), and test IO buffers (`IO_W`, `IO_M`, `IO_RING`, `IO_SIG`) to `WB_MEM_BYTES = 0x21B8` (standalone `WB_TEST_BASE = 0x1B80`, total `0x3D38`, 1 fixed page, 14 exports, 10727 bytes; `src/wasm_emit.h`, `src/wasm_frost.h`/`.c`, `Makefile`, `src/ir.h`, `src/front/lower.c`, `src/bound.c`, and `src/wasm.c` untouched). Extended `test/fronttool.c` (`check_wb_layout` across all 31 ranges and 8 IO offsets; 41 new C-controlled `blsag.c` vectors with C self-checks against `test/restrict/zk.lang` `k0Row..k2Row` and `sigA` `c1A`/`s0A`/`s1A`, covering `key`, `digest`, `challenge`, `nonce`, `link` with raw `c >= r`, `sign` ok for rings 1/2/4/28 and 6 failure cases leaving `sig` untouched, `verify` accept for rings 1/2/4/28, 8 reject cases including infinity key image and `s_i >= r`, and 4 trap cases including off-curve/non-canonical key image and bad ring sizes), `test/run-wasm.mjs` (`--bn254` 8 IO offsets and 7 bLSAG vector kinds), and `test/gate.sh` (`bn254 wasm:` line). All 25 gate lines stay GREEN (`bn254 wasm: 81 vectors checked, 23 refusals, 0 mismatches`, `frost wasm: 26`, `amend: 15`, `amend$cost = 13406`, depth 6, `gate: 0 failures`), `make -B build`, `make check-clang` (0 warnings), `sh test/review.sh`, and `build/fronttool` pass, `langc scan` reports `count total 0` on `bn254.wasm`, and byte identity holds across all 41 baseline binaries (before=41 after=41 ng=30 gov=10 frost=1 post_ok=0, `ident rc 0`). Hashes: src/wasm_emit.h 351a0086, src/wasm_bn254.h f6c6945b, src/wasm_bn254.c 3a29312f, src/wasm_frost.h 2e61d3b8, src/wasm_frost.c 3e08969d, Makefile d46e253c, test/fronttool.c 179e9fb4, test/run-wasm.mjs d9040b52, test/gate.sh 1b3b6338. Row U6 stale host-doc sites (delta on U1): `docs/host/README.md:226,340` (`bn254 wasm: 81 vectors checked, 23 refusals, 0 mismatches`), `docs/host/CAPABILITY.md:104` (standalone `bn254.wasm` / `--bn254-wasm DIR` covers Keccak-256, BN254 G1, and bLSAG `zkKey`/`zkSignAt`/`zkVerifyAt` in `src/wasm_bn254.c`).

U3 DONE (S6 session 6, 2026-12-03). Linked `src/wasm_bn254.c` into `build/langc` in `Makefile`; added `WB_COST_*` (`fe_mul` + `keccak_perm`: hash=1, g1Of=5, ecAdd=538, ecMul=6408, zkKey=1, zkHpAt=132355, zkSignAt=158001+(n-1)*159078, zkVerifyAt=4+n*159072) and exact static call depths `WB_DEPTH_*` (3, 3, 5, 6, 4, 4, 8, 8) in `src/wasm_bn254.h`; added `IrCryptoOp`, `IR_STMT_CRYPTO` (with optional static `ring_bound` 1..28), `IrFunc.depth`, and `IrProgram.uses_bn254` in `src/ir.h`. Lowered all 11 crypto ops (`hash`, `g1Gen`, `g1X`, `g1Y`, `g1Of`, `ecAdd`, `ecMul`, `zkKey`, `zkHpAt`, `zkSignAt`, `zkVerifyAt`; `G1` as `[0, ptr_x, ptr_y]`; `word_refused` / `REFUSE_WORD` removed, unapplied ops moved to `REFUSE_RUNTIME_CLOSURE`) in `src/front/lower.c`; added constant worst-case heap bounds, weighted ticks, and `ir_call_depth` in `src/bound.h`/`.c` and `depth=%u` printing in `src/main.c`. Wired unified `(gov, bn)` code, Section 11 data, and linear-memory layout (`wf_mbase`, `bn_mbase`, `heap_start`: 0 / 13992 / 15672 / 22624), zero-trap `emit_crypto` (ring unpack <= 28, exact `n+3` sig unpack, 3-way verdict -> `Flag`, `zkHpAt` `(0,0)` fallback, `--meter` with dynamic runtime `n` ticks) in `src/wasm.c` (`src/wasm_emit.h`, `src/wasm_frost.h`/`.c`, `src/wasm_bn254.c`, `test/fronttool.c`, and `test/run-wasm.mjs` untouched). Added `test/ir/crypto.lang`, `test/ir/zk-wasm.lang`, and the `crypto wasm:` block in `test/gate.sh` (5 fixtures, depth pins 3/4/5/6/8, underfunded budget checks, `NAME$cost`, `--meter`, unified `gov+bn254` module with live `--amend`, and unapplied `hash` `REFUSE_RUNTIME_CLOSURE` check). All 26 gate lines stay GREEN (25 prior lines unchanged + `crypto wasm: 5 modules, 236 cases, 0 mismatches, 0 over bound`, `gate: 0 failures`), `make -B build`, `make check-clang` (0 warnings), `sh test/review.sh`, and `build/fronttool` pass, `langc scan` reports `count total 0` on all 10 crypto Wasm binaries, `rg -c REFUSE_WORD src test` is 0, and byte identity holds across all 41 baseline binaries (before=41 after=41 ng=30 gov=10 frost=1 post_ok=0, `ident rc 0`). Hashes: Makefile ff8673bf, src/wasm_emit.h 351a0086, src/wasm_frost.h 2e61d3b8, src/wasm_frost.c 3e08969d, src/wasm_bn254.h d6c2fc52, src/wasm_bn254.c 3a29312f, src/ir.h 9aa1d8d9, src/bound.h 8bfcd233, src/bound.c 54a3607c, src/main.c 5f6bd267, src/front/lower.c b48d4866, src/wasm.c 48b8ba59, test/fronttool.c 179e9fb4, test/run-wasm.mjs d9040b52, test/gate.sh b2439f42, test/ir/crypto.lang 8ec3d2ac, test/ir/zk-wasm.lang 7a92261f. Row U6 stale host-doc sites (delta on U2): `SPEC.md:216` (`REFUSE_WORD` removed; G1, `hash`, EC and zk lower to Wasm), `docs/host/CAPABILITY.md:104,127` (`REFUSE_WORD` removed; Wasm lowering of all 11 crypto ops, weighted `fe_mul` + `keccak_perm` ticks and exact call depth `D`), `docs/host/README.md:226,242,340` (`REFUSE_WORD` removed, `crypto wasm: 5 modules, 236 cases, 0 mismatches, 0 over bound`, 25 -> 26 count lines).

U4 DONE (S6 session 8, 2026-12-03; design in S6 session 7). Lowered `OP_ENTRY_ELIM` (`entry f r u e`) via `three_cases` (3-arm `IR_STMT_SWITCH` over tags 0/1/2 with 1 field each; `entry_refused` and `REFUSE_ENTRY` removed; unapplied `entry` stays on `REFUSE_RUNTIME_CLOSURE`) and lowered bounded `Map K V` (`OP_KMAP_OF`, `OP_KMAP_GET`, `OP_KMAP_SET`; `map_refused` removed from `src/front/lower.c`, unapplied `mapGet`/`mapSet` moved to `REFUSE_RUNTIME_CLOSURE`, while type-check `REFUSE_MAP` in `src/front/check.c` and `test/check/expect.txt` stays intact). Recorded deviations from the U4 row text: (D2) because key type `K` is not visible in `lower.c` (and lambda-bound keys in a fold have no binder type in `Value`), added `KMAP_KEY_SCALAR` (0) / `KMAP_KEY_WORD` (1) in `src/front/core.h`, set `inst` from `t->args[0]` in `src/front/check.c` `kmap_access` (`Flag` is not a legal `K`; only `Nat`, `U256`, `Addr` are legal `K`, while `V` allows `Nat`, `Flag`, `U256`, `Addr`), and threaded `inst` through `src/front/eval.c` `reduce_kmap_get`/`reduce_kmap_set`/`blocked` (`quote_op` already copies `inst`); (D8) no new IR kind or emitter change was needed, so `src/ir.h`, `src/bound.c` and `src/wasm.c` remain unchanged from U3 (`IR_EXPR_CELLS`-fuelled `WHILE` and `IR_STMT_ALLOC` bounds cover map walks and `--meter` with 0 over bound). Representation (D3..D7, Fix1): uniform 9-word (72-byte) per-call scratch overlay nodes `[next, k0..k3, v0..v3]` with empty map `0` and live node handle `addr + 1` (so address `0` at `heap_base == 0` in non-governed modules never collides with empty map `0`; `kmap_get` loads from `cur - 1` and on hit yields `LOAD(hit - 1, 5)` for scalar `V` or `hit + 39` for word `V`), O(1) push overwrite and set-to-zero shadowing matching `eval.c`, and isolated `kmap_miss` hook (D7) ready for U5 persistent base-table probes. Fixtures and gate: `test/ir/entry.lang` turned positive (`entryOf`, `entryAll`, `entryWord`), added `test/ir/maps.lang` (10 entries covering empty, literal, overwrite, set-to-zero delete, all 3 key sorts, all 4 value sorts, lambda-bound `U256` key in `fold`, and `flagIf` map branch), appended `probe` and `aProbe` to `test/restrict/maps.lang`, and added the `map wasm:` block (plus unapplied `mapGet`/`entry` closure checks) in `test/gate.sh`. Updated V9 host-doc lines that became false in `SPEC.md`, `docs/host/README.md`, and `docs/host/CAPABILITY.md`. All 27 gate lines are GREEN (26 prior U3 lines identical + `map wasm: 3 modules, 457 cases, 0 mismatches, 0 over bound`, `gate: 0 failures`), `make -B build`, `make check-clang` (0 warnings), `sh test/review.sh`, and `build/fronttool` pass, `langc scan` reports `count total 0` on all 6 U4 Wasm binaries, `rg -c REFUSE_ENTRY src test SPEC.md docs/host` is 0, `rg -c REFUSE_MAP src/front/lower.c` is 0 (check.c=2, expect.txt=2), and byte identity holds across all 51 pre-U4 binaries (before=51 after=51 ng=30 gov=10 cr=10 frost=1 post_ok=0, `ident rc 0`). Hashes: Makefile ff8673bf, SPEC.md 1e80aac6, docs/host/README.md e7e01157, docs/host/CAPABILITY.md d27bc000, src/wasm_emit.h 351a0086, src/wasm_frost.h 2e61d3b8, src/wasm_frost.c 3e08969d, src/wasm_bn254.h d6c2fc52, src/wasm_bn254.c 3a29312f, src/ir.h 9aa1d8d9, src/bound.h 8bfcd233, src/bound.c 54a3607c, src/main.c 5f6bd267, src/front/core.h 791e8946, src/front/check.c b1b5b2ab, src/front/eval.c 6cf550ac, src/front/lower.c 8abe2e03, src/wasm.c 48b8ba59, test/fronttool.c 179e9fb4, test/run-wasm.mjs d9040b52, test/gate.sh 3611f567, test/ir/crypto.lang 8ec3d2ac, test/ir/zk-wasm.lang 7a92261f, test/ir/entry.lang 14fc401e, test/ir/maps.lang f0f2e850, test/restrict/maps.lang 24ac3663. Row U6 remaining host-doc sites: add `map wasm:` gate table row in `docs/host/README.md` (26 -> 27 lines), finalize `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`, `formers/tcc-wasm.md`, and `domain/README.md` across all of S6.

U5 DONE (S6 session 10, 2026-12-04; design in S6 session 9, V1..V12 resolved in S6 s10). Implemented the opt-in stateful ERC-3643 contract ABI on Wasm for programs declaring `state State` and `def init : State`, and added the governed reference module `examples/erc3643.lang` exporting all 8 section 5 entries (`canTransfer`, `transferred`, `created`, `destroyed`, `isVerified`, `issue`, `register`, `amend`) plus `memory`, `env_buf`, `out_buf`, `amend_buf`, and all 8 `NAME$cost` globals (plus `$steps` with `--meter`). Front end (`src/front/check.h`, `src/front/check.c`): added `ContractKind` (`CONTRACT_NONE`, `CONTRACT_VIEW`, `CONTRACT_HOOK`) and `RESULT_HOOK` for `(env : Env) -> (s : State) -> ... -> Scalar | Entry Scalar | Entry (Prod State (List Out))` while keeping `EntryKind` as the 4 scalar kinds (DV6); `eval_command` ignores `entry.contract != CONTRACT_NONE` so `test/restrict/mirror.lang` and `rules.lang` stay untouched as S1-S5 eval regressions, while `lower_program` exports only contract entries when stateful so internal scalar helpers are never exported. IR, bounds and Wasm (`src/ir.h`, `src/bound.c`, `src/front/lower.c`, `src/wasm.c`): added `IR_OP_AND` (`i64.and`, `op_bound = smaller(a, b)`) and `IR_STMT_STORE` (`store(addr, word) := val`) emitted only for stateful programs (DV5); unified `(gov, bn, state)` linear-memory layout at `S = align8(heap_start_old)` (`22624` for `erc3643`: `env_buf` 104 B at `22624`, `out_buf` 8448 B at `22728` for `OUT_CAP = 16` x `OUT_REC = 528` B supporting `0..16` event fields (DV8), `state_slot` 40 B at `31176` (`holders` 32 B + commit serial 8 B), 10 persistent `MAP_CAP = 64` map tables of 4616 B each = 46160 B at `31216`, `heap_start = 77376`, total 2 fixed Wasm pages `initial=2 max=2`); Section 11 segment 2 starts at `state_slot` (`31176`) with compile-time serialized `def init : State` (DV8); `env_buf` and `out_buf` immutable `i32` globals with `$`-clash naming (`langc abi` stays IR entries only per DV4, matching `gate.sh:203`). Map lookup and commit: persistent roots use handle `table_j + 2` (scratch overlay `addr + 1`, empty `0`), `kmap_miss` probes 64-entry persistent tables and copies `KMAP_KEY_WORD` hits to a fresh 32 B scratch block (DV7; prologue also copies `U256`/`Addr` state scalars to scratch); `hook_commit_return` hoists `L_fuel := IR_EXPR_CELLS` once at `loops == 0` (DV5), prechecks `List Out` length `<= 16` (else `(1, 65)` `OUT_FULL`) and non-zero live keys `<= 64` per map (DV1, else `(1, 64)` `MAP_FULL`) with zero persistent writes on refusal, runs map deletions before upserts so a 64/64 full table swapping one key out and another in succeeds in one hook (DV5), updates scalars + serial, serializes `Out` events to `out_buf`, and returns `(0, event_count)`. Reference contract (`examples/erc3643.lang`): 2-of-3 RFC 9591 FROST constitution (`rulesets 2`, `govParam 0..4` = `pCapN`, `pCapCN`, `pLockD`, `pRegD`, `bound` per DV3; `govRuleset` 0 Reg S vs 1 verified-global; `transferred` commits forced transfers and emits `Broken`), `obligations = 0`, costs `canTransfer` 12570/3072/d1, `transferred` 6408525/4536/d1, `created` 827661/1176/d1, `destroyed` 483750/800/d1, `isVerified` 403/64/d1, `issue` 298980/624/d1, `register` 5940922/1912/d8, `amend` 13406/0/d6. Fixtures and gate (`test/erc3643/`, `test/run-wasm.mjs --erc3643` and `--state-to-lang`, `test/gate.sh`): 104-step stateful scenario (mint, caps, lock-up, `issue`, bLSAG `register`, bad-sig/wrong-class/replay/holder-class refusals, `isVerified` before/at expiry, forced `transferred` emitting `Broken`, `destroyed`, underfunded hook/amend refusals, bad-sig amend refusal, live FROST `amend` updating caps/bound/ruleset, `MAP_CAP = 64` fill, `MAP_FULL` `(1, 64)` refusal, and 64/64 simultaneous delete+insert swap) cross-checked against `langc eval` across epoch 0 and epoch 1 (DV2) plus byte-for-byte persistent-memory invariance on every view and refusal. All 28 gate lines GREEN (`examples: 11 checked, 0 failed`, `ir: 11 lowered`, `erc3643 wasm: 104 steps checked, 15 refusals, 0 mismatches, 0 over bound`, `gate: 0 failures`; all 25 prior U4 lines intact), `make -B build`, `make check-clang` (0 warnings), `sh test/review.sh`, and `build/fronttool` pass, `langc scan` reports `count total 0` on both `erc3643` plain and meter binaries, and byte identity holds across all 57 pre-U5 binaries (before=57 after=57 ng=30 gov=10 cr=10 mp=6 frost=1 post_ok=0, `ident rc 0`). Hashes: Makefile ff8673bf, SPEC.md 1e80aac6, docs/host/README.md e7e01157, docs/host/CAPABILITY.md d27bc000, src/wasm_emit.h 351a0086, src/wasm_frost.h 2e61d3b8, src/wasm_frost.c 3e08969d, src/wasm_bn254.h d6c2fc52, src/wasm_bn254.c 3a29312f, src/ir.h 1609c393, src/bound.h 8bfcd233, src/bound.c a54df915, src/main.c 5f6bd267, src/front/core.h 791e8946, src/front/check.h f58f31eb, src/front/check.c d784ae4d, src/front/eval.c 6cf550ac, src/front/lower.c 261a44ef, src/wasm.c 63aada71, test/fronttool.c 179e9fb4, test/run-wasm.mjs 9ca5c865, test/gate.sh d9d1b682, test/ir/crypto.lang 8ec3d2ac, test/ir/zk-wasm.lang 7a92261f, test/ir/entry.lang 14fc401e, test/ir/maps.lang f0f2e850, test/restrict/maps.lang 24ac3663, examples/erc3643.lang a35362ec, test/erc3643/amend-e1.lang 6d2a4a72, test/erc3643/tail-e0.lang c973841a, test/erc3643/tail-e1.lang 68c304fe, test/erc3643/rows.txt ee98fc9a. Row U6 remaining host-doc sites: document stateful contract ABI (`state State` + `def init : State`, `env_buf` 104 B, `out_buf` 8448 B / `OUT_CAP = 16` x `OUT_REC = 528` B, persistent `State` slot + `MAP_CAP = 64` tables, `MAP_FULL = 64` / `OUT_FULL = 65` refusal codes, DV1..DV8, `examples/erc3643.lang` 8 exports, `test/run-wasm.mjs --erc3643`, and the 28-line gate table including `bn254 wasm:`, `crypto wasm:`, `map wasm:`, `erc3643 wasm:`) across `SPEC.md`, `docs/host/README.md`, `docs/host/CAPABILITY.md`, `probe/CAPABILITY.md`, `formers/tcc-wasm.md`, and `domain/README.md`.

U6 DONE (S6 s11 and s12, 2026-12-04; main-loop hand build). `bylaw-lang-work/s6/u6/u6_apply.py` (s11, backups in `s6/u6/pre/`) and `bylaw-lang-work/s6/u6/u6_apply2.py` (s12, 27 edits, backups in `s6/u6/pre2/`) updated all 6 host documents in one pass (Q-S3-11 (a)): `SPEC.md` (`7cd73d37`: domain prelude note, opt-in stateful contract note, `Map K V` persistent `j + 2` handle encoding, governed vs unified layout note, G1/`hash`/EC/zk Wasm lowering replacing `REFUSE_WORD`, stateful contract ABI paragraph, S6 gate summary in section 8, O9 DONE, status updated to S7 next), `docs/host/README.md` (`f4af8cd8`: contract keywords `state`/`event`/`rules`, `cost` depth `D` and `abi` IR-entry-only semantics, new `## Stateful contracts` section with `S = 22624` layout, Section 11 segment 2 at `31176` / `46200` B, `$`-clash `env_buf`/`out_buf` globals, `MAP_CAP = 64` / `OUT_CAP = 16`, `MAP_FULL = 64` / `OUT_FULL = 65` refusal codes, DV2 invariance, `examples/erc3643.lang` and `--erc3643`, `REFUSE_WORD` removed, governed-only 13992 vs BN254/unified layout bullets in `## Wasm layout`, gate table updated to 28/28 lines matching `g1.txt` including `bn254 wasm`, `crypto wasm`, `map wasm` and `erc3643 wasm`, Known limits updated), `docs/host/CAPABILITY.md` (`474d0cec`: Wasm data section and emitters, Wasm value encodings, refreshed source line citations, crypto/stateful limits, `frost.wasm` fixed 5783 -> 5781 B, `bn254.wasm` 10727 B and S6 measured numbers, HOST-LIMIT bullet listing all 11 crypto ops without `REFUSE_WORD`), `probe/CAPABILITY.md` (`37947439`: since S5/S6 notes on `build`, `run-wasm.mjs` modes, `abi`, `cost` depth, 9 subcommands including `frost`, and Consequence 7), `formers/tcc-wasm.md` (`e18cd700`: fixed dead `docs/CAPABILITY.md` link -> `docs/host/CAPABILITY.md` and added closing `state State` / `def init : State` paragraph), and `domain/README.md` (`7091a8e1`: fixed dead `docs/CAPABILITY.md` and `README.md` links and added `state`, `event`, `rules` / `state State` + `def init : State` note). Verified `langc cost test/ir/crypto.lang` depths (3/4/5/6, plain 1), exact count of 11 lowered crypto ops, `langc abi examples/erc3643.lang` (7 IR entries, omitting non-IR `amend`), and all `src/ir.h`/`src/wasm.c` layout constants. Gate (`s6/u6/u6-gate.sh`): `make -B build`, `make check-clang` (0 warnings), `sh test/gate.sh` (28/28 lines byte-identical to `s6/u5/g1.txt`), `sh test/review.sh`, `build/fronttool`, 57/57 pre-U5 + 2/2 `erc3643` binaries byte-identical, `langc scan` `count total 0` on both `erc3643` binaries, 0 stale host-doc lines, 0 non-ASCII bytes (excluding `design/DESIGN.md`, untouched `a6b19e75`).

S6 CLOSE (2026-12-04). U1 to U6 DONE: shared `fe_*`/`ec0_*` emitters plus Keccak-256 and BN254 G1 Wasm core (U1), zero-trap Wasm MVP bLSAG core (U2), lowering of all 11 crypto ops with weighted `fe_mul`/`keccak_perm` ticks and exact call depth `D` (removing `REFUSE_WORD`, U3), `OP_ENTRY_ELIM` (removing `REFUSE_ENTRY`) and bounded `Map K V` lowering (U4), opt-in stateful ERC-3643 contract ABI on Wasm (`env_buf`, `out_buf`, persistent `State`, `MAP_CAP = 64`, `examples/erc3643.lang` exporting all 8 section 5 entries with 104-step scenario, U5) and the 6 host documents (U6). Gate: 28 count lines GREEN, 0 trap sites, 30 non-governed S4 and 10 governed S5 Wasm modules byte-identical. The USER commits S6. S7 follows.

S6 staged review fixed cross-field persistent map assignment. Hooks
snapshot any foreign map base and its overlay before writing persistent
state. The gate swaps two fields with distinct values and a pending
update in plain and metered Wasm. The ERC-3643 reference now reserves
four fixed pages for the larger scratch bound.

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

## 10. Open questions (S3, RULED 2026-11-29)

Each question has a recommended answer (a). The USER ruled all eight on
2026-11-29: (a) for Q-S3-1, Q-S3-2, Q-S3-3, Q-S3-5, Q-S3-7 and Q-S3-8,
and (b) for Q-S3-4 and Q-S3-6. Section 1 holds the answers. The S2 close
note in section 7 gives carry items (a) through (e).

- Q-S3-1. What eval does with the branches of `flagIf` (carry (a)).
  (a) Evaluate the flag, then evaluate only the selected branch. Preserve
  partial application and the use of `flagIf` as a value. Wasm already
  puts each branch in its own IR buffer (`src/front/lower.c:781-790`),
  so the two targets then agree. (b) Keep
  strict evaluation and keep a trap value for the branch that the
  flag drops. Both forms remove the trap statement from the Wasm IR.
- Q-S3-2. Where Wasm stores the four limbs of a `U256` (SPEC O8).
  (a) Give each live value four i64 slots in fixed linear memory, as a
  heap block. The kit writes Wasm 1.0, which has no multi-value
  results, so a function can return one i64 only (`src/wasm.c:1-21`).
  An `Addr` uses the same four-slot form. (b) Keep the four limbs in
  i64 locals while they are live. Use fixed linear memory for compound
  values, function results and the host boundary.
- Q-S3-3. Who builds S3. The S2 hand-build ruling ended with S2.
  The Tiers rule names wf-builder (Fable xhigh, opus xhigh fallback).
  In s18 the two fix builders (Fable, then opus) stopped on the
  safeguards classifier. (a) Extend the hand-build ruling to S3.
  (b) wf-builder Fable xhigh, opus xhigh fallback; a builder that stops
  is a HALT (Tiers rule). (c) Wait for a fresh session, then try (b)
  again.
- Q-S3-4. When to fix the two `elim` diagnostics (carry (b) and (c)).
  (a) Defer both to a later checker unit. This gives time to tell a
  missing scrutinee or a motive on the wrong domain from an `elim`
  result that takes more arguments. (b) Give both fixes and their
  regression rows a unit in S3.
- Q-S3-5. When to add the `u256Mul` eval built-in (carry (d)).
  (a) Add it in S3 with the Wasm word operations. Reuse the checker
  obligation and compare the product at the fit boundary in both
  targets. Add its SPEC row. (b) Defer the operation. Keep
  `u256MulOk` in the S3 word tests.
- Q-S3-6. When to close S1 items (10) and (11) (carry (e)).
  (a) Put the dead zk glue branches and the independent bLSAG oracle
  in S6 with the credential work. (b) Give both an S3 unit.
- Q-S3-7. The two open S2 review findings in the test fixtures (A and
  B). (A) `stepT` in `test/restrict/mirror.lang` and
  `test/restrict/rules.lang` tests `u256AddOk` before `addrEq f t`, so a
  self-transfer whose `bal + x` overflows gives `refused 2`. The fix
  tests `addrEq f t` first and returns the unchanged state. (B) `stepM`
  in both files tests `natAddOk (now e) lockD` also when `x = 0`, so a
  zero mint near `now = 2^64 - 1` gives `refused 2`. The fix tests
  `u256Eq x 0u` first. (a) Put both fixes in the first S3 unit, with one
  regression row each (a self-transfer that overflows; a zero mint near
  the largest `now`). (b) The USER fixes them by hand outside S3.
- Q-S3-8. The heap size in S3 (T-4). Section 2 says that the cost
  bound gives the largest heap, but the cost bound comes in S4. The S3
  row needs a fixed memory now. (a) S3 adds an allocation bound pass on
  the lowered IR: a constant number of heap words for each entry. An
  entry with no constant bound (for example, a list whose length comes
  from an argument) refuses with `REFUSE_LOWER` and a fix hint (add a
  `natLe` bound). The module memory has minimum = maximum = the largest
  entry bound in pages. Each load and store is then in range. S4 reuses
  the pass for the cost bound. (b) A fixed memory at the current cap
  (16384 pages, minimum = maximum) and no `memory.grow`; the allocator
  gives a typed `refused` code when the next block does not fit.
  (c) Move T-4 to S4: S3 keeps `memory.grow` and its trap, and the S3
  scan admits only that site until S4.
- Q-S3-9 (added 2026-11-29 in S3 s5; RULED the same day: stuck value).
  What eval gives for a closed operation that overflows, now that the
  trap value kinds are gone (U2). The first U2 form gave `internal`,
  and the gate was RED: `test/r1/types.lang` holds
  `natAdd 18446744073709551615 1` in the type of the event `Counted`,
  and the checker evaluates a type before `check_traps` runs.
  (a) Stuck value: the operation stays a stuck operation (`VAL_STUCK`
  with its arguments), as an open term does. The type check continues,
  `check_traps` refuses with `REFUSE_TRAP`, and each fixture row stays
  the same. (b) Obligations first. (c) Keep `internal` and edit the
  rows.
- Q-S3-10 (added 2026-11-29 in S3 s6; RULED the same day: edit fixture
  line 4). With the stuck value of Q-S3-9, `erased` in
  `test/r1/types.lang` fails with `TYPE_REFL`: its `refl` is between
  `natAdd 18446744073709551615 1` and
  `natMul 18446744073709551615 2`, which were equal in S2 only
  because each was the trap value. (a) Edit fixture line 4: each side
  gets the form `(fun (n : Nat) => 0) (...)`, as lines 2 and 3 have;
  the rows of `test/r1/expect.txt` do not change. (b) Conv rule for
  overflows: `conv_values` makes two closed operations that overflow
  equal; this is the trap value again in conv. (c) Stop and hand off
  with the question open.

## 11. Open questions (S4, RULED 2026-12-01)

Each question has a recommended answer (a). The USER ruled Q-S4-1 to Q-S4-4
on 2026-12-01 and Q-S4-5 the same day after the first PLAN edit, each (a). Section 7 (S4 units) holds the design.

- Q-S4-1, RULED (a) by the USER on 2026-12-01: the cost unit. (a) IR
  steps: the cost of a call is the count of IR statements that it runs.
  The bound pass gives the largest cost in the walk of the heap bound.
  `langc build --meter` counts the steps in a mutable global (the export
  `$steps`), and the gate checks steps <= bound on each grid case. The
  shipped module has no counter. (b) Wasm instructions: the pass counts
  the instructions that `src/wasm.c` writes for each IR node; the pass
  then depends on the target, with about 2 times the C code. (c) Loop
  iterations only: the cost is 1 plus the loop iterations, and straight
  code costs 0.
- Q-S4-2, RULED (a) by the USER on 2026-12-01: the bound in the ABI.
  (a) Each entry gets an exported immutable i64 global `NAME$cost` (a
  source name cannot contain `$`, as for `$memory`), and `langc cost
  FILE` prints the steps bound, the heap bytes and the stack depth (T-9)
  of each entry. (b) A custom section `bylaw.cost` and `langc cost`; a
  host can read it before instantiation. (c) `langc cost` only; the
  module has the bound only as the prologue constant. The OpenAPI
  description (T3) comes in S9.
- Q-S4-3, RULED (a) by the USER on 2026-12-01: `bind` on a run-time
  list (the HOST-LIMIT of Q-S3-12 (a)). (a) Lift it in S4: the pass
  walks a loop with a constant count K (a `natLe` guard, K up to a cap)
  K times, so a list walk in the loop gets the bound of each run; one
  unit (U5), about 120 C lines. (b) Keep the HOST-LIMIT after S4, with
  no slice named. (c) Length threading (Q-S3-12 (b)): the lowering keeps
  the length of each list in a local.
- Q-S4-4, RULED (a) by the USER on 2026-12-01: the budget in eval.
  (a) `langc eval` stays budget-free and never gives `Underfunded`. The
  differential runs the Wasm with the budget 2^64 - 1, and node rows
  test status 2 at the budgets B - 1 and B. (b) `langc eval --budget N`
  takes the bound from the lowering and prints `underfunded NEED`; the
  differential runs each case at two budgets.
- Q-S4-5, RULED (a) by the USER on 2026-12-01 (asked after the first
  S4 PLAN edit): the `Entry A` result ABI. `src/front/lower.c` refuses
  each run-time Entry value with `REFUSE_ENTRY` ("the entry ABI comes in
  S4"). (a) Lower it in S4 (row U3b): an entry that returns `Entry A`
  gives (0, v) for `ok v`, (1, c) for `refused c` and (2, n) for
  `underfunded n`; `REFUSE_ENTRY` stays only for an Entry value that is
  not the result of an entry; about 80 C lines. (b) Keep `REFUSE_ENTRY`
  as a HOST-LIMIT after S4; U6 changes its message.

## 12. Open questions (S5, RULED 2026-12-02)

Each question has a recommended answer (a). The USER ruled all six
questions (Q-S5-1 to Q-S5-6) on 2026-12-02 and chose (a) for each.
Section 7 (S5 units) holds the design.

- Q-S5-1, RULED (a) by the USER on 2026-12-02: source form of the
  constitution and amendment chain. (a) Top-level `constitution` and
  `amendment` declarations in `.lang` (single-file program, opt-in so
  existing files stay unchanged, `REFUSE_GOV` with fix hints). (b)
  Sidecar chain file (`PROG.chain` or `--chain FILE` flag) keeping
  `.lang` syntax unchanged. (c) Plain `def` values with fixed names
  (`genesis`, `chain`) encoded in `U256` lists.
- Q-S5-2, RULED (a) by the USER on 2026-12-02: scope of the embedded
  verifier and Wasm `amend` export in S5. (a) Pure zero-trap Wasm MVP
  RFC 9591 verifier and `amend` export in S5 (`U4a`/`U4b`/`U4c`, about
  920 C lines, reusable `fe_*`/`ec0_*` helpers for S6). (b) C verifier,
  `langc frost` CLI, chain check and `eval` `amend` in S5; defer Wasm
  verifier and `amend` export to S6 (about 1,350 C lines in S5).
- Q-S5-3, RULED (a) by the USER on 2026-12-02: how entries access the
  active rule set and parameters (Q-S1-4 (a)). (a) Built-in readers
  (`govEpoch`, `govRuleset`, `govParam`) backed by the verified chain in
  `eval` and the persistent constitution slot in Wasm linear memory.
  (b) Read-only Wasm getter exports only (`gov_epoch`, `gov_ruleset`,
  `gov_param`); no language-level readers until S6. (c) Pure functional
  `Constitution` parameter passed in and returned by `amend` (host
  stores state externally).
- Q-S5-4, RULED (a) by the USER on 2026-12-02: `langc` FROST CLI surface
  and key generation model (Q-S1-5 (a)). (a) Single `langc frost`
  subcommand namespace (`keygen`, `commit`, `sign`, `aggregate`,
  `verify`, `amend-msg`) with RFC 9591 Appendix C.1 trusted-dealer
  keygen and hex-line I/O. (b) Same `langc frost` namespace, but full
  2-round Pedersen DKG instead of trusted-dealer keygen (+350 C lines,
  no RFC 9591 DKG vectors). (c) Separate top-level `langc` subcommands
  (`keygen`, `commit`, `sign`, `aggregate`, `verify`) instead of `langc
  frost`.
- Q-S5-5, RULED (a) by the USER on 2026-12-02: threshold floor (`n = 1`
  edge) and compile-time chain limits (Q-S1-3 (a)). (a) Require `2 <= t
  <= n` and `2 * t > n` (RFC 9591 `MIN_PARTICIPANTS >= 2` plus strict
  majority), with caps `n <= 64` and chain length `<= 256`. (b) Allow
  `t = 1, n = 1` (`1 <= t <= n` and `2 * t > n`) for solo genesis before
  self-amending to a committee, with caps `n <= 64` and chain length `<=
  256`. (c) Require `2 <= t <= n` and `2 * t > n` with no compile-time
  member or chain cap (arena-only).
- Q-S5-6, RULED (a) by the USER on 2026-12-02: build tier for S5. (a)
  Hand build in the main loop, as in S1 to S4 (covers S5 only). (b)
  `wf-builder` Fable xhigh after the Fable reset, opus xhigh fallback.

## 13. Open questions (S6, RULED 2026-12-03)

Each question has a recommended answer (a). The USER ruled all seven
questions (Q-S6-1 to Q-S6-7) on 2026-12-03 and chose (a) for each.
Section 7 (`### S6 units`) holds the design.

- Q-S6-1, RULED (a) by the USER on 2026-12-03: Wasm crypto helper reuse
  (`fe_*` and `ec0_*` of `src/wasm_frost.c`). Both secp256k1
  (`y^2 = x^3 + 7`) and BN254 G1 (`y^2 = x^3 + 3`, `p == 3 mod 4`) have
  `a = 0`, and `src/wasm_frost.c` already parameterizes Montgomery CIOS
  `fe_*` and Jacobian `ec0_*` by a 136-byte modulus record pointer. (a)
  Share the parameterized `fe_*` and `ec0_*` Wasm emitters between
  `src/wasm_frost.c` and new `src/wasm_bn254.c`, emitted on demand with
  a unified Section 11 data layout so a module using both `amend` and
  credentials carries one copy of `fe_*`/`ec0_*`, while S4
  non-crypto/non-governed modules stay byte-identical. (b) Write a
  standalone `src/wasm_bn254.c` that duplicates `fe_*` and `ec0_*`
  independently, leaving `src/wasm_frost.c` untouched (~500 extra C
  lines, ~3 KiB duplicated Wasm in governed credential modules). (c)
  Inline BN254 and Keccak as IR loops in `src/front/lower.c` with no
  Wasm helper functions.
- Q-S6-2, RULED (a) by the USER on 2026-12-03: try-and-increment cap of
  `zkHpAt` on Wasm (`src/front/blsag.h` defines `BLSAG_HP_TRIES = 256`
  for C `eval` and `RESTRICT_HP_TRIES = 8` from restrict-lang EVM). (a)
  Keep `BLSAG_HP_TRIES = 256` in the Wasm `zkHpAt` loop, matching
  `src/front/blsag.c` and `langc eval` bit-for-bit on all inputs (Wasm
  MVP has a native `loop`, so cap 256 adds zero code size and stays well
  below `IR_COST_LIMIT = 2^32`). (b) Cap both C `blsag.c` and Wasm
  `zkHpAt` at `RESTRICT_HP_TRIES = 8` for a ~32x smaller worst-case
  `NAME$cost`, accepting the ~1.7% fallback to infinity `(0, 0)`.
- Q-S6-3, RULED (a) by the USER on 2026-12-03: cost accounting and
  `--meter` for S6 crypto intrinsics (`hash`, `g1Of`, `ecAdd`, `ecMul`,
  `zkKey`, `zkHpAt`, `zkSignAt`, `zkVerifyAt`). S4 counts 1 step per IR
  statement (`Q-S4-1 (a)`); S5 `amend` counts `fe_mul` + `sha256_block`
  ticks (`amend$cost = 13406`, depth 6). (a) Weighted crypto-op ticks
  (`fe_mul` + `keccak_perm`, matching S5 `amend`) in `src/bound.c` and
  `--meter`, using the static ring length when known (else
  `BLSAG_RING_MAX = 28`), plus exact call depth `D` (T-9) in `langc
  cost`. Keeps `env.budget_left` protective against crypto exhaustion
  under T3. (b) Flat 1 IR step per crypto IR statement (literal Q-S4-1;
  simpler, no `--meter` code inside crypto helpers, but `zkVerifyAt`
  costs 1 step like `natAdd`).
- Q-S6-4, RULED (a) by the USER on 2026-12-03: scope and Wasm ABI for
  the stateful ERC-3643 export surface (`canTransfer`, `transferred`,
  `created`, `destroyed`, `isVerified`, `issue`, `register`, `amend`)
  and `Map K V` (`REFUSE_MAP`) under T5 (one import `env.budget_left`
  only). In `test/restrict/rules.lang` and `mirror.lang`, views take
  `(env : Env) -> (s : State) -> ... -> Scalar` and hooks return `Entry
  (Prod State (List Out))`, with `State` holding 10 `Map K V` fields,
  `canTransfer` running speculative `stepS` without mutating `State`,
  and `stateOr`/`withOut` eliminating run-time `Entry` values
  (`OP_ENTRY_ELIM`). (a) Full ERC-3643 surface in S6: opt-in persistent
  `State` slot in fixed linear memory (Section 11 Data segment from
  `def init : State`), immutable `env_buf` (104 B) and `out_buf` globals
  (mirroring `amend_buf`), bounded fixed-capacity persistent `Map K V`
  tables with per-call scratch overlays (so views and refused hooks
  never mutate persistent memory, and full-table commit refuses with
  typed `(1, code)` under R1), plus `OP_ENTRY_ELIM` lowering (lifting
  `REFUSE_ENTRY`). Non-stateful S4/S5 modules stay byte-identical. (b)
  Same persistent `State` and bounded `Map K V`, but flatten `Env` into
  13 leading `i64` parameters on every contract export instead of
  `env_buf` (wide signatures, e.g., 37 `i64` params on `register`). (c)
  Lower only `hash`, `G1`, `ecAdd`, `ecMul` and `zk*` in S6 (lifting
  `REFUSE_WORD`); defer persistent `State`, `Map K V` (`REFUSE_MAP`),
  `OP_ENTRY_ELIM` (`REFUSE_ENTRY`) and the 7 non-`amend` ERC-3643
  exports to a new slice S6b.
- Q-S6-5, RULED (a) by the USER on 2026-12-03: `G1` at the Wasm entry
  boundary (`entry_of`). (a) Keep `entry_of` scalar types (`Nat`,
  `Flag`, `U256`, `Addr`, plus the opt-in `(env : Env) -> (s : State)`
  contract shape under Q-S6-4 (a)) unchanged; test run-time `hash`,
  `G1`, `ecAdd`, `ecMul` and `zk*` on Wasm via scalar wrappers in
  `test/ir/` (using `g1Of`/`g1X`/`g1Y` and fixed-arity signature words,
  as `rules.lang` does) plus standalone `build/fronttool --bn254-wasm`
  unit vectors. Avoids a new `G1` wire encoding across `grid.awk`,
  `run-wasm.mjs` and S7. (b) Add `IR_SCALAR_G1` to `entry_of` (8 `i64`
  params with curve check returning `(1, pos)` on off-curve input;
  64-byte result pointer) so `bn254.lang`'s `oneG`, `addF` and `mulF`
  export directly.
- Q-S6-6, RULED (a) by the USER on 2026-12-03: full ERC-3643 reference
  module and default per-map capacity (`MAP_CAP`). (a) Add a new
  governed ERC-3643 reference program (`examples/erc3643.lang`)
  exporting all 8 section 5 entries (`canTransfer`, `transferred`
  recording `Broken` on forced transfer, `created`, `destroyed`,
  `isVerified`, `issue`, `register`, `amend`) backed by S5
  `govRuleset`/`govParam`, with `MAP_CAP = 64` entries per persistent
  map field (~46 KiB / 1 page for 10 maps), leaving
  `test/restrict/mirror.lang` and `test/restrict/rules.lang` untouched
  as S1-S5 eval regressions. (b) Same new `examples/erc3643.lang`, with
  `MAP_CAP = 256` per persistent map field (~180 KiB / 3 pages for 10
  maps). (c) Edit `test/restrict/rules.lang` in place to add
  `constitution`, `transferred`/`created`/`destroyed` and `Broken`.
- Q-S6-7, RULED (a) by the USER on 2026-12-03: build tier for S6. The
  S5 hand-build ruling covered S5 only. (a) Hand build in the main loop,
  as in S1 to S5 (covers S6 only). (b) `wf-builder` Fable xhigh, opus
  xhigh fallback; a builder that stops is a HALT.
