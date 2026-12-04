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
// S6 U1: `--bn254 FILE VECTORS` runs Keccak-256 and BN254 G1 vectors on a standalone BN254 module.
// S6 U5: `--erc3643 MODULE ROWS REPORT0 REPORT1 [--meter]` runs stateful ERC-3643 scenario rows and cross-checks `langc eval`.
// S6 U5: `--state-to-lang FILE` converts a printed `langc eval` State value (`mapOf [...]`) into `.lang` source (`mapSet ...`).
// Usage: node test/run-wasm.mjs [--budget N] FILE NAME[@KIND] [ARGS...] | [--budget N] FILE - | --costs FILE | --frost FILE VECTORS | --bn254 FILE VECTORS | --amend MODULE ROWS [--meter] | --erc3643 MODULE ROWS REPORT0 REPORT1 [--meter] | --state-to-lang FILE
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
if (argv[0] === "--bn254") {
  if (argv.length !== 3) {
    process.stderr.write("usage: node test/run-wasm.mjs --bn254 FILE VECTORS\n");
    process.exit(2);
  }
  const BN_IO = [0x3138, 0x3178, 0x31B8, 0x31D8, 0x3218, 0x3238, 0x3258, 0x3958];
  const instance = new WebAssembly.Instance(
    new WebAssembly.Module(readFileSync(argv[1])),
    {},
  );
  const mem = new Uint8Array(instance.exports.memory.buffer);
  const lines = readFileSync(argv[2], "utf8").split(/\r?\n/).filter((l) => l.length > 0);
  if (lines.length === 0 || !lines[0].startsWith("# io ")) {
    throw new Error("missing # io header");
  }
  const io = lines[0].slice(5).trim().split(/\s+/).map(Number);
  if (io.length !== 8 || io.some((v, i) => v !== BN_IO[i])) {
    throw new Error(`bn254 IO offset mismatch: got ${io.join(" ")}`);
  }
  const [ioA, ioB, ioK, ioOut, ioW, ioM, ioRing, ioSig] = io;
  const toHex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
  const wordFromHex = (hex) => {
    const b = fromHex(hex);
    if (b.length !== 32) throw new Error(`bad word hex length ${b.length}`);
    return b.reverse();
  };
  const wordToHex = (bytes) => toHex(Uint8Array.from(bytes).reverse());
  let checked = 0;
  let refusals = 0;
  let mismatches = 0;
  for (let idx = 1; idx < lines.length; idx++) {
    const parts = lines[idx].split(" ");
    const kind = parts[0];
    if (kind === "keccak") {
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioB);
      instance.exports.keccak_hash2(ioOut, ioA, ioB);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[3]) {
        process.stderr.write(`FAIL line ${idx + 1} keccak: want ${parts[3]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "reduce") {
      mem.set(wordFromHex(parts[1]), ioA);
      instance.exports.blsag_reduce(ioOut, ioA);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[2]) {
        process.stderr.write(`FAIL line ${idx + 1} reduce: want ${parts[2]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "oncurve") {
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioA + 32);
      const want = Number(parts[3]);
      const got = instance.exports.bn254_on_curve(ioA, ioA + 32);
      checked++;
      if (want === 0) refusals++;
      if (got !== want) {
        process.stderr.write(`FAIL line ${idx + 1} oncurve: want ${want}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "add") {
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioA + 32);
      mem.set(wordFromHex(parts[3]), ioB);
      mem.set(wordFromHex(parts[4]), ioB + 32);
      instance.exports.bn254_add(ioOut, ioA, ioB);
      const gx = wordToHex(mem.subarray(ioOut, ioOut + 32));
      const gy = wordToHex(mem.subarray(ioOut + 32, ioOut + 64));
      checked++;
      if (gx !== parts[5] || gy !== parts[6]) {
        process.stderr.write(`FAIL line ${idx + 1} add: want (${parts[5]},${parts[6]}), got (${gx},${gy})\n`);
        mismatches++;
      }
    } else if (kind === "mul") {
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioA + 32);
      mem.set(wordFromHex(parts[3]), ioK);
      instance.exports.bn254_mul(ioOut, ioA, ioK);
      const gx = wordToHex(mem.subarray(ioOut, ioOut + 32));
      const gy = wordToHex(mem.subarray(ioOut + 32, ioOut + 64));
      checked++;
      if (gx !== parts[4] || gy !== parts[5]) {
        process.stderr.write(`FAIL line ${idx + 1} mul: want (${parts[4]},${parts[5]}), got (${gx},${gy})\n`);
        mismatches++;
      }
    } else if (kind === "hp") {
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioA + 32);
      mem.set(wordFromHex(parts[3]), ioK);
      const gotF = instance.exports.bn254_hp_at(ioOut, ioA, ioK);
      const gx = wordToHex(mem.subarray(ioOut, ioOut + 32));
      const gy = wordToHex(mem.subarray(ioOut + 32, ioOut + 64));
      const wantF = Number(parts[6]);
      checked++;
      if (gotF !== wantF || gx !== parts[4] || gy !== parts[5]) {
        process.stderr.write(`FAIL line ${idx + 1} hp: want (${parts[4]},${parts[5]},${wantF}), got (${gx},${gy},${gotF})\n`);
        mismatches++;
      }
    } else if (kind === "key") {
      mem.set(wordFromHex(parts[1]), ioA);
      instance.exports.blsag_key(ioOut, ioA);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[2]) {
        process.stderr.write(`FAIL line ${idx + 1} key: want ${parts[2]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "digest") {
      const n = Number(parts[1]);
      if (parts.length !== 3 + 2 * n) throw new Error(`bad digest line ${idx + 1}`);
      for (let i = 0; i < 2 * n; i++) mem.set(wordFromHex(parts[2 + i]), ioRing + i * 32);
      instance.exports.blsag_digest(ioOut, ioRing, n);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      const want = parts[2 + 2 * n];
      checked++;
      if (got !== want) {
        process.stderr.write(`FAIL line ${idx + 1} digest: want ${want}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "challenge") {
      if (parts.length !== 11) throw new Error(`bad challenge line ${idx + 1}`);
      mem.set(wordFromHex(parts[1]), ioK);
      mem.set(wordFromHex(parts[2]), ioW);
      mem.set(wordFromHex(parts[3]), ioM);
      mem.set(wordFromHex(parts[4]), ioA);
      mem.set(wordFromHex(parts[5]), ioA + 32);
      mem.set(wordFromHex(parts[6]), ioB);
      mem.set(wordFromHex(parts[7]), ioB + 32);
      mem.set(wordFromHex(parts[8]), ioRing);
      mem.set(wordFromHex(parts[9]), ioRing + 32);
      instance.exports.blsag_challenge(ioOut, ioK, ioW, ioM, ioA, ioB, ioRing);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[10]) {
        process.stderr.write(`FAIL line ${idx + 1} challenge: want ${parts[10]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "nonce") {
      if (parts.length !== 8) throw new Error(`bad nonce line ${idx + 1}`);
      mem.set(wordFromHex(parts[1]), ioA);
      mem.set(wordFromHex(parts[2]), ioK);
      mem.set(wordFromHex(parts[3]), ioW);
      mem.set(wordFromHex(parts[4]), ioM);
      instance.exports.blsag_nonce(ioOut, ioA, ioK, ioW, ioM, Number(parts[5]), Number(parts[6]));
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[7]) {
        process.stderr.write(`FAIL line ${idx + 1} nonce: want ${parts[7]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "link") {
      if (parts.length !== 13) throw new Error(`bad link line ${idx + 1}`);
      mem.set(wordFromHex(parts[1]), ioK);
      mem.set(wordFromHex(parts[2]), ioW);
      mem.set(wordFromHex(parts[3]), ioM);
      mem.set(wordFromHex(parts[4]), ioA);
      mem.set(wordFromHex(parts[5]), ioA + 32);
      mem.set(wordFromHex(parts[6]), ioB);
      mem.set(wordFromHex(parts[7]), ioB + 32);
      mem.set(wordFromHex(parts[8]), ioRing);
      mem.set(wordFromHex(parts[9]), ioRing + 32);
      mem.set(wordFromHex(parts[10]), ioSig);
      mem.set(wordFromHex(parts[11]), ioSig + 32);
      instance.exports.blsag_link(ioOut, ioK, ioW, ioM, ioA, ioB, ioRing, ioSig, ioSig + 32);
      const got = wordToHex(mem.subarray(ioOut, ioOut + 32));
      checked++;
      if (got !== parts[12]) {
        process.stderr.write(`FAIL line ${idx + 1} link: want ${parts[12]}, got ${got}\n`);
        mismatches++;
      }
    } else if (kind === "sign") {
      const n = Number(parts[1]);
      const k = Number(parts[2]);
      const flagIdx = 6 + 2 * k;
      const wantF = Number(parts[flagIdx]);
      const wantLen = flagIdx + 1 + (wantF === 1 ? n + 3 : 0);
      if (parts.length !== wantLen) throw new Error(`bad sign line ${idx + 1}`);
      mem.set(wordFromHex(parts[3]), ioK);
      mem.set(wordFromHex(parts[4]), ioW);
      mem.set(wordFromHex(parts[5]), ioM);
      for (let i = 0; i < 2 * k; i++) mem.set(wordFromHex(parts[6 + i]), ioRing + i * 32);
      if (wantF === 0) mem.fill(0xAA, ioSig, ioSig + 992);
      const gotF = instance.exports.blsag_sign_at(ioSig, ioRing, n, ioK, ioW, ioM);
      checked++;
      if (wantF === 0) refusals++;
      let bad = gotF !== wantF;
      if (!bad && wantF === 1) {
        for (let i = 0; i < n + 3; i++) {
          const gotW = wordToHex(mem.subarray(ioSig + i * 32, ioSig + (i + 1) * 32));
          if (gotW !== parts[flagIdx + 1 + i]) {
            process.stderr.write(`FAIL line ${idx + 1} sign word ${i}: want ${parts[flagIdx + 1 + i]}, got ${gotW}\n`);
            bad = true;
            break;
          }
        }
      } else if (!bad && wantF === 0) {
        for (let i = 0; i < 992; i++) {
          if (mem[ioSig + i] !== 0xAA) {
            process.stderr.write(`FAIL line ${idx + 1} sign wrote sig on flag 0 at byte ${i}\n`);
            bad = true;
            break;
          }
        }
      } else if (bad) {
        process.stderr.write(`FAIL line ${idx + 1} sign flag: want ${wantF}, got ${gotF}\n`);
      }
      if (bad) mismatches++;
    } else if (kind === "verify") {
      const n = Number(parts[1]);
      const k = Number(parts[2]);
      const sigLen = (n === 0 || n > 28) ? 3 : (n + 3);
      if (parts.length !== 5 + 2 * k + sigLen + 1) throw new Error(`bad verify line ${idx + 1}`);
      mem.set(wordFromHex(parts[3]), ioW);
      mem.set(wordFromHex(parts[4]), ioM);
      for (let i = 0; i < 2 * k; i++) mem.set(wordFromHex(parts[5 + i]), ioRing + i * 32);
      const sigOff = 5 + 2 * k;
      for (let i = 0; i < sigLen; i++) mem.set(wordFromHex(parts[sigOff + i]), ioSig + i * 32);
      const wantV = Number(parts[sigOff + sigLen]);
      const gotV = instance.exports.blsag_verify_at(ioRing, n, ioW, ioM, ioSig);
      checked++;
      if (wantV !== 1) refusals++;
      if (gotV !== wantV) {
        process.stderr.write(`FAIL line ${idx + 1} verify: want ${wantV}, got ${gotV}\n`);
        mismatches++;
      }
    } else {
      throw new Error(`unknown bn254 vector line ${idx + 1}: ${kind}`);
    }
  }
  process.stdout.write(`bn254 wasm: ${checked} vectors checked, ${refusals} refusals, ${mismatches} mismatches\n`);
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
if (argv[0] === "--state-to-lang") {
  if (argv.length !== 2) {
    process.stderr.write("usage: node test/run-wasm.mjs --state-to-lang FILE\n");
    process.exit(2);
  }
  const text = readFileSync(argv[1], "utf8").trim();
  // Replace every `(mapOf [...])` or `mapOf [...]` with nested `mapSet` calls.
  const conv = text.replace(/\(mapOf \[([^\]]*)\]\)|mapOf \[([^\]]*)\]/g, (_, a, b) => {
    const inner = (a ?? b ?? "").trim();
    if (inner.length === 0) return "mapEmpty";
    let acc = "mapEmpty";
    for (const m of inner.matchAll(/\(([^,\s]+),\s*([^)\s]+)\)/g)) {
      acc = `(mapSet ${acc} ${m[1]} ${m[2]})`;
    }
    return acc;
  });
  process.stdout.write(conv + "\n");
  process.exit(0);
}
if (argv[0] === "--erc3643") {
  const metered = argv.length === 6 && argv[5] === "--meter";
  if (argv.length !== 5 && !metered) {
    process.stderr.write("usage: node test/run-wasm.mjs --erc3643 MODULE ROWS REPORT0 REPORT1 [--meter]\n");
    process.exit(2);
  }
  const OUT_REC = 528;
  const OUT_BUF_BYTES = 8448;
  const EVENT_META = {
    3: { name: "Issued", kinds: ["u256", "u256"] },
    4: { name: "Registered", kinds: ["u256", "u256", "u256"] },
    5: { name: "Broken", kinds: ["addr", "addr", "u256"] },
  };
  const parseSexpr = (src) => {
    const toks = src.match(/\(|\)|[^\s()]+/g) ?? [];
    let pos = 0;
    const one = () => {
      if (pos >= toks.length) throw new Error("unexpected EOF in eval report");
      if (toks[pos] === "(") {
        pos++;
        const arr = [];
        while (pos < toks.length && toks[pos] !== ")") arr.push(one());
        if (toks[pos] !== ")") throw new Error("unclosed '(' in eval report");
        pos++;
        return arr;
      }
      return toks[pos++];
    };
    const root = one();
    if (pos !== toks.length) throw new Error(`trailing token in eval report: ${toks[pos]}`);
    return root;
  };
  const listToArray = (node) => {
    const out = [];
    let cur = node;
    while (Array.isArray(cur) && cur[0] === "cons") {
      out.push(cur[1]);
      cur = cur[2];
    }
    if (cur !== "nil") throw new Error(`bad list tail in eval report: ${JSON.stringify(cur)}`);
    return out;
  };
  const parseEvalReport = (path) => {
    const raw = readFileSync(path, "utf8").trim();
    const items = listToArray(raw === "nil" ? "nil" : parseSexpr("(" + raw + ")"));
    return items.map((it) => {
      if (!Array.isArray(it)) throw new Error(`bad Entry item: ${JSON.stringify(it)}`);
      if (it[0] === "refused") return { status: 1n, val: BigInt(it[1]), events: [] };
      if (it[0] === "underfunded") return { status: 2n, val: BigInt(it[1]), events: [] };
      if (it[0] !== "ok") throw new Error(`bad Entry head: ${it[0]}`);
      const evs = listToArray(it[1]);
      if (evs.length === 1 && Array.isArray(evs[0]) && evs[0][0] === "emit") {
        return { isView: true, status: 0n, val: BigInt(evs[0][1]), events: [] };
      }
      const fmtEvs = evs.map((ev) => {
        if (!Array.isArray(ev)) throw new Error(`bad Out item: ${JSON.stringify(ev)}`);
        const tag = Object.keys(EVENT_META).find((k) => EVENT_META[k].name === ev[0]);
        if (tag === undefined) throw new Error(`unknown Out ctor '${ev[0]}'`);
        return `${tag}:${ev.slice(1).join(",")}`;
      });
      return { isView: false, status: 0n, val: BigInt(fmtEvs.length), events: fmtEvs };
    });
  };
  const reports = {
    e0: parseEvalReport(argv[3]),
    e1: parseEvalReport(argv[4]),
  };
  const mod = new WebAssembly.Module(readFileSync(argv[1]));
  const expNames = WebAssembly.Module.exports(mod).map((e) => e.name).sort();
  const wantExps = [
    "amend", "amend$cost", "amend_buf",
    "canTransfer", "canTransfer$cost",
    "created", "created$cost",
    "destroyed", "destroyed$cost",
    "env_buf",
    "isVerified", "isVerified$cost",
    "issue", "issue$cost",
    "memory", "out_buf",
    "register", "register$cost",
    "transferred", "transferred$cost",
  ];
  if (metered) wantExps.push("$steps");
  wantExps.sort();
  if (JSON.stringify(expNames) !== JSON.stringify(wantExps)) {
    throw new Error(`ABI export mismatch: want ${wantExps.join(",")}, got ${expNames.join(",")}`);
  }
  let budget = (1n << 64n) - 1n;
  const instance = new WebAssembly.Instance(mod, { env: { budget_left: () => budget } });
  const memory = instance.exports.memory;
  const envBufG = instance.exports.env_buf;
  const outBufG = instance.exports.out_buf;
  const amendBufG = instance.exports.amend_buf;
  for (const [label, g, t] of [
    ["env_buf", envBufG, "number"],
    ["out_buf", outBufG, "number"],
    ["amend_buf", amendBufG, "number"],
  ]) {
    if (!(g instanceof WebAssembly.Global) || typeof g.value !== t) {
      throw new Error(`bad ${label} export`);
    }
    let mutable = false;
    try { g.value = g.value; mutable = true; } catch (e) { if (!(e instanceof TypeError)) throw e; }
    if (mutable) throw new Error(`mutable ${label} export`);
  }
  const envBuf = envBufG.value >>> 0;
  const outBuf = outBufG.value >>> 0;
  const amendBuf = amendBufG.value >>> 0;
  if (outBuf !== envBuf + 104) throw new Error(`out_buf ${outBuf} != env_buf + 104 (${envBuf + 104})`);
  const stateSnapStart = outBuf + OUT_BUF_BYTES;
  const stateSnapEnd = stateSnapStart + 40 + 10 * 4616; // state_slot (40 B) + 10 map tables (46160 B)
  const costOf = {};
  for (const fn of ["canTransfer", "transferred", "created", "destroyed", "isVerified", "issue", "register", "amend"]) {
    const cg = instance.exports[`${fn}$cost`];
    if (!(cg instanceof WebAssembly.Global) || typeof cg.value !== "bigint") {
      throw new Error(`bad ${fn}$cost global`);
    }
    let mutable = false;
    try { cg.value = cg.value; mutable = true; } catch (e) { if (!(e instanceof TypeError)) throw e; }
    if (mutable) throw new Error(`mutable ${fn}$cost global`);
    costOf[fn] = BigInt.asUintN(64, cg.value);
  }
  const stepsG = instance.exports["$steps"];
  if (metered && !(stepsG instanceof WebAssembly.Global)) throw new Error("missing $steps in --meter");
  const mem = new Uint8Array(memory.buffer);
  const view = new DataView(memory.buffer);
  const mask64 = (1n << 64n) - 1n;
  const parseWordVal = (tok) => {
    if (tok.endsWith("u")) return BigInt(tok.slice(0, -1));
    if (tok.startsWith("0x")) return BigInt(tok);
    return BigInt(tok);
  };
  const wordLimbs = (v) => [v & mask64, (v >> 64n) & mask64, (v >> 128n) & mask64, (v >> 192n) & mask64];
  const writeWord = (off, v) => {
    const ls = wordLimbs(v);
    for (let k = 0; k < 4; k++) view.setBigUint64(off + 8 * k, ls[k], true);
  };
  const readWord = (off) => {
    let acc = 0n;
    for (let k = 0; k < 4; k++) acc |= view.getBigUint64(off + 8 * k, true) << (64n * BigInt(k));
    return acc;
  };
  const formatField = (kind, v) => {
    if (kind === "addr") return "0x" + v.toString(16).padStart(40, "0");
    if (kind === "u256") return v.toString() + "u";
    return v.toString();
  };
  const readOutEvents = (count) => {
    const out = [];
    for (let i = 0; i < count; i++) {
      const base = outBuf + i * OUT_REC;
      const tag = Number(view.getBigUint64(base, true));
      const fcnt = Number(view.getBigUint64(base + 8, true));
      const meta = EVENT_META[tag];
      if (!meta || fcnt !== meta.kinds.length) {
        throw new Error(`unexpected Out event tag=${tag} fcnt=${fcnt}`);
      }
      const fs = [];
      for (let f = 0; f < fcnt; f++) {
        fs.push(formatField(meta.kinds[f], readWord(base + 16 + 32 * f)));
      }
      out.push(`${tag}:${fs.join(",")}`);
    }
    return out;
  };
  const snapState = () => mem.slice(stateSnapStart, stateSnapEnd);
  const sameBytes = (a, b) => {
    if (a.length !== b.length) return false;
    for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
    return true;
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
    const arrow = parts.indexOf("=>");
    if (arrow < 0) throw new Error(`row ${idx + 1}: missing =>`);
    const lhs = parts.slice(0, arrow);
    const rhs = parts.slice(arrow + 1);
    const kind = lhs[0];
    const label = lhs[1];
    const evRef = lhs[2];
    const budgetSpec = lhs[3];
    const wantStatus = BigInt(rhs[0]);
    const wantValSpec = rhs[1];
    const wantEvents = rhs.slice(2);
    checked++;
    if (wantStatus !== 0n) refusals++;

    if (kind === "amend") {
      const pkt = fromHex(lhs[4]);
      if (pkt.length !== 2224) throw new Error(`${label}: bad packet length ${pkt.length}`);
      mem.set(pkt, amendBuf);
      const bound = costOf.amend;
      const wantVal = wantValSpec === "bound" ? bound : BigInt(wantValSpec);
      budget = budgetSpec === "max" ? mask64 : budgetSpec === "under" ? bound - 1n : BigInt(budgetSpec);
      const before = wantStatus !== 0n ? mem.slice(0) : null;
      const [sRaw, vRaw] = instance.exports.amend();
      const gotS = BigInt.asUintN(64, sRaw);
      const gotV = BigInt.asUintN(64, vRaw);
      if (gotS !== wantStatus || gotV !== wantVal) {
        process.stderr.write(`FAIL ${label}: amend want (${wantStatus}, ${wantVal}), got (${gotS}, ${gotV})\n`);
        mismatches++;
      }
      if (metered) {
        const steps = BigInt.asUintN(64, stepsG.value);
        if (steps > bound) {
          process.stderr.write(`FAIL ${label}: amend over bound ${steps} > ${bound}\n`);
          over++;
        }
      }
      if (before !== null && !sameBytes(before.subarray(stateSnapStart, stateSnapEnd), mem.subarray(stateSnapStart, stateSnapEnd))) {
        process.stderr.write(`FAIL ${label}: refused amend mutated persistent state\n`);
        mismatches++;
      }
      if (before !== null && !sameBytes(before.subarray(0, 2232), mem.subarray(0, 2232))) {
        process.stderr.write(`FAIL ${label}: refused amend mutated gov slot\n`);
        mismatches++;
      }
      continue;
    }

    if (kind !== "call") throw new Error(`${label}: unknown row kind '${kind}'`);
    const now = BigInt(lhs[4]);
    const block = parseWordVal(lhs[5]);
    const caller = parseWordVal(lhs[6]);
    const selfA = parseWordVal(lhs[7]);
    const fnName = lhs[8];
    const argToks = lhs.slice(9);
    const fn = instance.exports[fnName];
    if (typeof fn !== "function") throw new Error(`${label}: missing export '${fnName}'`);
    const bound = costOf[fnName];
    const wantVal = wantValSpec === "bound" ? bound : BigInt(wantValSpec);
    const isView = fnName === "canTransfer" || fnName === "isVerified";

    // Write env_buf (104 B): now(8), block(32), caller(32), self(32).
    view.setBigUint64(envBuf, now, true);
    writeWord(envBuf + 8, block);
    writeWord(envBuf + 40, caller);
    writeWord(envBuf + 72, selfA);

    const wasmArgs = [];
    for (const tok of argToks) {
      if (tok.endsWith("u") || tok.startsWith("0x")) wasmArgs.push(...wordLimbs(parseWordVal(tok)));
      else wasmArgs.push(BigInt(tok));
    }
    budget = budgetSpec === "max" ? mask64 : budgetSpec === "under" ? bound - 1n : BigInt(budgetSpec);
    const snap = (isView || wantStatus !== 0n) ? snapState() : null;
    const [sRaw, vRaw] = fn(...wasmArgs);
    const gotS = BigInt.asUintN(64, sRaw);
    const gotV = BigInt.asUintN(64, vRaw);
    if (gotS !== wantStatus || gotV !== wantVal) {
      process.stderr.write(`FAIL ${label}: ${fnName} want (${wantStatus}, ${wantVal}), got (${gotS}, ${gotV})\n`);
      mismatches++;
    }
    if (metered) {
      const steps = BigInt.asUintN(64, stepsG.value);
      if (steps > bound) {
        process.stderr.write(`FAIL ${label}: ${fnName} over bound ${steps} > ${bound}\n`);
        over++;
      }
    }
    let gotEvents = [];
    if (!isView && gotS === 0n) {
      gotEvents = readOutEvents(Number(gotV));
      if (JSON.stringify(gotEvents) !== JSON.stringify(wantEvents)) {
        process.stderr.write(`FAIL ${label}: events want [${wantEvents.join(" ")}], got [${gotEvents.join(" ")}]\n`);
        mismatches++;
      }
    }
    if (snap !== null && !sameBytes(snap, mem.subarray(stateSnapStart, stateSnapEnd))) {
      process.stderr.write(`FAIL ${label}: ${isView ? "view" : "refused hook"} mutated persistent state\n`);
      mismatches++;
    }
    if (evRef !== "-") {
      const [repKey, repIdxStr] = evRef.split(":");
      const ev = reports[repKey][Number(repIdxStr)];
      if (!ev) throw new Error(`${label}: missing eval entry ${evRef}`);
      if (ev.status !== gotS || ev.val !== gotV || JSON.stringify(ev.events) !== JSON.stringify(gotEvents)) {
        process.stderr.write(
          `FAIL ${label}: eval mismatch (${evRef}): eval=(${ev.status}, ${ev.val}, [${ev.events.join(" ")}]) wasm=(${gotS}, ${gotV}, [${gotEvents.join(" ")}])\n`,
        );
        mismatches++;
      }
    }
  }
  process.stdout.write(
    `erc3643 wasm: ${checked} steps checked, ${refusals} refusals, ${mismatches} mismatches, ${over} over bound\n`,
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
