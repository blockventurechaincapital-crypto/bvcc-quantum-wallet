// Stand-in for the physical device in scripted tests: synthetic key A (or B) from
// test/fixtures/synthetic-v0.7.json signs wallet bindings and UserOperation requests
// with the same policy the firmware applies. Never use it for real funds.
//
//   node tools/synthetic-device.mjs <ml-dsa.js> bind <deployment.json> <out.json> [A|B]
//   node tools/synthetic-device.mjs <ml-dsa.js> sign <request.json> <out.json> [A|B]
import { readFile, writeFile } from "node:fs/promises";
import { pathToFileURL } from "node:url";
import {
  CONTEXT, bindingDigest, bytesToHex, cloneAddress, encodeUserOpSignature, hexToBytes, publicKeyHash,
  reviewUserOpRequest,
} from "./bvcc-eth.mjs";
import { createHash } from "node:crypto";

const [mldsaPath, command, input, output, label = "A"] = process.argv.slice(2);
const { ml_dsa65 } = await import(pathToFileURL(mldsaPath).href);
const fixture = JSON.parse(await readFile(new URL("../test/fixtures/synthetic-v0.7.json", import.meta.url), "utf8"));
const seed = hexToBytes(fixture["key" + label].seed);
const { publicKey, secretKey } = ml_dsa65.keygen(seed);
const sign = (digest) => ml_dsa65.sign(digest, secretKey, { context: CONTEXT, extraEntropy: false });
const source = JSON.parse(await readFile(input, "utf8"));

if (command === "bind") {
  const keyHash = publicKeyHash(publicKey);
  const wallet = cloneAddress(source.factory, source.implementation, keyHash);
  const digest = bindingDigest(wallet, keyHash);
  await writeFile(output, JSON.stringify({
    kind: "BVCC-BIND-v1", source: "synthetic-" + label,
    publicKey: bytesToHex(publicKey), publicKeyHash: bytesToHex(keyHash),
    publicKeySha256: "0x" + createHash("sha256").update(publicKey).digest("hex"),
    factory: source.factory, implementation: source.implementation, wallet,
    bindingDigest: bytesToHex(digest), bindingSignature: bytesToHex(sign(digest)),
  }, null, 1) + "\n");
  console.log("bound", wallet);
} else if (command === "sign") {
  // A foreign key (B) signs the digest of a request for A's wallet: review with A's key.
  const reviewKey = label === "A" ? publicKey : hexToBytes(fixture.keyA.publicKey);
  const review = reviewUserOpRequest(source, reviewKey);
  const signature = sign(review.digest);
  await writeFile(output, JSON.stringify({
    ...source, signedBy: "synthetic-" + label,
    signature: bytesToHex(signature),
    userOpSignature: bytesToHex(encodeUserOpSignature(review.validUntil, signature)),
  }, null, 1) + "\n");
  console.log("signed", bytesToHex(review.userOpHash), "with", review.calls.length, "call(s)");
} else {
  throw new Error("Command must be bind or sign.");
}
