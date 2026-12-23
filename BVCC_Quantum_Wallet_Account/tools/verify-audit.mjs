// Checks an AUDIT run of the BVCC Quantum Wallet identity creation (a firmware build with
// BVCC_AUDIT_MODE=1): the user records the commitment, rolls the dice, moves the finger,
// sees the 24 words, then holds DISCARD; the device deletes that identity and reveals its
// three inputs over USB. This tool, given the device's serial output, recomputes:
//
//   commitment = SHA-256("BVCC-COMMIT-v1" || hw)             must equal what the device showed
//                                                             BEFORE the first roll
//   seed       = SHA-256("BVCC-ENTROPY-v1" || hw || dice || touch)
//   words      = BIP39 English encoding of the seed          must equal the 24 words shown
//
// and prints the dice in groups of ten, to compare with the rolls entered. A discarded
// identity is public test data: never use its words.
//
// Usage: node tools/verify-audit.mjs <file with the serial output of the run>
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";

const WORDLIST = new URL("../../BVCC_Quantum_Signer/bip39_english.h", import.meta.url);
const WORDLIST_SHA256 = "2f5eed53a4727b4bf8880d8f3f199efc90e58503646d9ff8eff3a2ed3b24dbda";
const DICE_ROLLS = 100;

const file = process.argv[2];
if (!file) { console.error("Usage: node tools/verify-audit.mjs <serial output file>"); process.exit(2); }
const text = readFileSync(file, "utf8");
const field = (name) => {
  const all = [...text.matchAll(new RegExp("^" + name + "=([0-9a-f]+)\\s*$", "gm"))];
  if (all.length !== 1) throw new Error(`Expected exactly one ${name}= line, found ${all.length}.`);
  return Buffer.from(all[0][1], "hex");
};
const sha256 = (...parts) => createHash("sha256").update(Buffer.concat(parts)).digest();

const words = [...readFileSync(WORDLIST, "utf8").matchAll(/"([a-z]+)"/g)].map((m) => m[1]);
if (words.length !== 2048 || createHash("sha256").update(words.join("\n") + "\n").digest("hex") !== WORDLIST_SHA256) {
  throw new Error("The firmware word list is not the official BIP39 English list.");
}
if (!text.includes("--- BVCC DISCARDED AUDIT v1 ---") || !text.includes("NO_IDENTITY_CREATED")) {
  throw new Error("No complete audit block in the file.");
}

const commitment = field("HYBRID_COMMITMENT");
const hw = field("HW_HEX");
const dice = field("DICE_HEX");
const touch = field("TOUCH_DIGEST_HEX");
let ok = true;
const check = (cond, label) => { console.log((cond ? "OK    " : "FAIL  ") + label); ok &&= cond; };

check(hw.length === 32 && touch.length === 32 && commitment.length === 32, "input lengths (32-byte hw, touch digest, commitment)");
check(dice.length === DICE_ROLLS && dice.every((d) => d >= 1 && d <= 6), `${DICE_ROLLS} dice, each 1 to 6`);
check(sha256(Buffer.from("BVCC-COMMIT-v1"), hw).equals(commitment), "commitment = SHA-256(BVCC-COMMIT-v1 || hw)");

const seed = sha256(Buffer.from("BVCC-ENTROPY-v1"), hw, dice, touch);
const checksum = sha256(seed)[0];
const bits = [...seed].map((b) => b.toString(2).padStart(8, "0")).join("") + checksum.toString(2).padStart(8, "0");
const phrase = Array.from({ length: 24 }, (_, i) => words[parseInt(bits.slice(i * 11, i * 11 + 11), 2)]);

console.log("\nDice entered (groups of ten):");
for (let i = 0; i < dice.length; i += 10) console.log("  " + String(i + 1).padStart(3) + "-" + String(i + 10).padStart(3) + ": " + [...dice.slice(i, i + 10)].join(" "));
console.log("\nThe 24 words the device must have shown (PUBLIC test data, never use them):");
for (let i = 0; i < 24; i += 6) console.log("  " + phrase.slice(i, i + 6).map((w, j) => String(i + j + 1).padStart(2, "0") + ". " + w).join("  "));
console.log(ok ? "\nAll checks passed. Compare the words above with the device's screens." : "\nAUDIT FAILED.");
process.exit(ok ? 0 : 1);
