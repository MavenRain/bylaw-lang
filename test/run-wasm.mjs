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
// Usage: node test/run-wasm.mjs [--budget N] FILE NAME[@KIND] [ARGS...] | [--budget N] FILE - | --costs FILE
import { readFileSync } from "node:fs";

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
