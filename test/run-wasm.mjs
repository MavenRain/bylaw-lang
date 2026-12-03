// Runs entries of a langc Wasm module and prints each result as `langc eval`
// does: a number. Each entry gives two results, the status and the value
// (Q-S3-13). Status 0 prints the value. Status 1 prints `refused CODE`: an
// argument is not in its type, and CODE is the position of the argument.
// `trap` when the module traps (the scan of the gate permits no trap opcode).
// S3 U6a part c (Q-S3-14, c2): an argument with a final `u` is a U256 and an
// argument `0x...` with no `u` is an Addr (any number of hex digits, so a row
// can give a bad Addr); each is four i64 limbs, limb 0 first. NAME@u256 and
// NAME@addr read the result block at the pointer in the exported memory and
// print it as `langc eval` does (`...u`, or 0x and 40 hex digits).
// Usage: node test/run-wasm.mjs FILE NAME[@KIND] [ARGS...]
//        node test/run-wasm.mjs FILE -   (one `NAME[@KIND] [ARGS...]` line on stdin per call)
// S4 U2 (Q-S4-U2-1 (a)): a module built with `--meter` exports the i64 global
// `$steps`, which each entry sets at its start; each line then ends with
// ` steps=N`, the steps of that call. A plain module has no `$steps`.
// S4 U3a: each module imports env.budget_left, type () -> i64. `--budget N`
// (the first argument; default 2^64 - 1) is its result. Status 2 prints
// `underfunded NEED`: NEED is the steps bound of the entry (`langc cost`).
// S4 U4 (Q-S4-2 (a)): `--costs FILE` checks that each `NAME$cost` export is an
// immutable i64 global and prints `NAME VALUE` for each in export order.
// S5 U4b: `--frost FILE VECTORS` runs SHA-256 and FROST verify vectors on a standalone verifier module.
// S5 U4c: `--amend MODULE ROWS [--meter]` runs stateful self-amendment rows on a governed module.
// Usage: node test/run-wasm.mjs [--budget N] FILE NAME[@KIND] [ARGS...] | [--budget N] FILE - | --costs FILE | --frost FILE VECTORS | --amend MODULE ROWS [--meter]
import { readFileSync } from "node:fs";

// Decode an even-length hex string; refuse any other character.
const fromHex = (hex) => {
  if (!/^(?:[0-9a-fA-F]{2})*$/.test(hex)) throw new Error(`invalid hex: '${hex.slice(0, 16)}'`);
  return Uint8Array.from({ length: hex.length / 2 }, (_, i) => parseInt(hex.slice(2 * i, 2 * i + 2), 16));
};

const argv = process.argv.slice(2);
if (argv[0] === "--costs") {
  if (argv.length !== 2) {
    process.stderr.write("usage: node test/run-wasm.mjs --costs FILE\n");
    process.exit(2);
  }
  const instance = new WebAssembly.Instance(
    new WebAssembly.Module(readFileSync(argv[1])),
    { env: { budget_left: () => 0n } },
  );
  for (const [key, value] of Object.entries(instance.exports)) {
    if (!key.endsWith("$cost")) continue;
    if (!(value instanceof WebAssembly.Global) || typeof value.value !== "bigint") {
      throw new Error(`bad cost export '${key}'`);
    }
    let mutable = false;
    try { value.value = value.value; mutable = true; } catch (e) { if (!(e instanceof TypeError)) throw e; }
    if (mutable) throw new Error(`mutable cost export '${key}'`);
    process.stdout.write(`${key.slice(0, -5)} ${BigInt.asUintN(64, value.value)}\n`);
  }
  process.exit(0);
}
if (argv[0] === "--frost") {
  if (argv.length !== 3) {
    process.stderr.write("usage: node test/run-wasm.mjs --frost FILE VECTORS\n");
    process.exit(2);
  }
  const instance = new WebAssembly.Instance(
    new WebAssembly.Module(readFileSync(argv[1])),
    {},
  );
  const mem = new Uint8Array(instance.exports.memory.buffer);
  const lines = readFileSync(argv[2], "utf8").split(/\r?\n/).filter((l) => l.length > 0);
  if (lines.length === 0 || !lines[0].startsWith("# io ")) {
    throw new Error("missing # io header");
  }
  const [ioPk, ioSig, ioOut, ioMsg] = lines[0].slice(5).trim().split(/\s+/).map(Number);
  const toHex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
  let checked = 0;
  let refusals = 0;
  let mismatches = 0;
  for (let idx = 1; idx < lines.length; idx++) {
    const parts = lines[idx].split(" ");
    const kind = parts[0];
    if (kind === "sha") {
      const wantHex = parts[1];
      const msg = fromHex(parts[2] ?? "");
      mem.set(msg, ioMsg);
      instance.exports.sha256(ioOut, ioMsg, msg.length);
      const gotHex = toHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (gotHex !== wantHex) {
        process.stderr.write(`FAIL line ${idx + 1} sha: want ${wantHex}, got ${gotHex}\n`);
        mismatches++;
      }
    } else if (kind === "verify") {
      const want = Number(parts[1]);
      const pk = fromHex(parts[2]);
      const sig = fromHex(parts[3]);
      const msg = fromHex(parts[4] ?? "");
      mem.set(pk, ioPk);
      mem.set(sig, ioSig);
      mem.set(msg, ioMsg);
      const got = instance.exports.frost_verify(ioPk, ioMsg, msg.length, ioSig);
      checked++;
      if (want === 0) refusals++;
      if (got !== want) {
        process.stderr.write(`FAIL line ${idx + 1} verify: want ${want}, got ${got}\n`);
        mismatches++;
      }
    } else {
      throw new Error(`unknown vector line ${idx + 1}: ${kind}`);
    }
  }
  process.stdout.write(`frost wasm: ${checked} vectors checked, ${refusals} refusals, ${mismatches} mismatches\n`);
  process.exit(mismatches === 0 ? 0 : 1);
}
if (argv[0] === "--amend") {
  const metered = argv.length === 4 && argv[3] === "--meter";
  if (argv.length !== 3 && !metered) {
    process.stderr.write("usage: node test/run-wasm.mjs --amend MODULE ROWS [--meter]\n");
    process.exit(2);
  }
  let budget = (1n << 64n) - 1n;
  const instance = new WebAssembly.Instance(
    new WebAssembly.Module(readFileSync(argv[1])),
    { env: { budget_left: () => budget } },
  );
  const memory = instance.exports["$memory"] ?? instance.exports.memory;
  const amendFn = instance.exports["$amend"] ?? instance.exports.amend;
  const amendBufG = instance.exports["$amend_buf"] ?? instance.exports.amend_buf;
  const amendCostG = instance.exports["$amend$cost"] ?? instance.exports["amend$cost"];
  if (typeof amendFn !== "function") throw new Error("missing amend export");
  if (!(amendBufG instanceof WebAssembly.Global) || typeof amendBufG.value !== "number") {
    throw new Error("bad amend_buf export");
  }
  if (!(amendCostG instanceof WebAssembly.Global) || typeof amendCostG.value !== "bigint") {
    throw new Error("bad amend$cost export");
  }
  for (const [label, g] of [["amend_buf", amendBufG], ["amend$cost", amendCostG]]) {
    let mutable = false;
    try { g.value = g.value; mutable = true; } catch (e) { if (!(e instanceof TypeError)) throw e; }
    if (mutable) throw new Error(`mutable ${label} export`);
  }
  const stepsG = instance.exports["$steps"];
  if (metered && !(stepsG instanceof WebAssembly.Global)) {
    throw new Error("missing $steps global in --meter mode");
  }
  const amendBuf = amendBufG.value >>> 0;
  const amendCost = BigInt.asUintN(64, amendCostG.value);
  const mem = new Uint8Array(memory.buffer);
  const view = new DataView(memory.buffer);
  const readBlock = (pointer) => {
    const at = Number(BigInt.asUintN(64, pointer));
    return [0, 1, 2, 3].reduce((acc, k) => acc | (view.getBigUint64(at + 8 * k, true) << (64n * BigInt(k))), 0n);
  };
  const showVal = (kind, value) => {
    if (kind === "") return BigInt.asUintN(64, value).toString();
    if (kind === "flag") return value === 0n ? "flagNo" : "flagYes";
    if (kind === "u256") return readBlock(value).toString() + "u";
    if (kind === "addr") return "0x" + readBlock(value).toString(16).padStart(40, "0");
    throw new Error(`unknown reader kind '${kind}'`);
  };
  const lines = readFileSync(argv[2], "utf8")
    .split(/\r?\n/)
    .filter((l) => l.length > 0 && !l.startsWith("#"));
  let checked = 0;
  let refusals = 0;
  let mismatches = 0;
  let over = 0;
  for (let idx = 0; idx < lines.length; idx++) {
    const parts = lines[idx].split(/\s+/);
    if (parts.length < 7) throw new Error(`bad amend row ${idx + 1}`);
    const [label, mode, budgetStr, wantStatusStr, wantValStr, pktHex, ...readers] = parts;
    const pkt = fromHex(pktHex);
    if (pkt.length !== 2224) throw new Error(`${label}: bad packet length ${pkt.length}`);
    mem.set(pkt, amendBuf);
    budget = budgetStr === "max" ? (1n << 64n) - 1n : BigInt(budgetStr);
    const [gotStatusRaw, gotValRaw] = amendFn();
    const gotStatus = BigInt.asUintN(64, gotStatusRaw);
    const gotVal = BigInt.asUintN(64, gotValRaw);
    const wantStatus = BigInt(wantStatusStr);
    const wantVal = BigInt(wantValStr);
    checked++;
    if (wantStatus !== 0n) refusals++;
    if (gotStatus !== wantStatus || gotVal !== wantVal) {
      process.stderr.write(
        `FAIL ${label}: amend want (${wantStatus}, ${wantVal}), got (${gotStatus}, ${gotVal})\n`,
      );
      mismatches++;
    }
    if (metered) {
      const gotSteps = BigInt.asUintN(64, stepsG.value);
      if (gotSteps > amendCost) {
        process.stderr.write(`FAIL ${label}: over bound steps=${gotSteps} > amend$cost=${amendCost}\n`);
        over++;
      }
      if (mode === "tight" && gotSteps !== amendCost) {
        process.stderr.write(`FAIL ${label}: tight steps=${gotSteps} != amend$cost=${amendCost}\n`);
        mismatches++;
      }
    }
    budget = (1n << 64n) - 1n;
    for (const rspec of readers) {
      const eq = rspec.indexOf("=");
      if (eq < 0) throw new Error(`${label}: bad reader '${rspec}'`);
      const lhs = rspec.slice(0, eq);
      const want = rspec.slice(eq + 1);
      const [ename, kind = ""] = lhs.split("@");
      const rfn = instance.exports[ename];
      if (typeof rfn !== "function") throw new Error(`${label}: missing reader '${ename}'`);
      const [rs, rv] = rfn();
      const got = rs === 0n ? showVal(kind, rv) : `status=${rs}`;
      if (got !== want) {
        process.stderr.write(`FAIL ${label} reader ${ename}: want ${want}, got ${got}\n`);
        mismatches++;
      }
    }
  }
  process.stdout.write(
    `amend: ${checked} rows checked, ${refusals} refusals, ${mismatches} mismatches, ${over} over bound\n`,
  );
  process.exit(mismatches === 0 && over === 0 ? 0 : 1);
}
const [budget, rest] = argv[0] === "--budget" ? [BigInt(argv[1] ?? "x"), argv.slice(2)] : [(1n << 64n) - 1n, argv];
const [file, name, ...args] = rest;
if (file === undefined || name === undefined) {
  process.stderr.write("usage: node test/run-wasm.mjs [--budget N] FILE NAME[@KIND] [ARGS...] | [--budget N] FILE -\n");
  process.exit(2);
}
const imports = { env: { budget_left: () => budget } };
const instance = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(file)), imports);

const HEADS = new Map([[0n, ""], [1n, "refused "], [2n, "underfunded "]]);
const MASK = (1n << 64n) - 1n;

const limbs = (x) => [0n, 1n, 2n, 3n].map((k) => (x >> (64n * k)) & MASK);
const isWord = (text) => text.endsWith("u") || text.startsWith("0x");
const argOf = (text) => (isWord(text) ? limbs(BigInt(text.replace(/u$/, ""))) : [BigInt(text)]);

// The block is read before the next call (a result is good until then).
const block = (pointer) => {
  const memory = instance.exports["$memory"] ?? instance.exports.memory;
  const view = new DataView(memory.buffer);
  const at = Number(BigInt.asUintN(64, pointer));
  return [0, 1, 2, 3].reduce((acc, k) => acc | (view.getBigUint64(at + 8 * k, true) << (64n * BigInt(k))), 0n);
};

const VALUES = new Map([
  ["", (value) => BigInt.asUintN(64, value).toString()],
  ["flag", (value) => value === 0n ? "flagNo" : "flagYes"],
  ["u256", (value) => block(value).toString() + "u"],
  ["addr", (value) => "0x" + block(value).toString(16).padStart(40, "0")],
]);

// S4 U3b: a kind `entry` or `entry-W` (an `Entry A` result) prints status 0
// as `ok ` and the VALUES text of W (W is empty for `entry`).
const wordOf = (kind) => kind.replace(/^entry(-|$)/, "");
const isEntry = (kind) => wordOf(kind) !== kind;

const show = (kind, [status, value]) => {
  const head = HEADS.get(status);
  if (head === undefined) throw new Error(`unknown status '${status}'`);
  return (isEntry(kind) && status === 0n ? "ok " : head) + VALUES.get(status === 0n ? wordOf(kind) : "")(value);
};

const call = ([spec, ...words]) => {
  const [entry, kind = ""] = spec.split("@");
  const fn = instance.exports[entry];
  if (typeof fn !== "function") throw new Error(`no exported entry '${entry}'`);
  if (!VALUES.has(wordOf(kind))) throw new Error(`unknown result kind '${kind}'`);
  try {
    return show(kind, fn(...words.flatMap(argOf)));
  } catch (e) {
    if (e instanceof WebAssembly.RuntimeError) return "trap";
    throw e;
  }
};

const calls = name === "-"
  ? readFileSync(0, "utf8").split("\n").filter((line) => line !== "").map((line) => line.split(" "))
  : [[name, ...args]];
// S4 U2 (D7): `$steps` is read after each call, before the next one.
const steps = instance.exports["$steps"];
const meter = steps instanceof WebAssembly.Global ? () => ` steps=${BigInt.asUintN(64, steps.value)}` : () => "";
process.stdout.write(calls.map((c) => call(c) + meter() + "\n").join(""));
