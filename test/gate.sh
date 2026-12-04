#!/bin/sh
# The kit gate. `make check` runs it from the kit directory after the build.
set -eu
fail=0

# Print "same" when the module memory minimum equals its maximum, else both values.
gate_mem_same() {
  wasm-objdump -x "$1" | awk '$2 == "memory[0]" && $3 == "pages:" { r = (substr($4, 9) == substr($5, 5)) ? "same" : $4 " " $5; print r }'
}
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
build/langc ir test/ir/entry.lang > "$tmp/entry-ir.txt" 2> "$tmp/entry-ir.err" || status=$?
if [ "$status" -ne 0 ] || [ -s "$tmp/entry-ir.err" ]; then
  echo "FAIL entry.lang: ir exit $status: $(head -n 1 "$tmp/entry-ir.err")"
  fail=$((fail + 1))
fi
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
  awk '/^state / { f=1 } END { exit !f }' "$f" && continue
  w="$tmp/$(basename "$f" .lang).wasm"
  wasms=$((wasms + 1))
  if ! build/langc build "$f" -o "$w" 2>"$tmp/w.err" || ! wasm-validate "$w" 2>>"$tmp/w.err" ||
    ! wasm-objdump -x "$w" >/dev/null 2>>"$tmp/w.err"; then
    echo "FAIL wasm $f: $(head -n 1 "$tmp/w.err")"
    fail=$((fail + 1))
    continue
  fi
  # S3 U4 (T-4): the memory does not grow: its minimum is its maximum.
  mem=$(gate_mem_same "$w")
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
  awk '/^state / { f=1 } END { exit !f }' "$f" && continue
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
  awk '/^state / { f=1 } END { exit !f }' "$f" && continue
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

# S5 U2: `langc frost` end-to-end CLI checks (RFC 9591 verify, deterministic
# --seed, OS entropy, amend-msg, 2-of-3 sign/aggregate/verify and refusals).
ft=${TMPDIR:-/tmp}/langc-frost.$$
mkdir -p "$ft"
frost_cli_n=0
e5_gpk=02f37c34b66ced1fb51c34a90bdae006901f10625cc06c4f64663b0eae87d87b4f
e5_sig=0205b6d04d3774c8929413e3c76024d54149c372d57aae62574ed74319b5ea14d0c65dde8492a7471437e6c2fe3da49b90d23f642b5c6dbe7e36089f096dd97324
got=$(build/langc frost verify --group-pk "$e5_gpk" --msg 74657374 --sig "$e5_sig") || got=ERR
[ "$got" = "ok" ] || { echo "FAIL frost verify E5: got '$got'"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

status=0
build/langc frost verify --group-pk "$e5_gpk" --msg 74657375 --sig "$e5_sig" >/dev/null 2>"$ft/err" || status=$?
[ "$status" -eq 1 ] || { echo "FAIL frost verify bad msg: want exit 1, got $status"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

# Deterministic --seed keygen produces identical output on repeat.
build/langc frost keygen --t 2 --n 3 --seed 0102030405060708 >"$ft/k0.txt" 2>"$ft/err" || { echo "FAIL frost keygen: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
build/langc frost keygen --t 2 --n 3 --seed 0102030405060708 >"$ft/k0b.txt" 2>"$ft/err" || { echo "FAIL frost keygen repeat: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
cmp -s "$ft/k0.txt" "$ft/k0b.txt" || { echo "FAIL frost keygen --seed not deterministic"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

# OS-entropy keygen (no --seed) produces distinct keys on two calls.
build/langc frost keygen --t 2 --n 3 >"$ft/kr1.txt" 2>"$ft/err" || { echo "FAIL frost keygen os 1: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
build/langc frost keygen --t 2 --n 3 >"$ft/kr2.txt" 2>"$ft/err" || { echo "FAIL frost keygen os 2: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
if cmp -s "$ft/kr1.txt" "$ft/kr2.txt"; then
  echo "FAIL frost keygen OS entropy produced identical keys"
  fail=$((fail + 1))
fi
frost_cli_n=$((frost_cli_n + 1))

# amend-msg (genesis constitution hash, epoch 1 amend-msg, and direct mode match).
fgpk=$(awk '$1 == "group_pk" { print $2 }' "$ft/k0.txt")
fsk1=$(awk '$1 == "share" && $2 == 1 { print $3 }' "$ft/k0.txt")
fsk3=$(awk '$1 == "share" && $2 == 3 { print $3 }' "$ft/k0.txt")
build/langc frost amend-msg --epoch 0 --t 2 --n 3 --group-pk "$fgpk" --members "$ft/k0.txt" --ruleset 0 >"$ft/g0.txt" 2>"$ft/err" || { echo "FAIL frost amend-msg g0: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
fch0=$(awk '$1 == "constitution_hash" { print $2 }' "$ft/g0.txt")
fp0=000000000000000000000000000000000000000000000000000000000000002a
build/langc frost amend-msg --prev "$fch0" --epoch 1 --t 2 --n 3 --group-pk "$fgpk" --members "$ft/k0.txt" --ruleset 1 --param "$fp0" >"$ft/a1.txt" 2>"$ft/err" || { echo "FAIL frost amend-msg a1: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
fch1=$(awk '$1 == "constitution_hash" { print $2 }' "$ft/a1.txt")
fam1=$(awk '$1 == "amend_msg" { print $2 }' "$ft/a1.txt")
fam1_dir=$(build/langc frost amend-msg --prev "$fch0" --epoch 1 --next "$fch1" | awk '$1 == "amend_msg" { print $2 }')
[ -n "$fam1" ] && [ "$fam1" = "$fam1_dir" ] || { echo "FAIL frost amend-msg direct mismatch: '$fam1' vs '$fam1_dir'"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

# Round 1 (commit with --seed and OS entropy), Round 2 (sign), aggregate (--members), verify.
build/langc frost commit --id 1 --share "$fsk1" --seed 11111111 >"$ft/c1.txt" 2>"$ft/err" || { echo "FAIL frost commit 1"; fail=$((fail + 1)); }
build/langc frost commit --id 3 --share "$fsk3" >"$ft/c3.txt" 2>"$ft/err" || { echo "FAIL frost commit 3"; fail=$((fail + 1)); }
# Feed commitments in reverse order (3 then 1) to verify CLI sorting.
awk '$1 == "commit"' "$ft/c3.txt" "$ft/c1.txt" >"$ft/commits.txt"
fhn1=$(awk '$1 == "hiding_nonce" { print $2 }' "$ft/c1.txt")
fbn1=$(awk '$1 == "binding_nonce" { print $2 }' "$ft/c1.txt")
fhn3=$(awk '$1 == "hiding_nonce" { print $2 }' "$ft/c3.txt")
fbn3=$(awk '$1 == "binding_nonce" { print $2 }' "$ft/c3.txt")
build/langc frost sign --id 1 --share "$fsk1" --group-pk "$fgpk" --hiding-nonce "$fhn1" --binding-nonce "$fbn1" --msg "$fam1" --commits "$ft/commits.txt" >"$ft/s1.txt" 2>"$ft/err" || { echo "FAIL frost sign 1: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
build/langc frost sign --id 3 --share "$fsk3" --group-pk "$fgpk" --hiding-nonce "$fhn3" --binding-nonce "$fbn3" --msg "$fam1" --commits "$ft/commits.txt" >"$ft/s3.txt" 2>"$ft/err" || { echo "FAIL frost sign 3: $(head -n 1 "$ft/err")"; fail=$((fail + 1)); }
cat "$ft/s1.txt" "$ft/s3.txt" >"$ft/shares.txt"
fsig=$(build/langc frost aggregate --group-pk "$fgpk" --msg "$fam1" --commits "$ft/commits.txt" --shares "$ft/shares.txt" --members "$ft/k0.txt" | awk '$1 == "sig" { print $2 }')
got=$(build/langc frost verify --group-pk "$fgpk" --msg "$fam1" --sig "$fsig") || got=ERR
[ "$got" = "ok" ] || { echo "FAIL frost e2e verify: got '$got'"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

# Tampered signature share refused with identifiable abort (FROST_BAD_SHARE).
awk '{ print "sig_share", $2, "0000000000000000000000000000000000000000000000000000000000000001" }' "$ft/s3.txt" >"$ft/bad_s3.txt"
cat "$ft/s1.txt" "$ft/bad_s3.txt" >"$ft/bad_shares.txt"
status=0
build/langc frost aggregate --group-pk "$fgpk" --msg "$fam1" --commits "$ft/commits.txt" --shares "$ft/bad_shares.txt" --members "$ft/k0.txt" >/dev/null 2>"$ft/err" || status=$?
first=$(head -n 1 "$ft/err")
case "$status:$first" in
  '1:langc: FROST_BAD_SHARE:'*'participant 3') ;;
  *) echo "FAIL frost bad share: want exit 1 FROST_BAD_SHARE participant 3, got $status: $first"; fail=$((fail + 1)) ;;
esac
frost_cli_n=$((frost_cli_n + 1))

# Tampered aggregated signature refused by verify (exit 1).
fbad_sig=0200000000000000000000000000000000000000000000000000000000000000010000000000000000000000000000000000000000000000000000000000000001
status=0
build/langc frost verify --group-pk "$fgpk" --msg "$fam1" --sig "$fbad_sig" >/dev/null 2>"$ft/err" || status=$?
[ "$status" -eq 1 ] || { echo "FAIL frost verify bad sig: want exit 1, got $status"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

# Unknown subcommand returns usage exit 2.
status=0
build/langc frost bogus >/dev/null 2>"$ft/err" || status=$?
[ "$status" -eq 2 ] || { echo "FAIL frost bogus: want exit 2, got $status"; fail=$((fail + 1)); }
frost_cli_n=$((frost_cli_n + 1))

rm -rf "$ft"
echo "frost cli: $frost_cli_n rows checked"

# S5 U3: compile-time governance chain checks and eval readers (test/gov/).
gt=$(mktemp -d "${TMPDIR:-/tmp}/langc-gov.XXXXXX")
gov_total=0
gov_bad=0
gov_eval() {
  gfile="$1"; gname="$2"; gwant="$3"
  status=0
  got=$(build/langc eval "$gfile" "$gname" 2>"$gt/err") || status=$?
  if [ "$status" -ne 0 ] || [ "$got" != "$gwant" ] || [ -s "$gt/err" ]; then
    echo "FAIL gov eval $gfile $gname: want $gwant, got exit $status: $got $(head -n 1 "$gt/err")"
    fail=$((fail + 1))
  fi
}
for prog in test/gov/ok-*.lang; do
  out=$(build/langc check "$prog" 2>&1) || true
  gov_total=$((gov_total + 1))
  if [ "$out" != "ok" ]; then
    echo "FAIL gov $prog: $out"
    fail=$((fail + 1))
  fi
done
gov_eval test/gov/ok-genesis.lang epochNow 0
gov_eval test/gov/ok-genesis.lang rulesNow 0
gov_eval test/gov/ok-genesis.lang p0 100u
gov_eval test/gov/ok-genesis.lang p9 0u
gov_eval test/gov/ok-switch.lang epochNow 1
gov_eval test/gov/ok-switch.lang rulesNow 1
gov_eval test/gov/ok-switch.lang p0 100u
gov_eval test/gov/ok-switch.lang p9 0u
gov_eval test/gov/ok-param.lang epochNow 1
gov_eval test/gov/ok-param.lang rulesNow 0
gov_eval test/gov/ok-param.lang p0 200u
gov_eval test/gov/ok-param.lang p9 0u
gov_eval test/gov/ok-rekey.lang epochNow 1
gov_eval test/gov/ok-rekey.lang rulesNow 0
gov_eval test/gov/ok-rekey.lang p0 100u
gov_eval test/gov/ok-rekey.lang p9 0u
gov_eval test/gov/ok-chain.lang epochNow 3
gov_eval test/gov/ok-chain.lang rulesNow 2
gov_eval test/gov/ok-chain.lang p0 400u
gov_eval test/gov/ok-chain.lang p9 0u

cat test/gov/ok-genesis.lang >"$gt/epoch-proof.lang"
cat >>"$gt/epoch-proof.lang" <<'EOF'

def snapshot : Nat := govEpoch
def epochZero : Eq Nat snapshot 0 := refl
EOF
status=0
build/langc check "$gt/epoch-proof.lang" > /dev/null 2>"$gt/err" || status=$?
if [ "$status" -ne 1 ] || ! rg -q '^langc: TYPE_REFL: epochZero:' "$gt/err"; then
  echo "FAIL gov epoch proof: want exit 1 TYPE_REFL, got exit $status: $(head -n 1 "$gt/err")"
  fail=$((fail + 1))
fi

for prog in test/gov/bad-*.lang; do
  status=0
  build/langc check "$prog" 2>"$gt/err" >/dev/null || status=$?
  first=$(head -n 1 "$gt/err")
  gov_total=$((gov_total + 1))
  gov_bad=$((gov_bad + 1))
  case "$status:$first" in
    '1:langc: REFUSE_GOV: '*) ;;
    *) echo "FAIL gov $prog: want exit 1 REFUSE_GOV, got exit $status: $first"; fail=$((fail + 1)) ;;
  esac
  base=${prog##*/}
  want_sub=""
  case "$base" in
    bad-sig.lang) want_sub="invalid FROST signature" ;;
    bad-skip.lang) want_sub="expected 1" ;;
    bad-replay.lang) want_sub="expected 2" ;;
    bad-half.lang) want_sub="strict majority" ;;
    bad-t1.lang) want_sub="below 2" ;;
    bad-tn.lang) want_sub="exceeds member count" ;;
    bad-point.lang) want_sub="invalid member" ;;
    bad-dup.lang) want_sub="duplicate member" ;;
    bad-ruleset.lang) want_sub="out of range" ;;
    bad-orphan.lang) want_sub="amendment without constitution" ;;
    bad-signer.lang) want_sub="invalid FROST signature" ;;
  esac
  if [ -n "$want_sub" ] && ! rg -q -F "$want_sub" "$gt/err"; then
    echo "FAIL gov $base: expected '$want_sub' in: $first"
    fail=$((fail + 1))
  fi
done

# Non-governed programs using governance readers refuse with REFUSE_GOV.
for expr in 'def e : Nat := govEpoch' 'def r : Nat := govRuleset' 'def p : U256 := govParam 0'; do
  printf '%s
' "$expr" >"$gt/nongov.lang"
  status=0
  build/langc check "$gt/nongov.lang" 2>"$gt/err" >/dev/null || status=$?
  first=$(head -n 1 "$gt/err")
  case "$status:$first" in
    '1:langc: REFUSE_GOV: '*'add a constitution declaration') ;;
    *) echo "FAIL nongov reader ($expr): got exit $status: $first"; fail=$((fail + 1)) ;;
  esac
done

# S5 U4a (D8): dynamic govParam lowers cleanly to IR with empty stderr.
cat test/gov/ok-genesis.lang >"$gt/lower.lang"
printf '
def dynParam : Nat -> U256 := fun i => govParam i
' >>"$gt/lower.lang"
status=0
build/langc ir "$gt/lower.lang" 2>"$gt/err" >/dev/null || status=$?
first=$(head -n 1 "$gt/err")
if [ "$status" -ne 0 ] || [ -s "$gt/err" ]; then
  echo "FAIL gov lower: got exit $status: $first"
  fail=$((fail + 1))
fi

rm -rf "$gt"
echo "governance: $gov_total chains checked, $gov_bad bad chains refused"

# S5 U4a (D8): Wasm lowering of governance state and readers (plain + meter).
gw=$(mktemp -d "${TMPDIR:-/tmp}/langc-govwasm.XXXXXX")
cat test/gov/ok-chain.lang >"$gw/dyn.lang"
printf '
def dynParam : Nat -> U256 := fun i => govParam i
' >>"$gw/dyn.lang"
gw_mods=0
gw_cases=0
gw_bad=0
gw_over=0
for f in test/gov/ok-*.lang "$gw/dyn.lang"; do
  p="$gw/$(basename "$f" .lang).wasm"
  m="$gw/$(basename "$f" .lang)-meter.wasm"
  gw_mods=$((gw_mods + 1))
  if ! build/langc build "$f" -o "$p" 2>"$gw/w.err" || ! build/langc build "$f" -o "$m" --meter 2>>"$gw/w.err" ||
    ! wasm-validate "$p" 2>>"$gw/w.err" || ! wasm-validate "$m" 2>>"$gw/w.err" ||
    ! wasm-objdump -x "$p" >/dev/null 2>>"$gw/w.err"; then
    echo "FAIL gov wasm $f: $(head -n 1 "$gw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  mem=$(gate_mem_same "$p")
  [ "$mem" = "same" ] || { echo "FAIL gov wasm $f: memory minimum and maximum: want the same, got $mem"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$p" >"$gw/scan.out" 2>"$gw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL gov scan $f: exit $status: $(head -n 1 "$gw/w.err")$(head -n 1 "$gw/scan.out")"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$m" >"$gw/scanm.out" 2>"$gw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL gov scan meter $f: exit $status: $(head -n 1 "$gw/w.err")$(head -n 1 "$gw/scanm.out")"; fail=$((fail + 1)); }
  build/langc ir "$f" | awk -f test/grid.awk >"$gw/cases.txt"
  : >"$gw/want.txt"
  while read -r call; do
    status=0
    name=${call%% *}
    want=$(build/langc eval "$f" ${name%@*} ${call#"$name"} 2>/dev/null) || status=$?
    [ "$status" -eq 0 ] || want="eval-exit-$status"
    echo "$want" >>"$gw/want.txt"
  done <"$gw/cases.txt"
  if ! node test/run-wasm.mjs "$p" - <"$gw/cases.txt" >"$gw/plain.txt" 2>"$gw/w.err"; then
    echo "FAIL gov node $f: $(head -n 1 "$gw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  gw_cases=$((gw_cases + $(rg -c '.' "$gw/cases.txt" || echo 0)))
  paste -d '|' "$gw/cases.txt" "$gw/want.txt" "$gw/plain.txt" | awk -F '|' '$2 != $3' >"$gw/bad.txt"
  bad=$(rg -c '.' "$gw/bad.txt" || echo 0)
  gw_bad=$((gw_bad + bad))
  [ "$bad" -eq 0 ] || { echo "FAIL gov differential $f: $bad mismatches, first $(head -n 1 "$gw/bad.txt")"; fail=$((fail + 1)); }
  build/langc cost "$f" >"$gw/cost.txt"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$gw/cost.txt" >"$gw/cwant.txt"
  if ! node test/run-wasm.mjs --costs "$p" >"$gw/cgot.txt" 2>"$gw/w.err"; then
    echo "FAIL gov cost globals $f: $(head -n 1 "$gw/w.err")"
    fail=$((fail + 1))
  elif ! cmp -s "$gw/cwant.txt" "$gw/cgot.txt"; then
    echo "FAIL gov cost globals $f: mismatch: $(diff "$gw/cwant.txt" "$gw/cgot.txt" | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs --costs "$m" >"$gw/cmgot.txt" 2>"$gw/w.err"; then
    echo "FAIL gov meter cost globals $f: $(head -n 1 "$gw/w.err")"
    fail=$((fail + 1))
  elif ! cmp -s "$gw/cwant.txt" "$gw/cmgot.txt"; then
    echo "FAIL gov meter cost globals $f: mismatch: $(diff "$gw/cwant.txt" "$gw/cmgot.txt" | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs "$m" - <"$gw/cases.txt" >"$gw/meter.txt" 2>"$gw/w.err"; then
    echo "FAIL gov meter node $f: $(head -n 1 "$gw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  paste -d '|' "$gw/cases.txt" "$gw/plain.txt" "$gw/meter.txt" | awk -F '|' -v cf="$gw/cost.txt" '
    BEGIN { while ((getline line < cf) > 0) { split(line, a, " "); sub(/^steps=/, "", a[2]); bound[a[1]] = a[2] } }
    { name = $1; sub(/ .*/, "", name); sub(/@.*/, "", name)
      i = index($3, " steps=")
      got = i > 0 ? substr($3, 1, i - 1) : $3
      n = i > 0 ? substr($3, i + 7) : ""
      if (got != $2) print "diff " $0
      if (n == "" || !(name in bound) || n + 0 > bound[name] + 0) print "over " $0 }' >"$gw/mbad.txt"
  diffs=$(rg -c '^diff ' "$gw/mbad.txt" || echo 0)
  overs=$(rg -c '^over ' "$gw/mbad.txt" || echo 0)
  gw_over=$((gw_over + overs))
  [ "$diffs" -eq 0 ] || { echo "FAIL gov meter $f: $diffs results differ from the plain module, first $(rg -m 1 '^diff ' "$gw/mbad.txt")"; fail=$((fail + 1)); }
  [ "$overs" -eq 0 ] || { echo "FAIL gov meter $f: $overs cases over the bound, first $(rg -m 1 '^over ' "$gw/mbad.txt")"; fail=$((fail + 1)); }
done
rm -rf "$gw"
echo "gov wasm: $gw_mods modules, $gw_cases cases, $gw_bad mismatches, $gw_over over bound"

# S5 U4b (D8): zero-trap Wasm MVP RFC 9591 FROST verifier core.
fw=$(mktemp -d "${TMPDIR:-/tmp}/langc-frostwasm.XXXXXX")
if ! build/fronttool --frost-wasm "$fw" 2>"$fw/err"; then
  echo "FAIL frost wasm emit: $(head -n 1 "$fw/err")"
  fail=$((fail + 1))
elif ! wasm-validate "$fw/frost.wasm" 2>"$fw/err" || ! wasm-objdump -x "$fw/frost.wasm" >/dev/null 2>>"$fw/err"; then
  echo "FAIL frost wasm validate: $(head -n 1 "$fw/err")"
  fail=$((fail + 1))
else
  mem=$(gate_mem_same "$fw/frost.wasm")
  [ "$mem" = "same" ] || { echo "FAIL frost wasm memory: want min == max, got $mem"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$fw/frost.wasm" >"$fw/scan.out" 2>"$fw/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL frost wasm scan: exit $status: $(head -n 1 "$fw/err")$(head -n 1 "$fw/scan.out")"; fail=$((fail + 1)); }
  if ! node test/run-wasm.mjs --frost "$fw/frost.wasm" "$fw/frost-vectors.txt" >"$fw/out" 2>"$fw/err"; then
    echo "FAIL frost wasm run: $(head -n 1 "$fw/err")$(head -n 1 "$fw/out")"
    fail=$((fail + 1))
  else
    cat "$fw/out"
  fi
fi
rm -rf "$fw"

# S6 U1/U2 (D5, D6): zero-trap Wasm MVP Keccak-256, BN254 G1, and bLSAG core.
bw=$(mktemp -d "${TMPDIR:-/tmp}/langc-bn254wasm.XXXXXX")
if ! build/fronttool --bn254-wasm "$bw" 2>"$bw/err"; then
  echo "FAIL bn254 wasm emit: $(head -n 1 "$bw/err")"
  fail=$((fail + 1))
elif ! wasm-validate "$bw/bn254.wasm" 2>"$bw/err" || ! wasm-objdump -x "$bw/bn254.wasm" >/dev/null 2>>"$bw/err"; then
  echo "FAIL bn254 wasm validate: $(head -n 1 "$bw/err")"
  fail=$((fail + 1))
else
  mem=$(gate_mem_same "$bw/bn254.wasm")
  [ "$mem" = "same" ] || { echo "FAIL bn254 wasm memory: want min == max, got $mem"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$bw/bn254.wasm" >"$bw/scan.out" 2>"$bw/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL bn254 wasm scan: exit $status: $(head -n 1 "$bw/err")$(head -n 1 "$bw/scan.out")"; fail=$((fail + 1)); }
  if ! node test/run-wasm.mjs --bn254 "$bw/bn254.wasm" "$bw/bn254-vectors.txt" >"$bw/out" 2>"$bw/err"; then
    echo "FAIL bn254 wasm run: $(head -n 1 "$bw/err")$(head -n 1 "$bw/out")"
    fail=$((fail + 1))
  else
    got=$(cat "$bw/out")
    want="bn254 wasm: 81 vectors checked, 23 refusals, 0 mismatches"
    [ "$got" = "$want" ] || { echo "FAIL bn254 wasm line: want '$want', got '$got'"; fail=$((fail + 1)); }
    echo "$got"
  fi
fi
rm -rf "$bw"

# S5 U4c (D12): Wasm amend export and live self-amendment (plain + meter).
aw=$(mktemp -d "${TMPDIR:-/tmp}/langc-amend.XXXXXX")
if ! build/langc build test/gov/ok-genesis.lang -o "$aw/plain.wasm" 2>"$aw/err" ||
  ! build/langc build test/gov/ok-genesis.lang -o "$aw/meter.wasm" --meter 2>>"$aw/err" ||
  ! wasm-validate "$aw/plain.wasm" 2>>"$aw/err" || ! wasm-validate "$aw/meter.wasm" 2>>"$aw/err" ||
  ! wasm-objdump -x "$aw/plain.wasm" >/dev/null 2>>"$aw/err"; then
  echo "FAIL amend build/validate: $(head -n 1 "$aw/err")"
  fail=$((fail + 1))
else
  mem=$(gate_mem_same "$aw/plain.wasm")
  [ "$mem" = "same" ] || { echo "FAIL amend memory: want min == max, got $mem"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$aw/plain.wasm" >"$aw/scanp.out" 2>"$aw/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL amend scan plain: exit $status: $(head -n 1 "$aw/err")$(head -n 1 "$aw/scanp.out")"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$aw/meter.wasm" >"$aw/scanm.out" 2>"$aw/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL amend scan meter: exit $status: $(head -n 1 "$aw/err")$(head -n 1 "$aw/scanm.out")"; fail=$((fail + 1)); }
  if ! node test/run-wasm.mjs --amend "$aw/plain.wasm" test/gov/amend/amend-rows.txt >"$aw/plain.out" 2>"$aw/err"; then
    echo "FAIL amend plain: $(head -n 1 "$aw/err")$(head -n 1 "$aw/plain.out")"
    fail=$((fail + 1))
  elif ! node test/run-wasm.mjs --amend "$aw/meter.wasm" test/gov/amend/amend-rows.txt --meter >"$aw/meter.out" 2>"$aw/err"; then
    echo "FAIL amend meter: $(head -n 1 "$aw/err")$(head -n 1 "$aw/meter.out")"
    fail=$((fail + 1))
  elif ! cmp -s "$aw/plain.out" "$aw/meter.out"; then
    echo "FAIL amend plain vs meter output mismatch"
    fail=$((fail + 1))
  else
    cat "$aw/meter.out"
  fi
fi
rm -rf "$aw"

# S6 U3 (Q-S3-15 (a), Q-S6-3 (a), Q-S6-5 (a)): Wasm lowering of all 11
# crypto ops, weighted fe_mul + keccak_perm cost ticks, exact call depth D,
# underfunded checks, --meter, unified gov+bn254 module, and unapplied closure.
cw=$(mktemp -d "${TMPDIR:-/tmp}/langc-cryptowasm.XXXXXX")
cw_mods=0
cw_cases=0
cw_bad=0
cw_over=0
for f in test/ir/crypto.lang test/ir/zk-wasm.lang test/restrict/hash.lang test/restrict/bn254.lang test/restrict/zk.lang; do
  cw_mods=$((cw_mods + 1))
  p="$cw/plain.wasm"
  m="$cw/meter.wasm"
  if ! build/langc check "$f" >/dev/null 2>"$cw/w.err" ||
    ! build/langc build "$f" -o "$p" 2>>"$cw/w.err" ||
    ! build/langc build "$f" -o "$m" --meter 2>>"$cw/w.err" ||
    ! wasm-validate "$p" 2>>"$cw/w.err" || ! wasm-validate "$m" 2>>"$cw/w.err" ||
    ! wasm-objdump -x "$p" >/dev/null 2>>"$cw/w.err"; then
    echo "FAIL crypto wasm $f: $(head -n 1 "$cw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  mem=$(gate_mem_same "$p")
  [ "$mem" = "same" ] || { echo "FAIL crypto wasm $f: memory min != max: $mem"; fail=$((fail + 1)); }
  memm=$(gate_mem_same "$m")
  [ "$memm" = "same" ] || { echo "FAIL crypto wasm meter $f: memory min != max: $memm"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$p" >"$cw/scanp.out" 2>"$cw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL crypto scan plain $f: exit $status: $(head -n 1 "$cw/w.err")$(head -n 1 "$cw/scanp.out")"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$m" >"$cw/scanm.out" 2>"$cw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL crypto scan meter $f: exit $status: $(head -n 1 "$cw/w.err")$(head -n 1 "$cw/scanm.out")"; fail=$((fail + 1)); }
  build/langc ir "$f" | awk -f test/grid.awk >"$cw/cases.txt"
  : >"$cw/want.txt"
  while read -r call; do
    status=0
    name=${call%% *}
    want=$(build/langc eval "$f" ${name%@*} ${call#"$name"} 2>/dev/null) || status=$?
    [ "$status" -eq 0 ] || want="eval-exit-$status"
    echo "$want" >>"$cw/want.txt"
  done <"$cw/cases.txt"
  if ! node test/run-wasm.mjs "$p" - <"$cw/cases.txt" >"$cw/plain.txt" 2>"$cw/w.err"; then
    echo "FAIL crypto node $f: $(head -n 1 "$cw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  cw_cases=$((cw_cases + $(rg -c '.' "$cw/cases.txt" || echo 0)))
  paste -d '|' "$cw/cases.txt" "$cw/want.txt" "$cw/plain.txt" | awk -F '|' '$2 != $3' >"$cw/bad.txt"
  bad=$(rg -c '.' "$cw/bad.txt" || echo 0)
  cw_bad=$((cw_bad + bad))
  [ "$bad" -eq 0 ] || { echo "FAIL crypto differential $f: $bad mismatches, first $(head -n 1 "$cw/bad.txt")"; fail=$((fail + 1)); }
  build/langc cost "$f" >"$cw/cost.txt"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$cw/cost.txt" >"$cw/cwant.txt"
  if ! node test/run-wasm.mjs --costs "$p" >"$cw/cgot.txt" 2>"$cw/w.err" || ! cmp -s "$cw/cwant.txt" "$cw/cgot.txt"; then
    echo "FAIL crypto cost globals $f: $(head -n 1 "$cw/w.err") $(diff "$cw/cwant.txt" "$cw/cgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs --costs "$m" >"$cw/cmgot.txt" 2>"$cw/w.err" || ! cmp -s "$cw/cwant.txt" "$cw/cmgot.txt"; then
    echo "FAIL crypto meter cost globals $f: $(head -n 1 "$cw/w.err") $(diff "$cw/cwant.txt" "$cw/cmgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs "$m" - <"$cw/cases.txt" >"$cw/meter.txt" 2>"$cw/w.err"; then
    echo "FAIL crypto meter node $f: $(head -n 1 "$cw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  paste -d '|' "$cw/cases.txt" "$cw/plain.txt" "$cw/meter.txt" | awk -F '|' -v cf="$cw/cost.txt" '
    BEGIN { while ((getline line < cf) > 0) { split(line, a, " "); sub(/^steps=/, "", a[2]); bound[a[1]] = a[2] } }
    { name = $1; sub(/ .*/, "", name); sub(/@.*/, "", name)
      i = index($3, " steps=")
      got = i > 0 ? substr($3, 1, i - 1) : $3
      n = i > 0 ? substr($3, i + 7) : ""
      if (got != $2) print "diff " $0
      if (n == "" || !(name in bound) || n + 0 > bound[name] + 0) print "over " $0 }' >"$cw/mbad.txt"
  diffs=$(rg -c '^diff ' "$cw/mbad.txt" || echo 0)
  overs=$(rg -c '^over ' "$cw/mbad.txt" || echo 0)
  cw_over=$((cw_over + overs))
  [ "$diffs" -eq 0 ] || { echo "FAIL crypto meter $f: $diffs results differ, first $(rg -m 1 '^diff ' "$cw/mbad.txt")"; fail=$((fail + 1)); }
  [ "$overs" -eq 0 ] || { echo "FAIL crypto meter $f: $overs over bound, first $(rg -m 1 '^over ' "$cw/mbad.txt")"; fail=$((fail + 1)); }
  # Underfunded check (budget B - 1 vs B) on the deepest entry of this module.
  uinfo=$(awk '{ d = $4; sub(/^depth=/, "", d); s = $2; sub(/^steps=/, "", s); if (d + 0 > bd || (d + 0 == bd && s + 0 > bs)) { bd = d + 0; bs = s + 0; bn = $1 } } END { print bn, bs, bd }' "$cw/cost.txt")
  set -- $uinfo
  uname=$1; ubound=$2; udepth=$3
  [ "$udepth" -ge 3 ] || { echo "FAIL crypto depth $f: want depth >= 3 for $uname, got $udepth"; fail=$((fail + 1)); }
  ucall=$(awk -v n="$uname" '{ k = $1; sub(/@.*/, "", k) } k == n { print; exit }' "$cw/cases.txt")
  ubase=$(node test/run-wasm.mjs "$p" $ucall 2>&1 </dev/null) || true
  ulow=$(node test/run-wasm.mjs --budget $((ubound - 1)) "$p" $ucall 2>&1 </dev/null) || true
  uat=$(node test/run-wasm.mjs --budget "$ubound" "$p" $ucall 2>&1 </dev/null) || true
  [ "$ulow" = "underfunded $ubound" ] || { echo "FAIL crypto underfunded $f $uname: want underfunded $ubound, got $ulow"; fail=$((fail + 1)); }
  [ "$uat" = "$ubase" ] || { echo "FAIL crypto budget $f $uname: want $ubase, got $uat"; fail=$((fail + 1)); }
done
# Exact depth pins across all 8 crypto intrinsics (T-9).
for pin in \
  "test/ir/crypto.lang:h2:depth=3" \
  "test/ir/crypto.lang:g1Ok:depth=3" \
  "test/ir/crypto.lang:addOnly:depth=5" \
  "test/ir/crypto.lang:addX:depth=6" \
  "test/ir/crypto.lang:addNegY:depth=6" \
  "test/ir/crypto.lang:mulX:depth=6" \
  "test/ir/crypto.lang:keyOf:depth=4" \
  "test/ir/crypto.lang:hpX:depth=4" \
  "test/ir/zk-wasm.lang:signOk:depth=8" \
  "test/ir/zk-wasm.lang:signVerify:depth=8" \
  "test/restrict/zk.lang:verdictWithX:depth=8"; do
  pf=${pin%%:*}; rest=${pin#*:}; pn=${rest%%:*}; pd=${rest#*:}
  if ! build/langc cost "$pf" | awk -v n="$pn" -v d="$pd" '$1 == n && $4 == d { ok = 1 } END { exit !ok }'; then
    echo "FAIL crypto depth pin $pf $pn: want $pd"
    fail=$((fail + 1))
  fi
done
# Unified gov + bn254 module: shared fe_*/ec0_*, Section 11 data, differential, --meter, and live amend.
cat test/gov/ok-genesis.lang >"$cw/gov-crypto.lang"
cat >>"$cw/gov-crypto.lang" <<'EOF'
def hParam : U256 -> U256 := fun (w : U256) => hash (govParam 0) w
def k0g : U256 := zkKey 0
def p0g : G1 := ecMul g1Gen k0g
def r1g : List G1 := cons p0g nil
def sigOkGov : Flag -> Flag := fun (f : Flag) => option flagNo (fun (s : List U256) => zkVerifyAt r1g (govParam 0) (flagIf f 9u 8u) s) (zkSignAt r1g k0g (govParam 0) 9u)
EOF
if ! build/langc build "$cw/gov-crypto.lang" -o "$cw/gc-plain.wasm" 2>"$cw/w.err" ||
  ! build/langc build "$cw/gov-crypto.lang" -o "$cw/gc-meter.wasm" --meter 2>>"$cw/w.err" ||
  ! wasm-validate "$cw/gc-plain.wasm" 2>>"$cw/w.err" || ! wasm-validate "$cw/gc-meter.wasm" 2>>"$cw/w.err" ||
  ! build/langc scan "$cw/gc-plain.wasm" >/dev/null 2>>"$cw/w.err" ||
  ! build/langc scan "$cw/gc-meter.wasm" >/dev/null 2>>"$cw/w.err"; then
  echo "FAIL gov+crypto build/scan: $(head -n 1 "$cw/w.err")"
  fail=$((fail + 1))
else
  [ "$(gate_mem_same "$cw/gc-plain.wasm")" = "same" ] || { echo "FAIL gov+crypto memory min != max"; fail=$((fail + 1)); }
  build/langc cost "$cw/gov-crypto.lang" >"$cw/gc-cost.txt"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$cw/gc-cost.txt" >"$cw/gc-cwant.txt"
  node test/run-wasm.mjs --costs "$cw/gc-plain.wasm" >"$cw/gc-cgot.txt" 2>"$cw/w.err" &&
    cmp -s "$cw/gc-cwant.txt" "$cw/gc-cgot.txt" || { echo "FAIL gov+crypto cost globals"; fail=$((fail + 1)); }
  gc_h_want=$(build/langc eval "$cw/gov-crypto.lang" hParam 7u)
  gc_h_got=$(node test/run-wasm.mjs "$cw/gc-plain.wasm" hParam@u256 7u)
  [ "$gc_h_got" = "$gc_h_want" ] || { echo "FAIL gov+crypto hParam: want $gc_h_want, got $gc_h_got"; fail=$((fail + 1)); }
  gc_s_yes=$(node test/run-wasm.mjs "$cw/gc-plain.wasm" sigOkGov 1)
  gc_s_no=$(node test/run-wasm.mjs "$cw/gc-plain.wasm" sigOkGov 0)
  [ "$gc_s_yes" = "1" ] && [ "$gc_s_no" = "0" ] || { echo "FAIL gov+crypto sigOkGov: got $gc_s_yes / $gc_s_no"; fail=$((fail + 1)); }
  if ! node test/run-wasm.mjs --amend "$cw/gc-plain.wasm" test/gov/amend/amend-rows.txt >"$cw/gc-am-p.out" 2>"$cw/w.err" ||
    ! node test/run-wasm.mjs --amend "$cw/gc-meter.wasm" test/gov/amend/amend-rows.txt --meter >"$cw/gc-am-m.out" 2>>"$cw/w.err" ||
    ! cmp -s "$cw/gc-am-p.out" "$cw/gc-am-m.out"; then
    echo "FAIL gov+crypto amend: $(head -n 1 "$cw/w.err")"
    fail=$((fail + 1))
  fi
fi
# Unapplied crypto op refuses with REFUSE_RUNTIME_CLOSURE (old word refusal removed).
cat >"$cw/crypto-closure.lang" <<'EOF'
def hfun : U256 -> U256 -> U256 := hash
def bad : (f : Flag) -> Nat := fun (f : Flag) => option 0 (fun (g : U256 -> U256 -> U256) => 1) (flagIf f (some hfun) none)
EOF
build/langc check "$cw/crypto-closure.lang" >/dev/null 2>"$cw/w.err" || { echo "FAIL crypto-closure check: $(head -n 1 "$cw/w.err")"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir "$cw/crypto-closure.lang" 2>&1 >/dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_RUNTIME_CLOSURE: "*) ;;
  *) echo "FAIL crypto-closure: want exit 1 REFUSE_RUNTIME_CLOSURE, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
rm -rf "$cw"
echo "crypto wasm: $cw_mods modules, $cw_cases cases, $cw_bad mismatches, $cw_over over bound"

# S6 U4 (Q-S6-4 (a)): Wasm lowering of OP_ENTRY_ELIM (3-arm switch) and
# bounded Map K V (uniform 32-byte scratch overlay nodes), differential grid,
# --meter bounds, cost globals, scan 0 traps, and unapplied closure refusals.
mw=$(mktemp -d "${TMPDIR:-/tmp}/langc-mapwasm.XXXXXX")
mw_mods=0
mw_cases=0
mw_bad=0
mw_over=0
for f in test/ir/entry.lang test/ir/maps.lang test/restrict/maps.lang; do
  mw_mods=$((mw_mods + 1))
  p="$mw/plain.wasm"
  m="$mw/meter.wasm"
  if ! build/langc check "$f" >/dev/null 2>"$mw/w.err" ||
    ! build/langc build "$f" -o "$p" 2>>"$mw/w.err" ||
    ! build/langc build "$f" -o "$m" --meter 2>>"$mw/w.err" ||
    ! wasm-validate "$p" 2>>"$mw/w.err" || ! wasm-validate "$m" 2>>"$mw/w.err" ||
    ! wasm-objdump -x "$p" >/dev/null 2>>"$mw/w.err"; then
    echo "FAIL map wasm $f: $(head -n 1 "$mw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  mem=$(gate_mem_same "$p")
  [ "$mem" = "same" ] || { echo "FAIL map wasm $f: memory min != max: $mem"; fail=$((fail + 1)); }
  memm=$(gate_mem_same "$m")
  [ "$memm" = "same" ] || { echo "FAIL map wasm meter $f: memory min != max: $memm"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$p" >"$mw/scanp.out" 2>"$mw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL map scan plain $f: exit $status: $(head -n 1 "$mw/w.err")$(head -n 1 "$mw/scanp.out")"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$m" >"$mw/scanm.out" 2>"$mw/w.err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL map scan meter $f: exit $status: $(head -n 1 "$mw/w.err")$(head -n 1 "$mw/scanm.out")"; fail=$((fail + 1)); }
  build/langc ir "$f" | awk -f test/grid.awk >"$mw/cases.txt"
  : >"$mw/want.txt"
  while read -r call; do
    status=0
    name=${call%% *}
    want=$(build/langc eval "$f" ${name%@*} ${call#"$name"} 2>/dev/null) || status=$?
    [ "$status" -eq 0 ] || want="eval-exit-$status"
    echo "$want" >>"$mw/want.txt"
  done <"$mw/cases.txt"
  if ! node test/run-wasm.mjs "$p" - <"$mw/cases.txt" >"$mw/plain.txt" 2>"$mw/w.err"; then
    echo "FAIL map node $f: $(head -n 1 "$mw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  mw_cases=$((mw_cases + $(rg -c '.' "$mw/cases.txt" || echo 0)))
  paste -d '|' "$mw/cases.txt" "$mw/want.txt" "$mw/plain.txt" | awk -F '|' '$2 != $3' >"$mw/bad.txt"
  bad=$(rg -c '.' "$mw/bad.txt" || echo 0)
  mw_bad=$((mw_bad + bad))
  [ "$bad" -eq 0 ] || { echo "FAIL map differential $f: $bad mismatches, first $(head -n 1 "$mw/bad.txt")"; fail=$((fail + 1)); }
  build/langc cost "$f" >"$mw/cost.txt"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$mw/cost.txt" >"$mw/cwant.txt"
  if ! node test/run-wasm.mjs --costs "$p" >"$mw/cgot.txt" 2>"$mw/w.err" || ! cmp -s "$mw/cwant.txt" "$mw/cgot.txt"; then
    echo "FAIL map cost globals $f: $(head -n 1 "$mw/w.err") $(diff "$mw/cwant.txt" "$mw/cgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs --costs "$m" >"$mw/cmgot.txt" 2>"$mw/w.err" || ! cmp -s "$mw/cwant.txt" "$mw/cmgot.txt"; then
    echo "FAIL map meter cost globals $f: $(head -n 1 "$mw/w.err") $(diff "$mw/cwant.txt" "$mw/cmgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs "$m" - <"$mw/cases.txt" >"$mw/meter.txt" 2>"$mw/w.err"; then
    echo "FAIL map meter node $f: $(head -n 1 "$mw/w.err")"
    fail=$((fail + 1))
    continue
  fi
  paste -d '|' "$mw/cases.txt" "$mw/plain.txt" "$mw/meter.txt" | awk -F '|' -v cf="$mw/cost.txt" '
    BEGIN { while ((getline line < cf) > 0) { split(line, a, " "); sub(/^steps=/, "", a[2]); bound[a[1]] = a[2] } }
    { name = $1; sub(/ .*/, "", name); sub(/@.*/, "", name)
      i = index($3, " steps=")
      got = i > 0 ? substr($3, 1, i - 1) : $3
      n = i > 0 ? substr($3, i + 7) : ""
      if (got != $2) print "diff " $0
      if (n == "" || !(name in bound) || n + 0 > bound[name] + 0) print "over " $0 }' >"$mw/mbad.txt"
  diffs=$(rg -c '^diff ' "$mw/mbad.txt" || echo 0)
  overs=$(rg -c '^over ' "$mw/mbad.txt" || echo 0)
  mw_over=$((mw_over + overs))
  [ "$diffs" -eq 0 ] || { echo "FAIL map meter $f: $diffs results differ from the plain module, first $(rg -m 1 '^diff ' "$mw/mbad.txt")"; fail=$((fail + 1)); }
  [ "$overs" -eq 0 ] || { echo "FAIL map meter $f: $overs over bound, first $(rg -m 1 '^over ' "$mw/mbad.txt")"; fail=$((fail + 1)); }
done
# Unapplied mapGet and entry refuse with REFUSE_RUNTIME_CLOSURE.
cat >"$mw/map-closure.lang" <<'EOF'
def mgfun : Map Nat Nat -> Nat -> Nat := mapGet
def badMap : (f : Flag) -> Nat := fun (f : Flag) => option 0 (fun (g : Map Nat Nat -> Nat -> Nat) => 1) (flagIf f (some mgfun) none)
EOF
build/langc check "$mw/map-closure.lang" >/dev/null 2>"$mw/w.err" || { echo "FAIL map-closure check: $(head -n 1 "$mw/w.err")"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir "$mw/map-closure.lang" 2>&1 >/dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_RUNTIME_CLOSURE: "*) ;;
  *) echo "FAIL map-closure: want exit 1 REFUSE_RUNTIME_CLOSURE, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
cat >"$mw/entry-closure.lang" <<'EOF'
def efun : (Nat -> Nat) -> (Nat -> Nat) -> (Nat -> Nat) -> Entry Nat -> Nat := entry
def badEntry : (f : Flag) -> Nat := fun (f : Flag) => option 0 (fun (g : (Nat -> Nat) -> (Nat -> Nat) -> (Nat -> Nat) -> Entry Nat -> Nat) => 1) (flagIf f (some efun) none)
EOF
build/langc check "$mw/entry-closure.lang" >/dev/null 2>"$mw/w.err" || { echo "FAIL entry-closure check: $(head -n 1 "$mw/w.err")"; fail=$((fail + 1)); }
status=0
first=$(build/langc ir "$mw/entry-closure.lang" 2>&1 >/dev/null) || status=$?
case "$status:$first" in
  "1:langc: REFUSE_RUNTIME_CLOSURE: "*) ;;
  *) echo "FAIL entry-closure: want exit 1 REFUSE_RUNTIME_CLOSURE, got exit $status: $first"; fail=$((fail + 1)) ;;
esac
rm -rf "$mw"
echo "map wasm: $mw_mods modules, $mw_cases cases, $mw_bad mismatches, $mw_over over bound"

ew=$(mktemp -d "${TMPDIR:-/tmp}/langc-erc3643.XXXXXX")
# Swapping persistent map fields must read both tables before committing.
printf '0\n9\n11\n7\n' > "$ew/map-copy.want"
for meter in '' --meter; do
  if ! build/langc build test/ir/state-map-copy.lang -o "$ew/map-copy.wasm" $meter ||
    ! build/langc scan "$ew/map-copy.wasm" > "$ew/map-copy.scan" ||
    ! printf 'swapMaps\nleftOne\nleftTwo\nrightOne\n' |
      node test/run-wasm.mjs "$ew/map-copy.wasm" - > "$ew/map-copy.got" ||
    ! cut -d " " -f 1 "$ew/map-copy.got" > "$ew/map-copy.values" ||
    ! cmp -s "$ew/map-copy.want" "$ew/map-copy.values"; then
    echo "FAIL state map copy $meter"
    fail=$((fail + 1))
  fi
done

# S6 U5 (Q-S6-4 (a), Q-S6-6 (a)): stateful ERC-3643 contract ABI on Wasm,
# governed examples/erc3643.lang, live FROST amend, bLSAG register, Broken
# forced transfer, underfunded and MAP_CAP=64 refusals, plain + meter vs eval.
if ! build/langc check examples/erc3643.lang >/dev/null 2>"$ew/err" ||
  ! build/langc build examples/erc3643.lang -o "$ew/plain.wasm" 2>>"$ew/err" ||
  ! build/langc build examples/erc3643.lang -o "$ew/meter.wasm" --meter 2>>"$ew/err" ||
  ! wasm-validate "$ew/plain.wasm" 2>>"$ew/err" || ! wasm-validate "$ew/meter.wasm" 2>>"$ew/err" ||
  ! wasm-objdump -x "$ew/plain.wasm" >/dev/null 2>>"$ew/err"; then
  echo "FAIL erc3643 build/validate: $(head -n 1 "$ew/err")"
  fail=$((fail + 1))
else
  mem=$(gate_mem_same "$ew/plain.wasm")
  [ "$mem" = "same" ] || { echo "FAIL erc3643 memory plain: want min == max, got $mem"; fail=$((fail + 1)); }
  memm=$(gate_mem_same "$ew/meter.wasm")
  [ "$memm" = "same" ] || { echo "FAIL erc3643 memory meter: want min == max, got $memm"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$ew/plain.wasm" >"$ew/scanp.out" 2>"$ew/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL erc3643 scan plain: exit $status: $(head -n 1 "$ew/err")$(head -n 1 "$ew/scanp.out")"; fail=$((fail + 1)); }
  status=0
  build/langc scan "$ew/meter.wasm" >"$ew/scanm.out" 2>"$ew/err" || status=$?
  [ "$status" -eq 0 ] || { echo "FAIL erc3643 scan meter: exit $status: $(head -n 1 "$ew/err")$(head -n 1 "$ew/scanm.out")"; fail=$((fail + 1)); }
  build/langc cost examples/erc3643.lang >"$ew/cost.txt" 2>"$ew/err"
  awk '{ sub(/^steps=/, "", $2); print $1, $2 }' "$ew/cost.txt" >"$ew/cwant.txt"
  if ! node test/run-wasm.mjs --costs "$ew/plain.wasm" >"$ew/cgot.txt" 2>"$ew/err" || ! cmp -s "$ew/cwant.txt" "$ew/cgot.txt"; then
    echo "FAIL erc3643 cost globals plain: $(head -n 1 "$ew/err") $(diff "$ew/cwant.txt" "$ew/cgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  if ! node test/run-wasm.mjs --costs "$ew/meter.wasm" >"$ew/cmgot.txt" 2>"$ew/err" || ! cmp -s "$ew/cwant.txt" "$ew/cmgot.txt"; then
    echo "FAIL erc3643 cost globals meter: $(head -n 1 "$ew/err") $(diff "$ew/cwant.txt" "$ew/cmgot.txt" 2>/dev/null | head -n 4 | tr '\n' ' ')"
    fail=$((fail + 1))
  fi
  cat examples/erc3643.lang test/erc3643/tail-e0.lang >"$ew/e0.lang"
  if ! build/langc check "$ew/e0.lang" >/dev/null 2>"$ew/err" ||
    ! build/langc eval "$ew/e0.lang" report0 >"$ew/report0.txt" 2>>"$ew/err" ||
    ! build/langc eval "$ew/e0.lang" s_pre_amend >"$ew/pre_state.txt" 2>>"$ew/err"; then
    echo "FAIL erc3643 eval e0: $(head -n 1 "$ew/err")"
    fail=$((fail + 1))
  else
    node test/run-wasm.mjs --state-to-lang "$ew/pre_state.txt" >"$ew/pre_state_lang.txt"
    {
      cat examples/erc3643.lang
      printf '\n'
      cat test/erc3643/amend-e1.lang
      printf '\ndef s_pre_amend : State := '
      cat "$ew/pre_state_lang.txt"
      cat test/erc3643/tail-e1.lang
    } >"$ew/e1.lang"
    if ! build/langc check "$ew/e1.lang" >/dev/null 2>"$ew/err" ||
      ! build/langc eval "$ew/e1.lang" report1 >"$ew/report1.txt" 2>>"$ew/err"; then
      echo "FAIL erc3643 eval e1: $(head -n 1 "$ew/err")"
      fail=$((fail + 1))
    elif ! node test/run-wasm.mjs --erc3643 "$ew/plain.wasm" test/erc3643/rows.txt "$ew/report0.txt" "$ew/report1.txt" >"$ew/plain.out" 2>"$ew/err"; then
      echo "FAIL erc3643 plain: $(head -n 1 "$ew/err")$(head -n 1 "$ew/plain.out")"
      fail=$((fail + 1))
    elif ! node test/run-wasm.mjs --erc3643 "$ew/meter.wasm" test/erc3643/rows.txt "$ew/report0.txt" "$ew/report1.txt" --meter >"$ew/meter.out" 2>"$ew/err"; then
      echo "FAIL erc3643 meter: $(head -n 1 "$ew/err")$(head -n 1 "$ew/meter.out")"
      fail=$((fail + 1))
    elif ! cmp -s "$ew/plain.out" "$ew/meter.out"; then
      echo "FAIL erc3643 plain vs meter output mismatch"
      fail=$((fail + 1))
    else
      cat "$ew/meter.out"
    fi
  fi
fi
rm -rf "$ew"

# design/DESIGN.md keeps the USER request byte-exact, so the scan skips it.
if rg -n -g '!design/DESIGN.md' '\x{2013}|\x{2014}' . >/dev/null; then
  echo "FAIL: an em-dash or en-dash is in the kit"
  fail=$((fail + 1))
fi
echo "gate: $fail failures"
[ "$fail" -eq 0 ]
