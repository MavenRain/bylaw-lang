# Reads a `langc ir` dump and prints one `NAME [ARGS...]` line for each case of
# the differential grid. A Flag parameter takes 0 and 1. A Nat parameter takes
# small values, and, when the entry has no loop, also the values at the 2^32
# and 2^64 limits (ADD_CARRY and MUL_CARRY cases). An entry with a loop gets
# only small values, because a large count runs past the evaluator fuel.
BEGIN {
  small = "0 1 2 3 5 7"
  big = small " 4294967295 4294967296 4294967297 18446744073709551615"
  # S3 U6b part b: the values of a Flag, U256 or Addr parameter. U256: 0, 1,
  # 2^64 - 1, 2^64, 2^128, 2^256 - 1. Addr: 0, 1, 2^160 - 1 (40 digits).
  vals["flag"] = "0 1"
  vals["u256"] = "0u 1u 18446744073709551615u 18446744073709551616u 340282366920938463463374607431768211456u 115792089237316195423570985008687907853269984665640564039457584007913129639935u"
  vals["addr"] = "0x0000000000000000000000000000000000000000 0x0000000000000000000000000000000000000001 0xffffffffffffffffffffffffffffffffffffffff"
  n = 0
}
/^func / {
  # S3 U6b part b: an entry with a U256 or Addr result prints NAME@u256 or
  # NAME@addr (test/run-wasm.mjs reads the result block; test/gate.sh gives
  # `langc eval` the NAME). The `words` rows of test/gate.sh test values off
  # the grid.
  res = $0
  sub(/^.*\) -> /, "", res)
  sub(/,.*$/, "", res)
  n++
  # Keep the payload kind for Entry results whose display depends on it.
  rw = res
  sub(/^entry /, "", rw)
  rk = (rw == "u256" || rw == "addr") ? rw : ""
  rp = (rw != res) ? "entry" : ""
  if (rp != "" && rw == "flag") rk = rw
  rt = (rp != "" && rk != "") ? rp "-" rk : rp rk
  name[n] = (rt == "") ? $2 : $2 "@" rt
  sig = $0
  sub(/^func [^ ]+ \(/, "", sig)
  sub(/\).*$/, "", sig)
  gsub(/,/, "", sig)
  types[n] = sig
  loop[n] = 0
  next
}
/^ +(repeat|while) / { loop[n] = 1 }
END {
  for (i = 1; i <= n; i++) cases(name[i], types[i], loop[i] ? small : big)
}
function cases(nm, ty, nats,    t, nt, k, c, nc, j, v, nv, m, out) {
  nc = 1
  c[1] = nm
  nt = split(ty, t, " ")
  for (k = 1; k <= nt; k++) {
    nv = split((t[k] in vals) ? vals[t[k]] : nats, v, " ")
    m = 0
    for (j = 1; j <= nc; j++) {
      for (i2 = 1; i2 <= nv; i2++) out[++m] = c[j] " " v[i2]
    }
    nc = m
    for (j = 1; j <= nc; j++) c[j] = out[j]
  }
  for (j = 1; j <= nc; j++) print c[j]
}
