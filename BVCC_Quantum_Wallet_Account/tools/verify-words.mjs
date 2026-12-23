// Checks a BVCC Quantum Wallet recovery phrase OFFLINE, without touching the device:
// the 24 words are read from the terminal with no echo, turned into the ML-DSA-65 key
// exactly as the firmware does (BVCC recovery format v1: the 256-bit BIP39 entropy is the
// FIPS 204 seed xi, no PBKDF2), and only PUBLIC values are printed: the key fingerprint the
// device shows (SHA-256 of the public key), its keccak256 and the wallet address.
//
// Nothing is written to disk and nothing leaves the machine. The words still pass through
// this computer's memory, so run it only on a machine you trust.
//
// Usage (WSL or Linux, from BVCC_Quantum_Wallet_Account):
//   node tools/verify-words.mjs <path to @noble/post-quantum/ml-dsa.js> [--expect <fingerprint hex prefix>]
//
// noble's ML-DSA-65 key generation was checked byte for byte against the firmware's
// mldsa-native build (same public key for three seeds) before this tool was written.
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { pathToFileURL } from "node:url";
import { QUANTUM_FACTORY, QUANTUM_LOGIC, cloneAddress, keccak256, toChecksumAddress } from "./bvcc-eth.mjs";

const WORDLIST = new URL("../../BVCC_Quantum_Signer/bip39_english.h", import.meta.url);
/** SHA-256 of the official BIP39 English list (english.txt, one word per line). */
const WORDLIST_SHA256 = "2f5eed53a4727b4bf8880d8f3f199efc90e58503646d9ff8eff3a2ed3b24dbda";

const args = process.argv.slice(2);
const mldsaPath = args.find((a) => !a.startsWith("--") && args[args.indexOf(a) - 1] !== "--expect");
const expectAt = args.indexOf("--expect");
const expected = expectAt >= 0 ? (args[expectAt + 1] || "").toLowerCase().replace(/^0x/, "") : null;
if (!mldsaPath) {
  console.error("Usage: node tools/verify-words.mjs <path to @noble/post-quantum/ml-dsa.js> [--expect <fingerprint prefix>]");
  process.exit(2);
}
if (!process.stdin.isTTY) {
  console.error("Run this in an interactive terminal: the words are typed, never piped or passed as arguments.");
  process.exit(2);
}
const { ml_dsa65 } = await import(pathToFileURL(mldsaPath).href);

const words = [...readFileSync(WORDLIST, "utf8").matchAll(/"([a-z]+)"/g)].map((m) => m[1]);
const listHash = createHash("sha256").update(words.join("\n") + "\n").digest("hex");
if (words.length !== 2048 || listHash !== WORDLIST_SHA256) {
  console.error("The firmware word list is not the official BIP39 English list.");
  process.exit(1);
}

/** Same rule as the device keyboard: the first 4 letters, or the whole word if shorter. */
function lookup(text) {
  const t = text.trim().toLowerCase();
  if (t.length < 3) return -1;
  for (let i = 0; i < 2048; i++) {
    if ((t.length >= 4 && words[i].startsWith(t.slice(0, 4)) && (t.length === 4 || words[i] === t)) || words[i] === t) return i;
  }
  return -1;
}

/** Reads one line with no echo. */
function readHidden(prompt) {
  return new Promise((resolve) => {
    process.stdout.write(prompt);
    const stdin = process.stdin;
    let buf = "";
    stdin.setRawMode(true);
    stdin.resume();
    stdin.setEncoding("utf8");
    const onData = (chunk) => {
      for (const ch of chunk) {
        if (ch === "\u0003") { process.stdout.write("\n"); process.exit(130); }        // Ctrl-C
        if (ch === "\r" || ch === "\n") {
          stdin.setRawMode(false); stdin.pause(); stdin.removeListener("data", onData);
          resolve(buf); buf = ""; return;
        }
        if (ch === "\u007f" || ch === "\b") { buf = buf.slice(0, -1); continue; }        // backspace
        if (ch >= " " && ch <= "~") buf += ch;
      }
    };
    stdin.on("data", onData);
  });
}

console.log("Type each word (or its first 4 letters) and press Enter. Nothing is shown on screen.");
const indices = [];
while (indices.length < 24) {
  const i = lookup(await readHidden(`Word ${String(indices.length + 1).padStart(2, "0")}/24: `));
  if (i < 0) { console.log(" not a BIP39 word, type it again"); continue; }
  indices.push(i);
  console.log(" ok");
}

// 24 words = 264 bits: 256 bits of entropy followed by the 8-bit checksum SHA-256(entropy)[0].
const bits = indices.map((i) => i.toString(2).padStart(11, "0")).join("");
indices.fill(0);
const data = new Uint8Array(33);
for (let i = 0; i < 33; i++) data[i] = parseInt(bits.slice(i * 8, i * 8 + 8), 2);
const entropy = data.slice(0, 32);
const checksumOk = createHash("sha256").update(entropy).digest()[0] === data[32];
data.fill(0);
if (!checksumOk) {
  entropy.fill(0);
  console.log("\nINVALID CHECKSUM: a word is wrong or out of order. Nothing else was computed.");
  process.exit(1);
}

const { publicKey, secretKey } = ml_dsa65.keygen(entropy);
entropy.fill(0);
secretKey.fill(0);
const fingerprint = createHash("sha256").update(publicKey).digest("hex");
const keyHash = keccak256(publicKey);
// The 1.0 factory and logic give the same wallet address on every chain where they exist.
const wallet = toChecksumAddress(cloneAddress(QUANTUM_FACTORY, QUANTUM_LOGIC, keyHash));
const hex = (b) => Buffer.from(b).toString("hex");

console.log("\nChecksum OK.");
console.log("Key fingerprint (SHA-256, as the device shows it):", fingerprint);
console.log("Key hash (keccak256):", "0x" + hex(keyHash));
console.log("BVCC Quantum Wallet address:", wallet);
if (expected) {
  const match = fingerprint.startsWith(expected);
  console.log(match ? `MATCH: the words rebuild the key ${expected}…` : `NO MATCH: expected ${expected}…`);
  process.exit(match ? 0 : 1);
}
