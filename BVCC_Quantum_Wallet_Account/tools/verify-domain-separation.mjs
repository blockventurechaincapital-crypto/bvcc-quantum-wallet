// Reverse domain-separation test: a USB message signature from the device (early firmware SIGN, FIPS 204
// context "BVCC-USB-v1:<request id>") must never pass as an on-chain authorization (context
// "BVCC-QW-v1" over a 32-byte digest, the only thing the account's verifier accepts).
//
// Input: the record the web console shows after "Signature verified" (save it as a .json file).
// The tool checks, with the device's real public key and signature:
//   1. the signature IS valid under its own USB context (it is a genuine device signature);
//   2. it is NOT valid under the empty context (untagged SIGN) nor under "BVCC-QW-v1", for the
//      message itself or any 32-byte digest derived from it (keccak256, SHA-256, zero-padded);
//   3. the deployed BVCCMLDSA65SignerVerifier on Arbitrum Sepolia (eth_call, read-only) rejects
//      it for the same digests, with the key hash registered there.
//
// Usage: node tools/verify-domain-separation.mjs <record.json> <path to @noble/post-quantum/ml-dsa.js>
//          --viem <path to viem/_esm/index.js> [--rpc https://sepolia-rollup.arbitrum.io/rpc]
// viem is not a dependency of this repository: point --viem at any viem 2.x install.
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { pathToFileURL } from "node:url";
import { CONTEXT, keccak256 } from "./bvcc-eth.mjs";

const VERIFIER = "0x50C47499b075eaB1998FF7F0cFa1dF51940D1900";
const VALID = "0x024ad318"; // IERC7913SignatureVerifier.verify.selector
const [recordPath, mldsaPath] = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = process.argv.indexOf(name);
  return i > 0 ? process.argv[i + 1] : fallback;
};
if (!recordPath || !mldsaPath || !opt("--viem")) {
  console.error("Usage: node tools/verify-domain-separation.mjs <record.json> <ml-dsa.js> --viem <path to viem/_esm/index.js> [--rpc URL]");
  process.exit(2);
}
const rpc = opt("--rpc", "https://sepolia-rollup.arbitrum.io/rpc");
const viemPath = opt("--viem");
const { ml_dsa65 } = await import(pathToFileURL(mldsaPath).href);
const viem = await import(pathToFileURL(viemPath).href);

const record = JSON.parse(readFileSync(recordPath, "utf8"));
const hex = (s) => Buffer.from(s.replace(/^0x/, ""), "hex");
const publicKey = new Uint8Array(hex(record.publicKeyHex));
const signature = new Uint8Array(hex(record.signatureHex));
const message = new Uint8Array(hex(record.messageHex));
const usbContext = new Uint8Array(hex(record.contextHex));
const fingerprint = createHash("sha256").update(publicKey).digest("hex");
const keyHash = keccak256(publicKey);
console.log(`Device key ${fingerprint.slice(0, 16)}…, message "${record.message}" (${message.length} bytes), context "${Buffer.from(usbContext).toString()}"`);

let failures = 0;
const check = (ok, label) => { console.log((ok ? "OK    " : "FAIL  ") + label); if (!ok) failures++; };
const verify = (msg, ctx) => ml_dsa65.verify(signature, msg, publicKey, { context: ctx });

check(verify(message, usbContext), "genuine: valid under its own USB context");
check(!verify(message, new Uint8Array()), "invalid under the empty context (untagged SIGN)");
check(!verify(message, CONTEXT), "invalid under BVCC-QW-v1 for the message itself");

const padded = new Uint8Array(32);
padded.set(message.slice(0, 32));
const digests = {
  "keccak256(message)": keccak256(message),
  "sha256(message)": new Uint8Array(createHash("sha256").update(message).digest()),
  "message zero-padded to 32 bytes": padded,
};
for (const [name, digest] of Object.entries(digests)) {
  check(!verify(digest, CONTEXT), `invalid under BVCC-QW-v1 for ${name}`);
}

const client = viem.createPublicClient({ transport: viem.http(rpc, { timeout: 60_000 }) });
const abi = viem.parseAbi([
  "function verify(bytes key, bytes32 hash, bytes signature) view returns (bytes4)",
  "function isKeyReady(bytes32 publicKeyHash) view returns (bool)",
]);
const ready = await client.readContract({ address: VERIFIER, abi, functionName: "isKeyReady", args: [viem.toHex(keyHash)] });
check(ready, `key hash registered in the Arbitrum Sepolia verifier ${VERIFIER}`);
for (const [name, digest] of Object.entries(digests)) {
  const result = await client.readContract({
    address: VERIFIER, abi, functionName: "verify",
    args: [viem.toHex(keyHash), viem.toHex(digest), viem.toHex(signature)],
  });
  check(result !== VALID, `on-chain verifier rejects it for ${name} (returned ${result})`);
}
// Positive control: an on-chain signature of the same device (a recorded BIND,
// test/fixtures/hardware-v0.8.json) passes this verifier, so the rejections
// above come from the signature, not from a call that always fails.
const fixture = JSON.parse(readFileSync(new URL("../test/fixtures/hardware-v0.8.json", import.meta.url), "utf8"));
if (fixture.publicKeySha256.replace(/^0x/, "") === fingerprint) {
  const control = await client.readContract({
    address: VERIFIER, abi, functionName: "verify",
    args: [viem.toHex(keyHash), fixture.bindingDigest, fixture.bindingSignature],
  });
  check(control === VALID, `control: the device's own BIND signature passes the verifier (returned ${control})`);
} else {
  console.log("SKIP  control: the record is not from the device key 25710f5f…");
}
console.log(failures ? `\n${failures} check(s) FAILED.` : "\nAll checks passed: the USB signature is useless on-chain.");
process.exit(failures ? 1 : 0);
