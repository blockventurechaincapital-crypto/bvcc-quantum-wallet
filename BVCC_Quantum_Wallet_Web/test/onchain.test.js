import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";
import { ml_dsa65 } from "@noble/post-quantum/ml-dsa.js";
import { LineFramer, PUBLIC_KEY_BYTES, SIGNATURE_BYTES, WIRE_PREFIX, decodeHex, toHex } from "../public/protocol.js";
import {
  CONTEXT, ENTRY_POINT_V09, QUANTUM_FACTORY, QUANTUM_LOGIC, bindingDigest, bytesToHex, cloneAddress, concatBytes,
  encodeExecuteBatch, hexToBytes, packUints, packUopRequest, publicKeyHash, reviewUserOpRequest, screensText,
  toChecksumAddress, word,
} from "../public/eth.js";
import {
  bindingPreview, bindingRecord, parseDeployment, parseUserOpRequest, signedUserOpFileName, signedUserOpRecord,
  userOpPreview,
} from "../public/onchain.js";
import { verifyOnchainSignature } from "../public/verify.js";
import { WalletSerial } from "../public/serial.js";

// Signed by the physical wallet for the Foundry test addresses (0x…b0cc0003 / 0x…b0cc0004).
const hardware = JSON.parse(await readFile(new URL("./fixtures/hardware-v0.7.json", import.meta.url), "utf8"));
const key = hexToBytes(hardware.publicKey);
const deploymentText = JSON.stringify({
  chainId: 31337, entryPoint: ENTRY_POINT_V09, factory: hardware.factory, implementation: hardware.implementation,
});
const { digest, signature, userOpSignature, ...request } = hardware.userOp; // request as written by PrepareUserOp
const { userOpHash } = request;
const requestText = JSON.stringify(request);
const validUntil = Number(request.validUntil);

test("binding preview: the 1.0 pair is shown; the Foundry test pair is refused", () => {
  const fp = hardware.publicKeySha256.slice(2);
  // The device's own 1.0 wallet: logic and factory pinned as a pair.
  const v1 = parseDeployment(JSON.stringify({ chainId: 421614, entryPoint: ENTRY_POINT_V09, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC }));
  const preview = bindingPreview(v1, key, fp);
  assert.equal(preview.wallet, "0xbcf2033d38C96A2334b1636d343B02fCD957D6F9");
  assert.deepEqual(preview.rows.map((r) => r.text), [
    "Binds this key. Same address on every chain.", "Wallet address:", preview.wallet, "Factory:",
    toChecksumAddress(QUANTUM_FACTORY), "Account: v1.0, protocol fee 0.15%", "This device key (SHA-256):",
    fp.slice(0, 32), fp.slice(32),
  ]);
  assert.equal(bytesToHex(preview.digest), bytesToHex(bindingDigest(preview.wallet, publicKeyHash(key))));
  // A known logic with another factory, and a test pair, are never bound (security review
  // 2026-12-09, finding 3). The test pair is still accepted for operations on Anvil.
  assert.throws(() => bindingPreview({ ...v1, factory: hardware.factory }, key, fp), /UNSUPPORTED_ACCOUNT/);
  const deployment = parseDeployment(deploymentText);
  assert.equal(deployment.chainName, "Anvil local");
  assert.equal(deployment.account, "v1.0, protocol fee 0.15%");
  assert.throws(() => bindingPreview(deployment, key, fp), /UNSUPPORTED_ACCOUNT/);
  // The binding the wallet signed for that pair still verifies.
  const wallet = cloneAddress(hardware.factory, hardware.implementation, publicKeyHash(key));
  assert.equal(wallet, hardware.wallet);
  const digest = bindingDigest(wallet, publicKeyHash(key));
  assert.equal(bytesToHex(digest), hardware.bindingDigest);
  const sig = hexToBytes(hardware.bindingSignature);
  assert.equal(verifyOnchainSignature(key, digest, sig), true);
  const otherDigest = digest.slice();
  otherDigest[0] ^= 1;
  assert.equal(verifyOnchainSignature(key, otherDigest, sig), false);
  assert.equal(ml_dsa65.verify(sig, digest, key, { context: new TextEncoder().encode("BVCC-USB-v1:x") }), false);
  const record = bindingRecord({
    deployment, preview: { wallet, publicKeyHash: bytesToHex(publicKeyHash(key)), digest }, publicKey: key,
    fingerprint: fp, firmware: "0.7.0", signature: sig,
  });
  for (const field of ["publicKey", "bindingSignature", "factory", "implementation", "wallet", "bindingDigest"]) {
    assert.equal(record[field].toLowerCase(), hardware[field].toLowerCase(), field);
  }
});

test("deployment files outside the wallet's scope are refused", () => {
  const base = JSON.parse(deploymentText);
  for (const [change, message] of [
    [{ chainId: 10 }, /Unsupported chain/], // Optimism: not one of the wallet's chains
    [{ factory: "0x1234" }, /factory/],
    [{ entryPoint: "0x4337084d9e255ff0702461cf8895ce9e3b5ff108" }, /another EntryPoint/],
    [{ implementation: "0x000000000000000000000000000000000000dEaD" }, /UNSUPPORTED_ACCOUNT/],
  ]) {
    assert.throws(() => parseDeployment(JSON.stringify({ ...base, ...change })), message);
  }
  assert.throws(() => parseDeployment("[1]"), /JSON object/);
  assert.throws(() => parseDeployment("x".repeat(70000)), /too large/);
});

test("UserOperation preview shows the wallet's screens and verifies the device signature", () => {
  const preview = userOpPreview(parseUserOpRequest(requestText), key, validUntil - 600);
  assert.equal(preview.expected.userOpHash, userOpHash);
  assert.equal(bytesToHex(preview.review.digest), digest);
  const hash = userOpHash.slice(2);
  assert.equal(screensText(preview.screens), [
    "1/2 SEND ETH", "  To:", "  0x000000000000000000000000000000000000cafE", "  Amount: 0.01 ETH",
    "  Protocol fee (0.15%): 0.000015 ETH", "  Recipient gets: 0.009985 ETH",
    "2/2 SUMMARY", "  Network: Anvil local (31337)", "  From (this device's wallet):", "  " + hardware.wallet,
    "  Account: v1.0, protocol fee 0.15%", "  Max network fee: 0.0094 ETH", "  Nonce: 0", "  Expires: 2027-01-15 09:00:00 UTC",
    "  Operation hash:", "  " + hash.slice(0, 32), "  " + hash.slice(32), "",
  ].join("\n"));
  assert.equal(preview.blocked, "");
  assert.equal(verifyOnchainSignature(key, preview.review.digest, hexToBytes(signature)), true);
  const record = signedUserOpRecord(request, preview, hexToBytes(signature), "1.1.1");
  assert.equal(record.userOpSignature, userOpSignature);
  assert.equal(record.nonce, "0");
  assert.equal(signedUserOpFileName(request), "userop-signed-31337-0.json");
});

test("expired, short-lived and long-lived requests are flagged by the computer's clock", () => {
  const parsed = parseUserOpRequest(requestText);
  assert.match(userOpPreview(parsed, key, validUntil + 1).blocked, /expired/);
  assert.match(userOpPreview(parsed, key, validUntil - 30).blocked, /under a minute/);
  assert.equal(userOpPreview(parsed, key, validUntil - 7200).blocked, "");
  assert.match(userOpPreview(parsed, key, validUntil - 7200).warning, /more than an hour/);
});

test("requests the wallet would refuse are refused with its status name", () => {
  const cases = [
    [{ chainId: 10 }, /Unsupported chain/],
    [{ chainId: 1 }, /UNSUPPORTED_ACCOUNT/], // Ethereum is supported, the Foundry test logic is not
    [{ kind: "other" }, /BVCC-UOP-v1/],
    [{ nonce: (1n << 64n).toString(), userOpHash }, /UNSUPPORTED_NONCE/],
    [{ preVerificationGas: (1n << 64n).toString() }, /UNSUPPORTED_GAS/],
    [{ entryPoint: "0x4337084d9e255ff0702461cf8895ce9e3b5ff108" }, /UNSUPPORTED_ENTRY_POINT/],
    [{ implementation: "0x000000000000000000000000000000000000dEaD" }, /UNSUPPORTED_ACCOUNT/],
    [{ chainId: 421614 }, /UNSUPPORTED_ACCOUNT/], // Foundry test logic is accepted on Anvil only
    [{ callData: request.callData.slice(0, -2) + "01" }, /UNSUPPORTED_CALL/],
    [{ sender: "0x000000000000000000000000000000000000dEaD" }, /REQUEST_FORMAT: Request is not for this device's wallet/],
    [{ accountGasLimits: "0x" + "00".repeat(15) + "01" + "00".repeat(16) }, /REQUEST_FORMAT: userOpHash/],
  ];
  for (const [change, message] of cases) {
    assert.throws(() => userOpPreview(parseUserOpRequest(JSON.stringify({ ...request, ...change })), key, validUntil - 600),
      message, JSON.stringify(change));
  }
});

test("an approve + swap batch shows each call and the 0.15 % fee", () => {
  const USDC = "0x75faf114eafb1BDbe2F0316DF893fd58CE46AA4d";
  const WETH = "0x980B62Da83eFf3D4576C647993b0c1D7faf17c73";
  const ROUTER = "0x101F443B4d1b059569D643917553c771E1b9663E";
  const factory = QUANTUM_FACTORY;
  const implementation = QUANTUM_LOGIC;
  const draft = {
    kind: "BVCC-UOP-v1", chainId: 421614, entryPoint: ENTRY_POINT_V09, factory, implementation, nonce: "2",
    accountGasLimits: bytesToHex(packUints(3_900_000n, 1_200_000n)), preVerificationGas: "120000",
    gasFees: bytesToHex(packUints(1_000_000n, 41_000_000n)), validUntil: String(validUntil), callData: "0x",
  };
  const sender = reviewUserOpRequest({ ...draft, callData: request.callData }, key).sender;
  const approve = concatBytes(hexToBytes("0x095ea7b3"), word(BigInt(ROUTER)), word(10_000_000n));
  const swap = concatBytes(hexToBytes("0x04e45aaf"), word(BigInt(USDC)), word(BigInt(WETH)), word(3000n),
    word(BigInt(sender)), word(10_000_000n), word(3_100_000_000_000_000n), word(0n));
  draft.callData = bytesToHex(encodeExecuteBatch([{ target: USDC, data: approve }, { target: ROUTER, data: swap }]));
  const review = reviewUserOpRequest(draft, key);
  const preview = userOpPreview(parseUserOpRequest(JSON.stringify({
    ...draft, sender, userOpHash: bytesToHex(review.userOpHash),
  })), key, validUntil - 600);
  assert.deepEqual(preview.screens.map((s) => s.title), ["1/3 APPROVE USDC", "2/3 SWAP", "3/3 SUMMARY"]);
  const text = screensText(preview.screens);
  for (const line of [
    "  Spender: Uniswap SwapRouter02", "  Allowance: 10 USDC", "  Sell: 10 USDC", "  Receive at least:", "  0.0031 WETH",
    " sRecipient: this wallet", "  Protocol fee: 0.15% of WETH received", "  (at least 0.00000465 WETH)",
    "  Account: v1.0, protocol fee 0.15%",
  ]) assert.ok(text.includes(line + "\n"), line);
  assert.equal(packUopRequest(draft).length, 204 + 836);
});

// ------------------------------------------------------------------ USB serial

class FakePort extends EventTarget {
  commands = [];
  async open() {
    this.readable = new ReadableStream({ start: (controller) => { this.incoming = controller; } });
    this.writable = new WritableStream({
      write: (chunk) => {
        const command = new TextDecoder().decode(chunk).slice(0, -1);
        if (this.nextWrite) {
          this.nextWrite(command);
          this.nextWrite = null;
        } else {
          this.commands.push(command);
        }
      },
    });
  }
  async close() {}
  takeCommand() {
    if (this.commands.length) return Promise.resolve(this.commands.shift());
    return new Promise((resolve) => { this.nextWrite = resolve; });
  }
  line(text) {
    this.incoming.enqueue(new TextEncoder().encode(text + "\r\n"));
  }
}

async function start(t) {
  const port = new FakePort();
  const wallet = new WalletSerial(port);
  await wallet.open();
  t.after(() => wallet.close());
  return { port, wallet };
}

async function take(port, prefix) {
  const line = await port.takeCommand();
  const tag = line.slice(0, WIRE_PREFIX.length + 32);
  assert.match(tag, /^BVCC\/1 [0-9a-f]{32}$/);
  assert.ok(line.slice(tag.length + 1).startsWith(prefix), line.slice(tag.length + 1, tag.length + 40));
  return { tag, command: line.slice(tag.length + 1) };
}

const bare = (hex) => hex.slice(2).toLowerCase();
const sigHex = bare(hardware.bindingSignature);

test("BIND sends both addresses and accepts only the reply naming the expected wallet and key", async (t) => {
  const { port, wallet } = await start(t);
  const expected = { wallet: hardware.wallet, publicKeyHash: bytesToHex(publicKeyHash(key)) };
  const progress = [];
  const ok = wallet.bind(hardware.factory, hardware.implementation, expected, (p) => progress.push(p));
  const { tag, command } = await take(port, "BIND ");
  assert.equal(command, "BIND " + bare(hardware.factory) + " " + bare(hardware.implementation));
  port.line(tag + " PENDING");
  port.line(tag + " HOLD_REQUIRED");
  port.line(tag + " BOUND " + bare(hardware.wallet) + " " + bare(expected.publicKeyHash) + " " + sigHex);
  const result = await ok;
  assert.equal(toHex(result.signature), sigHex);
  assert.deepEqual(progress, ["PENDING", "HOLD_REQUIRED"]);

  const mismatch = assert.rejects(wallet.bind(hardware.factory, hardware.implementation, expected), { code: "PROTOCOL" });
  const second = await take(port, "BIND ");
  port.line(second.tag + " PENDING");
  port.line(second.tag + " BOUND " + "11".repeat(20) + " " + bare(expected.publicKeyHash) + " " + sigHex);
  await mismatch;

  const timeout = assert.rejects(wallet.bind(hardware.factory, hardware.implementation, expected),
    { code: "TIMEOUT", message: /120-second/ });
  const third = await take(port, "BIND ");
  port.line(third.tag + " PENDING");
  port.line(third.tag + " TIMEOUT");
  await timeout;
  await assert.rejects(wallet.bind("0x12", hardware.implementation, expected), { code: "REQUEST_FORMAT" });
});

test("UOP sends the packed request and maps the wallet's refusals", async (t) => {
  const { port, wallet } = await start(t);
  const preview = userOpPreview(parseUserOpRequest(requestText), key, validUntil - 600);
  const ok = wallet.signUserOp(preview.packed, preview.expected);
  const { tag, command } = await take(port, "UOP ");
  assert.equal(command, "UOP " + toHex(packUopRequest(request)));
  port.line(tag + " PENDING");
  port.line(tag + " SIGNED_UOP " + bare(hardware.wallet) + " " + bare(userOpHash) + " " + bare(signature));
  assert.equal(toHex((await ok).signature), bare(signature));

  for (const code of ["UNSUPPORTED_CHAIN", "UNSUPPORTED_CALL", "UNSUPPORTED_ACCOUNT", "INVALID_EXPIRY", "REQUEST_FORMAT"]) {
    const refused = assert.rejects(wallet.signUserOp(preview.packed, preview.expected), { code });
    port.line((await take(port, "UOP ")).tag + " ERROR " + code);
    await refused;
  }

  const wrongHash = assert.rejects(wallet.signUserOp(preview.packed, preview.expected), { code: "PROTOCOL" });
  const next = await take(port, "UOP ");
  port.line(next.tag + " PENDING");
  port.line(next.tag + " SIGNED_UOP " + bare(hardware.wallet) + " " + "00".repeat(32) + " " + bare(signature));
  await wrongHash;
  await assert.rejects(wallet.signUserOp(new Uint8Array(10), preview.expected), { code: "REQUEST_FORMAT" });
});

test("the framer accepts the longest SIGNED_UOP reply", () => {
  const lines = [];
  const reply = WIRE_PREFIX + "a".repeat(32) + " SIGNED_UOP " + "b".repeat(40) + " " + "c".repeat(64) + " "
    + "d".repeat(SIGNATURE_BYTES * 2);
  new LineFramer().push(new TextEncoder().encode(reply + "\n"), (...line) => lines.push(line));
  assert.deepEqual(lines, [[reply, false]]);
  assert.equal(decodeHex(bare(hardware.publicKey), PUBLIC_KEY_BYTES).length, PUBLIC_KEY_BYTES);
  assert.equal(new TextDecoder().decode(CONTEXT), "BVCC-QW-v1");
});
