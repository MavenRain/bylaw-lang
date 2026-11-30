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
for want in "foldOnes 3:6" "mapUp 3:18" "bindUp 3:36" "filterUp 5:3" "stackSum 3:15" \
  "shortHead 5:1" "shortSum 5:3" "shortSum 2:3" "filterSkip 2:3" "filterSkip 5:12" \
  "bindSkip 5:1" "stackTop 0:7" "stackTop 2:5"; do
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

# The Wasm target: each module builds and is valid. Then the differential: on
# the grid of test/grid.awk, node and `langc eval` give the same result for
# each entry. The stderr of eval is not merged into stdout.
wasms=0
cases=0
mismatches=0
for f in examples/*.lang test/ir/spine.lang test/ir/lazy.lang test/ir/proof-trap.lang; do
  w="$tmp/$(basename "$f" .lang).wasm"
  wasms=$((wasms + 1))
  if ! build/langc build "$f" -o "$w" 2>"$tmp/w.err" || ! wasm-validate "$w" 2>>"$tmp/w.err" ||
    ! wasm-objdump -x "$w" >/dev/null 2>>"$tmp/w.err"; then
    echo "FAIL wasm $f: $(head -n 1 "$tmp/w.err")"
    fail=$((fail + 1))
    continue
  fi
  build/langc ir "$f" | awk -f test/grid.awk >"$tmp/cases.txt"
  : >"$tmp/want.txt"
  while read -r call; do
    status=0
    want=$(build/langc eval "$f" $call 2>/dev/null) || status=$?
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
# A Flag argument larger than 1 traps (langc eval refuses it with EVAL_ARGS).
got=$(node test/run-wasm.mjs "$tmp/entries.wasm" pick 2 4 9 2>&1) || true
[ "$got" = "trap" ] || { echo "FAIL wasm pick 2 4 9: want trap, got $got"; fail=$((fail + 1)); }
rm -rf "$tmp"

# design/DESIGN.md keeps the USER request byte-exact, so the scan skips it.
if rg -n -g '!design/DESIGN.md' '\x{2013}|\x{2014}' . >/dev/null; then
  echo "FAIL: an em-dash or en-dash is in the kit"
  fail=$((fail + 1))
fi
echo "gate: $fail failures"
[ "$fail" -eq 0 ]
