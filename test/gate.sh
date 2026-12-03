#!/bin/sh
# The kit gate. `make check` runs it from the kit directory after the build.
set -eu
fail=0
count=0
for prog in examples/*.lang; do
  out=$(build/langc check "$prog" 2>&1) || true
  count=$((count + 1))
  if [ "$out" != "ok" ]; then
    echo "FAIL $prog: $out"
    fail=$((fail + 1))
  fi
done
echo "examples: $count checked, $fail failed"

tmp=${TMPDIR:-/tmp}/langc-gate.$$
mkdir -p "$tmp"
awk 'BEGIN { printf "def deep : Nat := " } { } END {
  for (i = 0; i < 1100; i++) printf "("; printf "1"; for (i = 0; i < 1100; i++) printf ")"; print "" }' </dev/null >"$tmp/deep.lang"

# refusals DIR LABEL: each line of DIR/expect.txt is `FILE CODE`. `langc check`
# must exit 1 and print `langc: CODE: ...` on stderr.
refusals() {
  checked=0
  while read -r file code; do
    path="$1/$file"
    [ "$file" = "deep.lang" ] && path="$tmp/deep.lang"
    status=0
    build/langc check "$path" 2>"$tmp/err" >/dev/null || status=$?
    first=$(head -n 1 "$tmp/err")
    checked=$((checked + 1))
    case "$status:$first" in
      "1:langc: $code: "*) ;;
      *) echo "FAIL $file: want exit 1 and $code, got exit $status: $first"; fail=$((fail + 1)) ;;
    esac
  done <"$1/expect.txt"
  echo "$2 refusals: $checked checked"
}
refusals test/parse parse
refusals test/check check

# A refl refusal shows both normal forms.
build/langc check test/check/bad-refl.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'the left side normalizes to 1201, the right side normalizes to 1200' "$tmp/err"; then
  echo "FAIL bad-refl.lang: the message does not show both normal forms"
  fail=$((fail + 1))
fi

# S2 U6: an event name, an event field and the elim scrutinee have their own text.
build/langc check test/check/event-def.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'Opened is an event (rule R4)' "$tmp/err"; then
  echo "FAIL event-def.lang: the message does not name the event"
  fail=$((fail + 1))
fi

build/langc check test/check/event-field-def.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'movedTo is an event field (rule R4)' "$tmp/err"; then
  echo "FAIL event-field-def.lang: the message does not name the event field"
  fail=$((fail + 1))
fi

build/langc check test/check/elim-motive-dom.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'expected a term of type Sum Unit Unit, found a term of type Unit' "$tmp/err"; then
  echo "FAIL elim-motive-dom.lang: the message does not name the scrutinee type"
  fail=$((fail + 1))
fi

# S3 U7: the reverse elim case and an elim call with no scrutinee get the count text.
build/langc check test/check/elim-reverse.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'elim: the motive is on Unit, so it needs 1 case before the scrutinee; found 2' "$tmp/err"; then
  echo "FAIL elim-reverse.lang: the message does not give the count text"
  fail=$((fail + 1))
fi

build/langc check test/check/elim-no-scrutinee.lang 2>"$tmp/err" >/dev/null || true
if ! rg -q -F 'elim: the motive is on Sum Unit Unit, so it needs 2 cases before the scrutinee; found 2 and no scrutinee' "$tmp/err"; then
  echo "FAIL elim-no-scrutinee.lang: the message does not give the count text"
  fail=$((fail + 1))
fi

# Each line of test/eval/expect.txt is `FILE NAME [ARGS] => OUTPUT`. `langc eval`
# must exit 0 and print OUTPUT with no diagnostic.
evals=0
while IFS= read -r line; do
  want=${line#* => }
  set -- ${line%% => *}
  file=$1
  name=$2
  shift 2
  status=0
  got=$(build/langc eval "examples/$file.lang" "$name" "$@" 2>"$tmp/err") || status=$?
  first=$(head -n 1 "$tmp/err")
  evals=$((evals + 1))
  if [ "$status" -ne 0 ] || [ "$got" != "$want" ] || [ -s "$tmp/err" ]; then
    echo "FAIL eval $file $name: want $want, got exit $status: $got $first"
    fail=$((fail + 1))
  fi
done <test/eval/expect.txt
echo "evals: $evals checked"

# S2 U1b: each line of test/r1/expect.txt is `FILE: DEF: OP: open: HINT`.
# `langc obligations test/r1/FILE` must exit 0 and print the lines of FILE
# without the `FILE: ` prefix, in order (no line: an empty report).
obls=0
for file in test/r1/*.lang; do
  base=${file##*/}
  awk -v p="$base: " 'index($0, p) == 1 { print substr($0, length(p) + 1) }' test/r1/expect.txt >"$tmp/obl-want"
  status=0
  build/langc obligations "$file" >"$tmp/obl-got" 2>"$tmp/err" || status=$?
  obls=$((obls + 1))
  if [ "$status" -ne 0 ] || ! cmp -s "$tmp/obl-want" "$tmp/obl-got"; then
    echo "FAIL obligations $base: exit $status"
    diff "$tmp/obl-want" "$tmp/obl-got" || true
    fail=$((fail + 1))
  fi
  if [ -s "$tmp/obl-want" ]; then
    status=0
    build/langc check "$file" >/dev/null 2>"$tmp/err" || status=$?
    first=$(head -n 1 "$tmp/obl-want")
    if [ "$status" -ne 1 ] || [ "$(head -n 1 "$tmp/err")" != "langc: REFUSE_TRAP: $first" ]; then
      echo "FAIL check $base: want REFUSE_TRAP for $first, got exit $status: $(head -n 1 "$tmp/err")"
      fail=$((fail + 1))
    fi
  fi
done
echo "obligations: $obls files checked"

# The restrict-lang verdicts (docs/PLAN.md section 7, S1 units). The copies stay
# out of examples/, because the IR and Wasm loops refuse them before S3. Each
# test/restrict/*.lang must check, and each line of test/restrict/expect.txt is
# `FILE NAME [ARGS] => OUTPUT` as in test/eval/expect.txt.
rcount=0
for prog in test/restrict/*.lang; do
  [ -e "$prog" ] || continue
  out=$(build/langc check "$prog" 2>&1) || true
  rcount=$((rcount + 1))
  if [ "$out" != "ok" ]; then
    echo "FAIL $prog: $out"
    fail=$((fail + 1))
  fi
done
echo "restrict: $rcount checked"
revals=0
while IFS= read -r line; do
  want=${line#* => }
  set -- ${line%% => *}
  file=$1
  name=$2
  shift 2
  status=0
  got=$(build/langc eval "test/restrict/$file.lang" "$name" "$@" 2>"$tmp/err") || status=$?
  first=$(head -n 1 "$tmp/err")
  diag_ok=0
  if [ ! -s "$tmp/err" ]; then
    diag_ok=1
  fi
  revals=$((revals + 1))
  if [ "$status" -ne 0 ] || [ "$got" != "$want" ] || [ "$diag_ok" -ne 1 ]; then
    echo "FAIL restrict eval $file $name: want $want, got exit $status: $got $first"
    fail=$((fail + 1))
  fi
done <test/restrict/expect.txt
echo "restrict evals: $revals checked"

# eval_refused STATUS CODE NAME [ARGS]: `langc eval examples/entries.lang NAME
# ARGS` must exit STATUS and print `langc: CODE: NAME: ...` on stderr.
eval_refused() {
  want_status=$1
  code=$2
  shift 2
  status=0
  build/langc eval examples/entries.lang "$@" 2>"$tmp/err" >/dev/null || status=$?
  case "$status:$(head -n 1 "$tmp/err")" in
    "$want_status:langc: $code: $1: "*) ;;
    *) echo "FAIL eval $*: want exit $want_status and $code, got exit $status"; fail=$((fail + 1)) ;;
  esac
}
eval_refused 2 EVAL_ARGS addPrice 1
eval_refused 2 EVAL_ARGS addPrice x 1
eval_refused 2 EVAL_ARGS addPrice 18446744073709551616 1
eval_refused 2 EVAL_ARGS pick 2 4 9
eval_refused 1 EVAL_ENTRY nope

status=0
build/langc 2>/dev/null || status=$?
[ "$status" -eq 2 ] || { echo "FAIL usage: want exit 2, got $status"; fail=$((fail + 1)); }
status=0
build/langc check "$tmp/missing.lang" 2>/dev/null || status=$?
[ "$status" -eq 2 ] || { echo "FAIL missing file: want exit 2, got $status"; fail=$((fail + 1)); }

# The IR: each example lowers, with one func line for each entry.
irs=0
for f in examples/*.lang; do
  irs=$((irs + 1))
  status=0
  build/langc ir "$f" > "$tmp/ir.txt" 2> "$tmp/ir.err" || status=$?
  funcs=$(rg -c '^func ' "$tmp/ir.txt" || echo 0)
  entries=$(build/langc abi "$f" | rg -c '.' || echo 0)
  [ "$status" -eq 0 ] && [ "$funcs" -eq "$entries" ] || { echo "FAIL ir $f: exit $status, $funcs funcs for $entries entries: $(head -n 1 "$tmp/ir.err")"; fail=$((fail + 1)); }
done
echo "ir: $irs lowered"
status=0
build/langc check test/ir/closure.lang > /dev/null || status=$?
[ "$status" -eq 0 ] || { echo "FAIL closure.lang: check exit $status"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir test/ir/closure.lang 2>&1 > /dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_RUNTIME_CLOSURE: "*) ;;
  *) echo "FAIL closure.lang: want exit 1 and REFUSE_RUNTIME_CLOSURE, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
got=$(build/langc eval test/ir/lazy.lang lazy 3 2>&1) || true
[ "$got" = "3" ] || { echo "FAIL lazy.lang: want 3, got $got"; fail=$((fail + 1)); }
build/langc ir test/ir/lazy.lang > /dev/null || { echo "FAIL lazy.lang: ir"; fail=$((fail + 1)); }
for want in "foldOnes 3:6" "mapUp 3:18" "filterUp 5:3" "stackSum 3:15" \
  "shortHead 5:1" "shortSum 5:3" "shortSum 2:3" "filterSkip 2:3" "filterSkip 5:12" \
  "stackTop 0:7" "stackTop 2:5" "bindUp 2:23" "bindUp 3:0" "bindSkip 2:1" "bindSkip 3:0"; do
  call=${want%%:*}
  status=0
  got=$(build/langc eval test/ir/spine.lang ${call% *} ${call#* } 2>"$tmp/err") || status=$?
  if [ "$status" -ne 0 ] || [ "$got" != "${want#*:}" ] || [ -s "$tmp/err" ]; then
    echo "FAIL spine.lang $call: want ${want#*:}, got exit $status: $got $(head -n 1 "$tmp/err")"
    fail=$((fail + 1))
  fi
done
build/langc ir test/ir/spine.lang > /dev/null || { echo "FAIL spine.lang: ir"; fail=$((fail + 1)); }
status=0
build/langc check test/ir/tree.lang > /dev/null || status=$?
[ "$status" -eq 0 ] || { echo "FAIL tree.lang: check exit $status"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir test/ir/tree.lang 2>&1 > /dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_RUNTIME_TREE: "*) ;;
  *) echo "FAIL tree.lang: want exit 1 and REFUSE_RUNTIME_TREE, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
status=0
build/langc check test/ir/entry.lang > /dev/null || status=$?
[ "$status" -eq 0 ] || { echo "FAIL entry.lang: check exit $status"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir test/ir/entry.lang 2>&1 > /dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_ENTRY: "*) ;;
  *) echo "FAIL entry.lang: want exit 1 and REFUSE_ENTRY, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
# S3 U4 (T-4) and S4 U5 (Q-S4-3 (a)): an entry with no constant heap or steps
# bound, or a list walk in a loop above IR_UNROLL_CAP, refuses. Each row is
# `FILE:REASON`. The file checks. `langc ir` and `langc build` refuse with
# REFUSE_LOWER, and the message has REASON. bind-walk.lang keeps bindBig.
for row in "bind-walk:a list walk is in a loop whose count is open or above the unroll cap" "unbounded:add a natLe bound" "steps:the steps of a call have no constant bound"; do
  f=test/ir/${row%%:*}.lang
  why=${row#*:}
  status=0
  build/langc check "$f" > /dev/null || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL $f: check exit $status"; fail=$((fail + 1)); }
  status=0
  first=$(build/langc ir "$f" 2>&1 > /dev/null) || status=$?
  case "$status:$first" in
    "1:langc: REFUSE_LOWER: "*"$why"*) ;;
    *) echo "FAIL $f: ir: want exit 1 and REFUSE_LOWER ($why), got exit $status: $first"; fail=$((fail + 1)) ;;
  esac
  status=0
  first=$(build/langc build "$f" -o "$tmp/refuse.wasm" 2>&1 > /dev/null) || status=$?
  case "$status:$first" in
    "1:langc: REFUSE_LOWER: "*"$why"*) ;;
    *) echo "FAIL $f: build: want exit 1 and REFUSE_LOWER ($why), got exit $status: $first"; fail=$((fail + 1)) ;;
  esac
done
for want in "bindBig 3:36"; do
  got=$(build/langc eval test/ir/bind-walk.lang ${want%%:*} 2>&1) || true
  [ "$got" = "${want#*:}" ] || { echo "FAIL bind-walk.lang ${want%%:*}: want ${want#*:}, got $got"; fail=$((fail + 1)); }
done

# The Wasm target: each module builds and is valid. Then the differential: on
# the grid of test/grid.awk, node and `langc eval` give the same result for
# each entry. The stderr of eval is not merged into stdout.
wasms=0
cases=0
mismatches=0
# S3 U1: the opcode scan of each module (PLAN section 2). Refuse mode since
# U5: exit 1 (a trap opcode) and exit 2 (a decode error) are failures.
scans=0
: >"$tmp/scan.txt"
for f in examples/*.lang test/ir/spine.lang test/ir/lazy.lang test/ir/proof-trap.lang test/ir/words.lang; do
  w="$tmp/$(basename "$f" .lang).wasm"
  wasms=$((wasms + 1))
  if ! build/langc build "$f" -o "$w" 2>"$tmp/w.err" || ! wasm-validate "$w" 2>>"$tmp/w.err" ||
    ! wasm-objdump -x "$w" >/dev/null 2>>"$tmp/w.err"; then
    echo "FAIL wasm $f: $(head -n 1 "$tmp/w.err")"
    fail=$((fail + 1))
    continue
  fi
  # S3 U4 (T-4): the memory does not grow: its minimum is its maximum.
  mem=$(wasm-objdump -x "$w" | awk '$2 == "memory[0]" && $3 == "pages:" { r = (substr($4, 9) == substr($5, 5)) ? "same" : $4 " " $5; print r }')
  [ "$mem" = "same" ] || { echo "FAIL wasm $f: memory minimum and maximum: want the same, got $mem"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$w" >"$tmp/scan.out" 2>"$tmp/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL scan $f: exit $status: $(head -n 1 "$tmp/w.err")$(head -n 1 "$tmp/scan.out")"; fail=$((fail + 1)); }
  awk -v m="$(basename "$f" .lang)" '$1 == "count" { print m, $2, $3 }' "$tmp/scan.out" >>"$tmp/scan.txt"
  scans=$((scans + 1))
  build/langc ir "$f" | awk -f test/grid.awk >"$tmp/cases.txt"
  : >"$tmp/want.txt"
  while read -r call; do
    status=0
    # S3 U6b part b: a grid NAME can end in @KIND (a word result); `langc eval`
    # takes NAME. ${call#"$name"} is empty for an entry with no parameter.
    name=${call%% *}
    want=$(build/langc eval "$f" ${name%@*} ${call#"$name"} 2>/dev/null) || status=$?
    [ "$status" -eq 0 ] || want="eval-exit-$status"
    echo "$want" >>"$tmp/want.txt"
  done <"$tmp/cases.txt"
  if ! node test/run-wasm.mjs "$w" - <"$tmp/cases.txt" >"$tmp/got.txt" 2>"$tmp/w.err"; then
    echo "FAIL node $f: $(head -n 1 "$tmp/w.err")"
    fail=$((fail + 1))
    continue
  fi
  cases=$((cases + $(rg -c '.' "$tmp/cases.txt" || echo 0)))
  paste -d '|' "$tmp/cases.txt" "$tmp/want.txt" "$tmp/got.txt" | awk -F '|' '$2 != $3' >"$tmp/bad.txt"
  bad=$(rg -c '.' "$tmp/bad.txt" || echo 0)
  mismatches=$((mismatches + bad))
  [ "$bad" -eq 0 ] || { echo "FAIL differential $f: $bad mismatches, first $(head -n 1 "$tmp/bad.txt")"; fail=$((fail + 1)); }
done
echo "wasm: $wasms modules valid"
echo "differential: $cases cases, $mismatches mismatches"
cmp -s "$tmp/scan.txt" test/scan/expect.txt ||
  { echo "FAIL scan: the counts differ from test/scan/expect.txt, first $(diff "$tmp/scan.txt" test/scan/expect.txt | head -n 2 | tr '\n' ' ')"; fail=$((fail + 1)); }
echo "scan: $scans modules compared, $(awk '$2 == "total" { n += $3 } END { print n + 0 }' "$tmp/scan.txt") trap sites"
# S3 U5 (T-5, Q-S3-13): the argument decode is total. A Flag argument larger
# than 1 gives the typed refusal with the position of the first such argument
# (langc eval refuses the call with EVAL_ARGS). The rows with a number are
# controls. test/ir/decode.lang has a Flag parameter at each position.
status=0
build/langc check test/ir/decode.lang >/dev/null 2>"$tmp/w.err" || status=$?
build/langc build test/ir/decode.lang -o "$tmp/decode.wasm" 2>>"$tmp/w.err" || status=$?
wasm-validate "$tmp/decode.wasm" 2>>"$tmp/w.err" || status=$?
build/langc scan "$tmp/decode.wasm" >/dev/null 2>>"$tmp/w.err" || status=$?
[ "$status" -eq 0 ] || { echo "FAIL decode.lang: check, build, validate or scan: exit $status: $(head -n 1 "$tmp/w.err")"; fail=$((fail + 1)); }
decodes=0
for row in "entries:pick 2 4 9:refused 1" "entries:pick 18446744073709551615 4 9:refused 1" "entries:pick 1 4 9:4" \
  "decode:mix 2 7 0:refused 1" "decode:mix 0 7 2:refused 3" "decode:mix 2 7 2:refused 1" "decode:mix 1 7 1:7" \
  "decode:mix 0 7 1:1" "decode:late 7 2 0:refused 2" "decode:late 7 1 2:refused 3" "decode:late 7 2 2:refused 2" \
  "decode:late 7 0 18446744073709551615:refused 3" "decode:late 2 1 0:2"; do
  call=${row#*:}
  got=$(node test/run-wasm.mjs "$tmp/${row%%:*}.wasm" ${call%%:*} 2>&1) || true
  [ "$got" = "${call#*:}" ] || { echo "FAIL wasm ${row%%:*} ${call%%:*}: want ${call#*:}, got $got"; fail=$((fail + 1)); }
  decodes=$((decodes + 1))
done
echo "decode: $decodes rows checked"
# The entry named memory keeps its name and returns a word in the alternate export.
got=$(node test/run-wasm.mjs "$tmp/decode.wasm" memory@u256 18446744073709551617u 2>&1) || true
[ "$got" = "18446744073709551617u" ] ||
  { echo "FAIL wasm decode memory: want 18446744073709551617u, got $got"; fail=$((fail + 1)); }
# S4 U3a (Q-S4-4 (a)): the budget. Each module imports env.budget_left, type
# () -> i64; each entry calls it after the meter code and before the heap
# reset, and when the result is less than B (the steps of the entry in `langc
# cost`) the call gives status 2 and B. test/run-wasm.mjs takes `--budget N`
# (default 2^64 - 1) and prints `underfunded NEED`. For the first grid case of
# each entry of test/ir/decode.lang: the budget B - 1 gives `underfunded B`,
# and the budget B gives the result of the default budget (the control: not
# empty, `underfunded`, `trap` or an error).
underfunded=0
build/langc cost test/ir/decode.lang >"$tmp/ucost.txt" 2>"$tmp/w.err" ||
  { echo "FAIL underfunded: langc cost: $(head -n 1 "$tmp/w.err")"; fail=$((fail + 1)); }
build/langc ir test/ir/decode.lang | awk -f test/grid.awk >"$tmp/ucases.txt"
while read -r uname usteps urest; do
  b=${usteps#steps=}
  call=$(awk -v n="$uname" '{ m = $1; sub(/@.*/, "", m) } m == n { print; exit }' "$tmp/ucases.txt")
  [ -n "$call" ] || { echo "FAIL underfunded $uname: no grid case"; fail=$((fail + 1)); continue; }
  base=$(node test/run-wasm.mjs "$tmp/decode.wasm" $call 2>&1 </dev/null) || true
  low=$(node test/run-wasm.mjs --budget $((b - 1)) "$tmp/decode.wasm" $call 2>&1 </dev/null) || true
  at=$(node test/run-wasm.mjs --budget "$b" "$tmp/decode.wasm" $call 2>&1 </dev/null) || true
  [ "$low" = "underfunded $b" ] ||
    { echo "FAIL underfunded $call: budget $((b - 1)): want underfunded $b, got $low"; fail=$((fail + 1)); }
  case "$base" in
    "" | underfunded* | trap* | *Error*) echo "FAIL underfunded $call: the default budget gives '$base'"; fail=$((fail + 1)) ;;
  esac
  [ "$at" = "$base" ] || { echo "FAIL underfunded $call: budget $b: want $base, got $at"; fail=$((fail + 1)); }
  underfunded=$((underfunded + 2))
done <"$tmp/ucost.txt"
echo "underfunded: $underfunded rows checked"
# S3 U6a part c (D6, D7, c1, c2): the word parameters and results of
# test/ir/words.lang at values off the grid (since S3 U6b part b, test/grid.awk
# covers these entries too). A row is "NAME[@KIND] ARGS:WANT". The rows of the
# first list also run `langc eval` (NAME without @KIND). The second list is T-5
# for an Addr argument (limb 3 above 0, or limb 2 above 2^32 - 1): node only.
words=0
for row in "wAdd@u256 1u 18446744073709551615u:18446744073709551616u" \
  "wAdd@u256 340282366920938463463374607431768211456u 340282366920938463463374607431768211456u:680564733841876926926749214863536422912u" \
  "wAdd@u256 115792089237316195423570985008687907853269984665640564039457584007913129639935u 1u:0u" \
  "wSub@u256 0u 1u:0u" \
  "wSub@u256 18446744073709551616u 1u:18446744073709551615u" \
  "wLe 6277101735386680763835789423207666416102355444464034512896u 12554203470773361527671578846415332832204710888928069025792u:1" \
  "wLe 12554203470773361527671578846415332832204710888928069025792u 6277101735386680763835789423207666416102355444464034512896u:0" \
  "wEq 6277101735386680763835789423207666416102355444464034512896u 12554203470773361527671578846415332832204710888928069025792u:0" \
  "wEq 12554203470773361527671578846415332832204710888928069025792u 12554203470773361527671578846415332832204710888928069025792u:1" \
  "wNat 0xFFFFFFFFFFFFFFFFu:18446744073709551615" \
  "wNat 18446744073709551616u:0" \
  "aU@u256 0x0000000000000000000000000000000000000000:0u" \
  "aU@u256 0x0000000000000000000000000000000000000001:1u" \
  "aU@u256 0xffffffffffffffffffffffffffffffffffffffff:1461501637330902918203684832716283019655932542975u" \
  "aEq 0x00000000000000000000000000000000000000AA 0x00000000000000000000000000000000000000aa:1" \
  "aEq 0x00000000000000000000000000000000000000aa 0xffffffffffffffffffffffffffffffffffffffff:0" \
  "wMix@addr 1 0x00000000000000000000000000000000000000aa 0:0x00000000000000000000000000000000000000aa" \
  "wMix@addr 0 0x00000000000000000000000000000000000000aa 0:0x0000000000000000000000000000000000000000" \
  "wMix@addr 0 0x00000000000000000000000000000000000000aa 1:0x00000000000000000000000000000000000000aa" \
  "wMulOk 38597363079105398475569845292127082745062626459081465749169587243381715632128u 3u:0" \
  "wMulOk 38597363079105398474000569858280412554103679103279549145143998382265707003904u 3u:1" \
  "wMul@u256 38597363079105398474000569858280412554103679103279549145143998382265707003904u 3u:115792089237316195422001709574841237662311037309838647435431995146797121011712u" \
  "wMulOk 340282366920938463463374607431768211455u 340282366920938463463374607431768211457u:1" \
  "wMul@u256 340282366920938463463374607431768211455u 340282366920938463463374607431768211457u:115792089237316195423570985008687907853269984665640564039457584007913129639935u" \
  "wMulOk 57896044618658097711785492504343953926634992332820282019728792003956564819968u 2u:0" \
  "wMulOk 18446744073709551616u 6277101735386680763835789423207666416102355444464034512896u:0"; do
  call=${row%%:*}
  name=${call%% *}
  got=$(build/langc eval test/ir/words.lang ${name%@*} ${call#* } 2>&1) || true
  [ "$got" = "${row#*:}" ] || { echo "FAIL eval words $call: want ${row#*:}, got $got"; fail=$((fail + 1)); }
  got=$(node test/run-wasm.mjs "$tmp/words.wasm" $call 2>&1) || true
  [ "$got" = "${row#*:}" ] || { echo "FAIL wasm words $call: want ${row#*:}, got $got"; fail=$((fail + 1)); }
  words=$((words + 1))
done
for row in "aEq 0x10000000000000000000000000000000000000000 0x1:refused 1" \
  "aEq 0x1 0x10000000000000000000000000000000000000000:refused 2" \
  "aEq 0x10000000000000000000000000000000000000000 0x10000000000000000000000000000000000000000:refused 1" \
  "aEq 0x1000000000000000000000000000000000000000000000000 0x1:refused 1" \
  "wMix@addr 2 0x00000000000000000000000000000000000000aa 0:refused 1" \
  "wMix@addr 0 0x10000000000000000000000000000000000000000 0:refused 2" \
  "wMix@addr 0 0x00000000000000000000000000000000000000aa 2:refused 3"; do
  call=${row%%:*}
  got=$(node test/run-wasm.mjs "$tmp/words.wasm" $call 2>&1) || true
  [ "$got" = "${row#*:}" ] || { echo "FAIL wasm words $call: want ${row#*:}, got $got"; fail=$((fail + 1)); }
  words=$((words + 1))
done
echo "words: $words rows checked"
# S4 U3b: an `Entry A` result. The status of the entry is the status of the
# call (0 ok, 1 refused, 2 underfunded, Q-S4-5), and the U3a budget test
# stays: with B the steps of tier in `langc cost`, the budget B - 1 gives
# `underfunded B` and the budget B gives `ok 2`.
entrys=0
for row in "2:ok 2" "5:refused 7" "7:underfunded 9"; do
  got=$(node test/run-wasm.mjs "$tmp/entries.wasm" tier@entry "${row%%:*}" 2>&1 </dev/null) || true
  [ "$got" = "${row#*:}" ] || { echo "FAIL entry status tier ${row%%:*}: want ${row#*:}, got $got"; fail=$((fail + 1)); }
  entrys=$((entrys + 1))
done
eb=$(build/langc cost examples/entries.lang 2>&1 | awk '$1 == "tier" { sub(/^steps=/, "", $2); print $2 }')
case "$eb" in
  "" | *[!0-9]*) echo "FAIL entry status: no steps for tier in langc cost: '$eb'"; fail=$((fail + 1)) ;;
  *)
    low=$(node test/run-wasm.mjs --budget $((eb - 1)) "$tmp/entries.wasm" tier@entry 2 2>&1 </dev/null) || true
    at=$(node test/run-wasm.mjs --budget "$eb" "$tmp/entries.wasm" tier@entry 2 2>&1 </dev/null) || true
    [ "$low" = "underfunded $eb" ] || { echo "FAIL entry status: budget $((eb - 1)): want underfunded $eb, got $low"; fail=$((fail + 1)); }
    [ "$at" = "ok 2" ] || { echo "FAIL entry status: budget $eb: want ok 2, got $at"; fail=$((fail + 1)); }
    ;;
esac
entrys=$((entrys + 2))
echo "entry status: $entrys rows checked"
cat >"$tmp/entry-flag.lang" <<'EOF'
def verdict : (f : Flag) -> Entry Flag := fun (f : Flag) => ok f
EOF
if build/langc build "$tmp/entry-flag.lang" -o "$tmp/entry-flag.wasm" &&
   build/langc ir "$tmp/entry-flag.lang" >"$tmp/entry-flag.ir"; then
  entry_flag=$(awk -f test/grid.awk "$tmp/entry-flag.ir" | awk 'NR == 1 { print $1 }')
  for arg in 0 1; do
    want=$(build/langc eval "$tmp/entry-flag.lang" verdict "$arg")
    got=$(node test/run-wasm.mjs "$tmp/entry-flag.wasm" "$entry_flag" "$arg")
    [ -n "$want" ] && [ "$got" = "$want" ] ||
      { echo "FAIL Entry Flag $arg: want '$want', got '$got'"; fail=$((fail + 1)); }
  done
else
  echo "FAIL Entry Flag: could not compile fixture"
  fail=$((fail + 1))
fi
# S4 U4 (Q-S4-2 (a)): each entry exports the immutable i64 global `NAME$cost`
# with the value B (the steps of `langc cost`). Every gate module (the 14
# wasm modules and decode.lang, whose `$memory` row ran above) must match.
cg_mods=0
cg_entries=0
for f in examples/*.lang test/ir/spine.lang test/ir/lazy.lang test/ir/proof-trap.lang test/ir/words.lang test/ir/decode.lang; do
  w="$tmp/$(basename "$f" .lang).wasm"
  build/langc cost "$f" | awk '{ sub(/^steps=/, "", $2); print $1, $2 }' >"$tmp/cwant.txt" 2>"$tmp/w.err" ||
    { echo "FAIL cost globals $f: langc cost: $(head -n 1 "$tmp/w.err")"; fail=$((fail + 1)); continue; }
  if ! node test/run-wasm.mjs --costs "$w" >"$tmp/cgot.txt" 2>"$tmp/w.err"; then
    echo "FAIL cost globals $f: $(head -n 1 "$tmp/w.err")"
    fail=$((fail + 1))
    continue
  fi
  if ! cmp -s "$tmp/cwant.txt" "$tmp/cgot.txt"; then
    echo "FAIL cost globals $f: mismatch: $(diff "$tmp/cwant.txt" "$tmp/cgot.txt" | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  cg_mods=$((cg_mods + 1))
  cg_entries=$((cg_entries + $(rg -c '.' "$tmp/cwant.txt" || echo 0)))
done
echo "cost globals: $cg_mods modules, $cg_entries entries checked"
rm -rf "$tmp"

# S4 U1: `langc cost FILE` prints `NAME steps=S heap=H depth=D` for each
# entry. Each file that lowers gives one line for each `func` line of
# `langc ir`. The 3 pins are hand counts from the `langc ir` dumps.
costs=0
for f in test/ir/decode.lang test/ir/lazy.lang test/ir/proof-trap.lang test/ir/spine.lang test/ir/words.lang; do
  status=0
  lines=$(build/langc cost "$f" | rg -c '^[^ ]+ steps=[0-9]+ heap=[0-9]+ depth=1$') || status=$?
  funcs=$(build/langc ir "$f" | rg -c '^func ')
  if [ "$status" -ne 0 ] || [ "$lines" != "$funcs" ]; then
    echo "FAIL $f: cost: want $funcs lines, got $lines (exit $status)"
    fail=$((fail + 1))
  fi
  costs=$((costs + 1))
done
for row in "decode:mix steps=9 heap=0 depth=1" "decode:memory steps=3 heap=32 depth=1" "proof-trap:proofMove steps=11 heap=0 depth=1"; do
  f=test/ir/${row%%:*}.lang
  want=${row#*:}
  if ! build/langc cost "$f" | rg -qxF "$want"; then
    echo "FAIL $f: cost: want the line $want"
    fail=$((fail + 1))
  fi
  costs=$((costs + 1))
done
echo "cost: $costs rows checked"

# S4 U2: the meter. `langc build PROG -o OUT --meter` adds the mutable i64
# global `$steps`: each entry sets it to 1 + P at its start and adds 1 before
# each IR statement (Q-S4-U2-1 (a)). For each module of the wasm loop and each
# grid case, the meter module gives the result of the plain module, and the
# steps of the call are at most the steps of the entry in `langc cost`.
mt=${TMPDIR:-/tmp}/langc-meter.$$
mkdir -p "$mt"
metered=0
over=0
for f in examples/*.lang test/ir/spine.lang test/ir/lazy.lang test/ir/proof-trap.lang test/ir/words.lang; do
  p="$mt/plain.wasm"
  m="$mt/meter.wasm"
  if ! build/langc build "$f" -o "$p" 2>"$mt/m.err" || ! build/langc build "$f" -o "$m" --meter 2>>"$mt/m.err" ||
    ! wasm-validate "$m" 2>>"$mt/m.err" || ! build/langc scan "$m" >/dev/null 2>>"$mt/m.err"; then
    echo "FAIL meter $f: $(head -n 1 "$mt/m.err")"
    fail=$((fail + 1))
    continue
  fi
  build/langc ir "$f" | awk -f test/grid.awk >"$mt/cases.txt"
  build/langc cost "$f" >"$mt/cost.txt"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$mt/cost.txt" >"$mt/cwant.txt"
  if ! node test/run-wasm.mjs --costs "$m" >"$mt/cgot.txt" 2>"$mt/m.err"; then
    echo "FAIL meter cost globals $f: $(head -n 1 "$mt/m.err")"
    fail=$((fail + 1))
  elif ! cmp -s "$mt/cwant.txt" "$mt/cgot.txt"; then
    echo "FAIL meter cost globals $f: mismatch: $(diff "$mt/cwant.txt" "$mt/cgot.txt" | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs "$p" - <"$mt/cases.txt" >"$mt/plain.txt" 2>"$mt/m.err" ||
    ! node test/run-wasm.mjs "$m" - <"$mt/cases.txt" >"$mt/meter.txt" 2>>"$mt/m.err"; then
    echo "FAIL meter node $f: $(head -n 1 "$mt/m.err")"
    fail=$((fail + 1))
    continue
  fi
  metered=$((metered + $(rg -c '.' "$mt/cases.txt" || echo 0)))
  # A case is `NAME[@KIND] ARGS`; a meter line is `RESULT steps=N`; a cost line
  # is `NAME steps=S heap=H depth=D`. No cost line counts as over the bound.
  paste -d '|' "$mt/cases.txt" "$mt/plain.txt" "$mt/meter.txt" | awk -F '|' -v cf="$mt/cost.txt" '
    BEGIN { while ((getline line < cf) > 0) { split(line, a, " "); sub(/^steps=/, "", a[2]); bound[a[1]] = a[2] } }
    { name = $1; sub(/ .*/, "", name); sub(/@.*/, "", name)
      i = index($3, " steps=")
      got = i > 0 ? substr($3, 1, i - 1) : $3
      n = i > 0 ? substr($3, i + 7) : ""
      if (got != $2) print "diff " $0
      if (n == "" || !(name in bound) || n + 0 > bound[name] + 0) print "over " $0 }' >"$mt/bad.txt"
  diffs=$(rg -c '^diff ' "$mt/bad.txt" || echo 0)
  overs=$(rg -c '^over ' "$mt/bad.txt" || echo 0)
  over=$((over + overs))
  [ "$diffs" -eq 0 ] || { echo "FAIL meter $f: $diffs results differ from the plain module, first $(rg -m 1 '^diff ' "$mt/bad.txt")"; fail=$((fail + 1)); }
  [ "$overs" -eq 0 ] || { echo "FAIL meter $f: $overs cases over the bound, first $(rg -m 1 '^over ' "$mt/bad.txt")"; fail=$((fail + 1)); }
done
rm -rf "$mt"
echo "metered: $metered cases, $over over bound"

# design/DESIGN.md keeps the USER request byte-exact, so the scan skips it.
if rg -n -g '!design/DESIGN.md' '\x{2013}|\x{2014}' . >/dev/null; then
  echo "FAIL: an em-dash or en-dash is in the kit"
  fail=$((fail + 1))
fi
echo "gate: $fail failures"
[ "$fail" -eq 0 ]
