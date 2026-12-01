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
import { readFileSync } from "node:fs";

const [file, name, ...args] = process.argv.slice(2);
if (file === undefined || name === undefined) {
  process.stderr.write("usage: node test/run-wasm.mjs FILE NAME[@KIND] [ARGS...] | FILE -\n");
  process.exit(2);
}
const instance = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(file)), {});

const HEADS = new Map([[0n, ""], [1n, "refused "]]);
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
  ["u256", (value) => block(value).toString() + "u"],
  ["addr", (value) => "0x" + block(value).toString(16).padStart(40, "0")],
]);

const show = (kind, [status, value]) => {
  const head = HEADS.get(status);
  if (head === undefined) throw new Error(`unknown status '${status}'`);
  return head + VALUES.get(status === 0n ? kind : "")(value);
};

const call = ([spec, ...words]) => {
  const [entry, kind = ""] = spec.split("@");
  const fn = instance.exports[entry];
  if (typeof fn !== "function") throw new Error(`no exported entry '${entry}'`);
  if (!VALUES.has(kind)) throw new Error(`unknown result kind '${kind}'`);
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
process.stdout.write(calls.map((c) => call(c) + "\n").join(""));
