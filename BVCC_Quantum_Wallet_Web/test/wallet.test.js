import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";
import {
  LineFramer, MAX_MESSAGE_BYTES, PUBLIC_KEY_BYTES, SIGNATURE_BYTES, WIRE_PREFIX,
  FIRMWARE_VERSION, decodeHex, messageError, parseInfo, parseLegacyInfo, signatureContext, toHex,
} from "../public/protocol.js";
import { BAUD_RATE, WalletSerial } from "../public/serial.js";
import {
  QUANTUM_FACTORY, ICONS, KNOWN_TOKENS, PINNED_TOKENS, QUANTUM_LOGIC, MAX_SIGN_MESSAGE_BYTES, NATIVE_ICONS, NATIVE_SYMBOLS, NETWORK_ICONS, SUPPORTED_CHAINS,
  TYPED_KIND, UNIVERSAL_ROUTERS, hexToBytes, knownToken, packMessageRequest, packTypedRequest,
} from "../public/eth.js";
import { decodeUniversalRouterSwap } from "../public/router.js";
import { LISTED_TOKENS } from "../public/tokens.js";
import { publicKeyFingerprint, verifyWalletSignature } from "../public/verify.js";

const encode = (text) => new TextEncoder().encode(text);
const decode = (bytes) => new TextDecoder().decode(bytes);
const fixture = JSON.parse(await readFile(new URL("./fixtures/mldsa-65.json", import.meta.url), "utf8"));
const fakeSignature = "01".repeat(SIGNATURE_BYTES);
// A BVCC-MSG-v1 request and the wallet and digest the caller expects in the reply.
const msgRequest = (text) => packMessageRequest({
  chainId: 421614, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC, message: "0x" + toHex(encode(text)),
});
const expected = { wallet: "0x" + "11".repeat(20), digest: "0x" + "22".repeat(32) };
const signedMsg = "SIGNED_MSG " + "11".repeat(20) + " " + "22".repeat(32) + " ";

class FakePort extends EventTarget {
  async open(options) {
    assert.equal(options.baudRate, BAUD_RATE);
    assert.equal(options.flowControl, "none");
    this.readable = new ReadableStream({ start: (controller) => { this.incoming = controller; } });
    this.writable = new WritableStream({
      write: (chunk) => {
        const command = decode(chunk).slice(0, -1);
        if (this.nextWrite) {
          this.nextWrite(command);
          this.nextWrite = null;
        } else {
          this.commands.push(command);
        }
      },
    });
  }

  commands = [];

  async close() {
    this.closed = true;
    assert.equal(this.readable.locked, false);
    assert.equal(this.writable.locked, false);
  }

  async takeCommand() {
    if (this.commands.length) return this.commands.shift();
    return new Promise((resolve) => { this.nextWrite = resolve; });
  }

  line(text) {
    this.incoming.enqueue(encode(text + "\r\n"));
  }
}

async function start(t) {
  const events = [];
  const port = new FakePort();
  const wallet = new WalletSerial(port, { log: (...event) => events.push(event) });
  await wallet.open();
  t.after(() => wallet.close());
  return { port, wallet, events };
}

async function takeTag(port, command) {
  const line = await port.takeCommand();
  assert.ok(line.startsWith(WIRE_PREFIX));
  const tag = line.slice(0, WIRE_PREFIX.length + 32);
  assert.match(tag, /^BVCC\/1 [0-9a-f]{32}$/);
  assert.equal(line.slice(tag.length + 1), command);
  return tag;
}

test("messages preserve the full printable ASCII range and physical display limit", () => {
  for (const value of ["a", "one space ~", "x".repeat(MAX_MESSAGE_BYTES)]) {
    assert.equal(messageError(value), "");
  }
  for (const value of ["", " x", "x ", "x  y", "x\ny", "x\r", "x\0", "é", "x".repeat(45)]) {
    assert.notEqual(messageError(value), "");
  }
});

test("bounded framing handles fragmentation, CRLF, and invalid bytes", () => {
  const framer = new LineFramer();
  const lines = [];
  const add = (...line) => lines.push(line);
  // The longest legal reply is SIGNED_TYPED <wallet> <digest> <signature>.
  const max = WIRE_PREFIX + "a".repeat(32) + " SIGNED_TYPED " + "b".repeat(40) + " " + "c".repeat(64) + " " + fakeSignature;
  framer.push(encode(max.slice(0, 1000)), add);
  framer.push(encode(max.slice(1000) + "\r"), add);
  framer.push(encode("\n" + max + "f\nx\rX\nready\n"), add);
  framer.push(Uint8Array.of(255, 10), add);
  assert.deepEqual(lines, [[max, false], [max, true], ["x", true], ["ready", false], ["", true]]);
});

test("accepts correlated status and exact key length, ignoring unsolicited status", async (t) => {
  const { port, wallet, events } = await start(t);
  const request = wallet.info();
  const tag = await takeTag(port, "INFO");
  port.line("BVCC/1 " + "a".repeat(32) + " INFO 0.5.0 ML-DSA-65 READY DICE=10");
  port.line("READY");
  port.line(tag + " INFO 0.5.0 ML-DSA-65 PIN_REQUIRED DICE=10");
  assert.deepEqual(await request, { version: "0.5.0", state: "PIN_REQUIRED", legacy: false });

  const getKey = wallet.publicKey();
  const keyTag = await takeTag(port, "PUBKEY");
  port.line(keyTag + " PUBKEY " + fixture.publicKeyHex);
  assert.equal(toHex(await getKey), fixture.publicKeyHex);
  assert.ok(events.some(([, text]) => text.includes("unsolicited")));
  assert.ok(events.every(([, text]) => !text.includes(fixture.publicKeyHex)));
});

test("recognizes legacy firmware through a read-only diagnostic", async (t) => {
  const { port, wallet } = await start(t);
  const detection = wallet.detect();
  await takeTag(port, "INFO");
  port.line("ERROR COMMAND");
  assert.equal(await port.takeCommand(), "INFO");
  port.line("INFO BVCC v0.4c.1 ML-DSA-65 STATE=16 HEAP=190000 STACK_FREE=1200 RNG_MODE=ALWAYS RNG_STATUS=2 HYBRID_TEST=1 DICE_REQUIRED=10 VAULT_TEST=1");
  assert.deepEqual(await detection, { version: "0.4c.1", state: "PIN_REQUIRED", legacy: true });
});

test("status lines: 100 dice, blind signing, menu views, the erased and the lock screens", () => {
  assert.equal(FIRMWARE_VERSION, "1.4.0");
  assert.deepEqual(parseInfo("INFO 1.3.2 ML-DSA-65 READY DICE=100 BLIND=1 BLIND_TYPED=0"),
    { version: "1.3.2", state: "READY", legacy: false, blind: true, blindTyped: false });
  assert.deepEqual(parseInfo("INFO 1.3.2 ML-DSA-65 MENU DICE=100 BLIND=0 BLIND_TYPED=1"),
    { version: "1.3.2", state: "MENU", legacy: false, blind: false, blindTyped: true });
  // 1.3.1 and earlier report blind signing only
  assert.deepEqual(parseInfo("INFO 1.3.1 ML-DSA-65 READY DICE=100 BLIND=1"),
    { version: "1.3.1", state: "READY", legacy: false, blind: true });
  assert.equal(parseInfo("INFO 1.3.2 ML-DSA-65 READY DICE=100 BLIND=1 BLIND_TYPED=2"), null);
  assert.equal(parseInfo("INFO 1.3.0 ML-DSA-65 READY DICE=100 BLIND=2"), null);
  assert.deepEqual(parseInfo("INFO 0.9.0 ML-DSA-65 MENU DICE=100"), { version: "0.9.0", state: "MENU", legacy: false });
  assert.deepEqual(parseInfo("INFO 0.9.0 ML-DSA-65 READY DICE=100"), { version: "0.9.0", state: "READY", legacy: false });
  assert.equal(parseInfo("INFO 0.9.0 ML-DSA-65 READY DICE=99"), null);
  const legacy = (state) => "INFO BVCC v0.9.0 ML-DSA-65 STATE=" + state +
    " HEAP=200000 STACK_FREE=30000 RNG_MODE=ALWAYS RNG_STATUS=2 HYBRID_TEST=1 DICE_REQUIRED=100 VAULT_TEST=1";
  assert.equal(parseLegacyInfo(legacy(1)).state, "READY");
  for (const state of [17, 18, 19, 20]) assert.equal(parseLegacyInfo(legacy(state)).state, "MENU");
  assert.equal(parseLegacyInfo(legacy(21)).state, "SETUP");
  for (const state of [22, 23, 24]) assert.equal(parseLegacyInfo(legacy(state)).state, "MENU");
  assert.equal(parseLegacyInfo(legacy(25)).state, "PIN_REQUIRED");
  // 26 blind signing, 27 blind typed data (1.3.2), 28 contacts, 29 a contact (1.3.3)
  for (const state of [26, 27, 28, 29]) assert.equal(parseLegacyInfo(legacy(state)).state, "MENU");
  assert.equal(parseLegacyInfo(legacy(30)).state, "UPDATING");  // 1.4.0: a firmware file arriving
  assert.equal(parseLegacyInfo(legacy(31)), null);
});

test("rejects malformed, overlong, truncated, and wrong-type replies", async (t) => {
  const { port, wallet } = await start(t);
  for (const body of [
    " PUBKEY " + "a0".repeat(PUBLIC_KEY_BYTES - 1),
    " PUBKEY " + "zz".repeat(PUBLIC_KEY_BYTES),
    " PUBKEY " + "aa".repeat(4000),
    " PUBKEY " + "00".repeat(PUBLIC_KEY_BYTES) + "\rX",
    " INFO 0.5.0 ML-DSA-65 READY DICE=10",
  ]) {
    const error = assert.rejects(wallet.publicKey(), { code: "PROTOCOL" });
    port.line(await takeTag(port, "PUBKEY") + body);
    await error;
  }
});

test("requires PENDING before accepting a signature and rejects another wallet or digest", async (t) => {
  const { port, wallet } = await start(t);
  const request = msgRequest("abc");
  const command = "MSG " + toHex(request);
  const first = assert.rejects(wallet.signMessage(request, expected), { code: "PROTOCOL" });
  port.line(await takeTag(port, command) + " " + signedMsg + fakeSignature);
  await first;

  const second = assert.rejects(wallet.signMessage(request, expected), { code: "PROTOCOL" });
  const tag = await takeTag(port, command);
  port.line(tag + " PENDING");
  port.line(tag + " SIGNED_MSG " + "33".repeat(20) + " " + "22".repeat(32) + " " + fakeSignature);
  await second;

  const third = assert.rejects(wallet.signMessage(request, expected), { code: "PROTOCOL" });
  const otherTag = await takeTag(port, command);
  port.line(otherTag + " PENDING");
  port.line(otherTag + " " + signedMsg + fakeSignature.slice(2));
  await third;

  await assert.rejects(wallet.signMessage(request.slice(0, 50), expected), { code: "REQUEST_FORMAT" });
  await assert.rejects(wallet.signMessage(request, { wallet: expected.wallet }), { code: "REQUEST_FORMAT" });
});

test("tracks one request through short holds and a fragmented export", async (t) => {
  const { port, wallet, events } = await start(t);
  const progress = [];
  const message = "A".repeat(MAX_SIGN_MESSAGE_BYTES);
  const request = msgRequest(message);
  const result = wallet.signMessage(request, expected, (phase) => progress.push(phase));
  const tag = await takeTag(port, "MSG " + toHex(request));
  await assert.rejects(wallet.info(), { code: "BUSY" });
  port.line(tag + " PENDING");
  port.line(tag + " HOLD_REQUIRED");
  const frame = tag + " " + signedMsg + fakeSignature + "\r\n";
  for (let i = 0; i < frame.length; i += 23) port.incoming.enqueue(encode(frame.slice(i, i + 23)));
  assert.deepEqual(await result, {
    requestId: tag.slice(WIRE_PREFIX.length),
    signature: decodeHex(fakeSignature, SIGNATURE_BYTES),
  });
  assert.deepEqual(progress, ["PENDING", "HOLD_REQUIRED"]);
  assert.ok(events.every(([, text]) => !text.includes(toHex(encode(message))) && !text.includes(fakeSignature)));
});

test("typed data (permits): TYPED request and SIGNED_TYPED reply", async (t) => {
  const { port, wallet } = await start(t);
  const request = packTypedRequest({
    typedKind: TYPED_KIND.PERMIT2_SINGLE, chainId: 421614, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
    token: "0x75faf114eafb1BDbe2F0316DF893fd58CE46AA4d", amount: 5n, expiration: 1n, nonce: 0n,
    spender: "0x101F443B4d1b059569D643917553c771E1b9663E", sigDeadline: 2n,
  });
  assert.equal(request.length, 153);
  const result = wallet.signTyped(request, expected);
  const tag = await takeTag(port, "TYPED " + toHex(request));
  port.line(tag + " PENDING");
  port.line(tag + " SIGNED_TYPED " + "11".repeat(20) + " " + "22".repeat(32) + " " + fakeSignature);
  assert.deepEqual((await result).signature, decodeHex(fakeSignature, SIGNATURE_BYTES));
  await assert.rejects(wallet.signTyped(request.slice(0, 48), expected), { code: "REQUEST_FORMAT" });
  const refused = assert.rejects(wallet.signTyped(request, expected), { code: "UNSUPPORTED_TYPED_DATA" });
  port.line(await takeTag(port, "TYPED " + toHex(request)) + " ERROR UNSUPPORTED_TYPED_DATA");
  await refused;
});

test("contacts: CONTACTS lists them, CONTACT_ADD waits for HOLD SAVE on the wallet", async (t) => {
  const { port, wallet } = await start(t);
  const beef = "000000000000000000000000000000000000beef", name = toHex(encode("Mi MetaMask"));
  const listed = wallet.contacts();
  port.line(await takeTag(port, "CONTACTS") + " CONTACTS 1 " + beef + name);
  assert.deepEqual(await listed, [{ address: "0x" + beef, name: "Mi MetaMask" }]);
  const empty = wallet.contacts();
  port.line(await takeTag(port, "CONTACTS") + " CONTACTS 0");
  assert.deepEqual(await empty, []);
  for (const bad of ["CONTACTS 2 " + beef + name, "CONTACTS 1 " + beef + toHex(encode("To: me")), "CONTACTS 1 " + beef]) {
    const reply = assert.rejects(wallet.contacts(), { code: "PROTOCOL" });
    port.line(await takeTag(port, "CONTACTS") + " " + bad);
    await reply;
  }
  const locked = assert.rejects(wallet.contacts(), { code: "LOCKED" });
  port.line(await takeTag(port, "CONTACTS") + " ERROR LOCKED");
  await locked;

  const progress = [];
  const saved = wallet.addContact("0x000000000000000000000000000000000000BeeF", "Mi MetaMask", (p) => progress.push(p));
  const tag = await takeTag(port, "CONTACT_ADD " + beef + " " + name);
  port.line(tag + " PENDING");
  port.line(tag + " HOLD_REQUIRED");
  port.line(tag + " CONTACT_SAVED " + beef);
  assert.equal(typeof (await saved).requestId, "string");
  assert.deepEqual(progress, ["PENDING", "HOLD_REQUIRED"]);
  // The reply must name the same address, after PENDING.
  const other = assert.rejects(wallet.addContact("0x" + beef, "x"), { code: "PROTOCOL" });
  const tag2 = await takeTag(port, "CONTACT_ADD " + beef + " 78");
  port.line(tag2 + " PENDING");
  port.line(tag2 + " CONTACT_SAVED " + "00".repeat(19) + "01");
  await other;
  const early = assert.rejects(wallet.addContact("0x" + beef, "x"), { code: "PROTOCOL" });
  port.line(await takeTag(port, "CONTACT_ADD " + beef + " 78") + " CONTACT_SAVED " + beef);
  await early;
  for (const [code, text] of [["CONTACT_NAME_TAKEN", "Another address"], ["CONTACTS_FULL", "32 contacts"], ["CONTACT_SELF", "own address"]]) {
    const refused = assert.rejects(wallet.addContact("0x" + beef, "x"), (e) => e.code === code && e.message.includes(text));
    port.line(await takeTag(port, "CONTACT_ADD " + beef + " 78") + " ERROR " + code);
    await refused;
  }
  const rejected = assert.rejects(wallet.addContact("0x" + beef, "x"), { code: "REJECTED" });
  const tag3 = await takeTag(port, "CONTACT_ADD " + beef + " 78");
  port.line(tag3 + " PENDING");
  port.line(tag3 + " REJECTED");
  await rejected;
  await assert.rejects(wallet.addContact("0x1234", "x"), { code: "REQUEST_FORMAT" });
  // Several at once (1.3.4): one review, one HOLD SAVE.
  const two = [{ address: "0x" + beef, name: "a" }, { address: "0x" + "11".repeat(20), name: "Bob" }];
  const many = wallet.addContacts(two);
  const tag4 = await takeTag(port, "CONTACTS_ADD 2 " + beef + "61 " + "11".repeat(20) + "426f62");
  port.line(tag4 + " PENDING");
  port.line(tag4 + " CONTACTS_SAVED 2");
  assert.equal(typeof (await many).requestId, "string");
  const wrongCount = assert.rejects(wallet.addContacts(two), { code: "PROTOCOL" });
  const tag5 = await takeTag(port, "CONTACTS_ADD 2 " + beef + "61 " + "11".repeat(20) + "426f62");
  port.line(tag5 + " PENDING");
  port.line(tag5 + " CONTACTS_SAVED 1");
  await wrongCount;
  await assert.rejects(wallet.addContacts([]), { code: "REQUEST_FORMAT" });
  await assert.rejects(wallet.addContacts([{ address: "0x" + beef, name: "To: me" }]), { code: "REQUEST_FORMAT" });
});

test("handles wallet lock, physical rejection and wallet expiry for the active request", async (t) => {
  const { port, wallet } = await start(t);
  for (const code of ["LOCKED", "REJECTED", "TIMEOUT"]) {
    const request = msgRequest("test");
    const result = assert.rejects(wallet.signMessage(request, expected), { code });
    const tag = await takeTag(port, "MSG " + toHex(request));
    if (code === "LOCKED") port.line(tag + " ERROR LOCKED");
    else {
      port.line(tag + " PENDING");
      port.line(tag + " " + code);
    }
    await result;
  }
});

test("times out without accepting a late response as the next request", async (t) => {
  const { port, wallet } = await start(t);
  const missing = assert.rejects(wallet.info(), { code: "NO_RESPONSE" });
  const stale = await takeTag(port, "INFO");
  await missing;
  const fresh = wallet.info();
  const active = await takeTag(port, "INFO");
  assert.notEqual(active, stale);
  port.line(stale + " INFO 0.5.0 ML-DSA-65 READY DICE=10");
  port.line(active + " INFO 0.5.0 ML-DSA-65 LOCKED DICE=10");
  assert.equal((await fresh).state, "LOCKED");
});

test("USB removal rejects a pending sign and releases both streams", async (t) => {
  const { port, wallet } = await start(t);
  const request = msgRequest("test");
  const result = assert.rejects(wallet.signMessage(request, expected), { code: "DISCONNECTED" });
  port.line(await takeTag(port, "MSG " + toHex(request)) + " PENDING");
  port.dispatchEvent(new Event("disconnect"));
  await result;
  await wallet.close();
  assert.equal(port.closed, true);
});

test("independently generated FIPS 204 signature binds the key, message and request context", async () => {
  const key = decodeHex(fixture.publicKeyHex, PUBLIC_KEY_BYTES);
  const signature = decodeHex(fixture.signatureHex, SIGNATURE_BYTES);
  const { message, requestId } = fixture;
  assert.equal(decode(signatureContext(requestId)), "BVCC-USB-v1:" + requestId);
  assert.equal(await publicKeyFingerprint(key), fixture.publicKeySha256);
  assert.equal(verifyWalletSignature(key, message, signature, requestId), true);
  assert.equal(verifyWalletSignature(key, message, signature, "1".repeat(32)), false);
  assert.equal(verifyWalletSignature(key, message + "!", signature, requestId), false);
  const otherKey = key.slice();
  otherKey[0] ^= 1;
  assert.equal(verifyWalletSignature(otherKey, message, signature, requestId), false);
  const changedSignature = signature.slice();
  changedSignature[0] ^= 1;
  assert.equal(verifyWalletSignature(key, message, changedSignature, requestId), false);
  assert.equal(verifyWalletSignature(key, message, signature.slice(1), requestId), false);
});

test("token table: one entry per chain and address, ASCII symbols, logos the device has", () => {
  const seen = new Set();
  for (const t of KNOWN_TOKENS) {
    assert.match(t.address, /^0x[0-9a-f]{40}$/);
    assert.match(t.symbol, /^[!-'*-~]+(\([0-9a-f]{2,4}\))?$/);
    assert.ok(t.symbol.length <= 11, t.symbol + " fits the title");
    assert.match(t.symbol, /[A-Za-z]/);
    assert.ok(Number.isInteger(t.decimals) && t.decimals >= 0 && t.decimals <= 18);
    assert.ok(PINNED_TOKENS.includes(t) ? ICONS.includes(t.icon) : (t.icon === null || ICONS.includes(t.icon)) && !t.wrapsNative, t.symbol + " logo");
    assert.ok(t.chains.length >= 1 && t.chains.length <= 2);
    for (const chain of t.chains) {
      const key = chain + ":" + t.address;
      assert.ok(!seen.has(key), "listed twice: " + key);
      seen.add(key);
      assert.equal(knownToken(chain, t.address.toUpperCase().replace("0X", "0x")), t);
    }
  }
  // A name means one contract per chain: nothing else is called like a pinned token or the native coin.
  const names = new Map();
  for (const t of KNOWN_TOKENS) {
    for (const chain of t.chains) {
      const name = chain + ":" + t.symbol.toUpperCase();
      assert.ok(!names.has(name), "two tokens called " + name);
      names.set(name, t);
      assert.notEqual(t.symbol.toUpperCase(), NATIVE_SYMBOLS.get(chain), "named like the native coin");
    }
  }
  assert.equal(knownToken(42161, "0xf97f4df75117a78c1a5a0dbb814af92458539fb4").symbol, "LINK");
  assert.equal(knownToken(1, "0x89d24a6b4ccb1b6faa2625fe562bdd9a23260359"), null); // the old Sai: its contract says "DAI"
  assert.equal(knownToken(42161, "0xff970a61a04b1ca14834a43f5de4533ebddb5cc8").symbol, "USDC.e"); // its contract says "USDC"
  // The firmware searches each chain's list by address.
  for (const tokens of Object.values(LISTED_TOKENS)) {
    for (let i = 1; i < tokens.length; i++) assert.ok(tokens[i - 1][0] < tokens[i][0], "sorted by address");
  }
  // An address is named only on the chains it is listed for.
  assert.equal(knownToken(10, "0x0b2c639c533813f4aa9d7837caf62653d097ff85"), null);
  assert.equal(knownToken(8453, "0xaf88d065e77c8cc2239327c5edb3a432268e5831"), null); // Arbitrum One USDC
  for (const icon of [...NETWORK_ICONS.values(), ...NATIVE_ICONS.values()]) assert.ok(ICONS.includes(icon));
  for (const chain of SUPPORTED_CHAINS.keys()) assert.ok(NATIVE_ICONS.has(chain), "native logo of " + chain);
  assert.equal(NETWORK_ICONS.has(31337), false, "Anvil shows no Arbitrum logo");
});

// Seven swaps app.uniswap.org asked this wallet to make (2026-12-15), read by hand. The firmware's
// own decoder runs on the same calls and on hostile ones in BVCC_Quantum_Signer_HostTests.
test("Universal Router: the website's swaps, with what is sold and the least that arrives", async () => {
  const calls = JSON.parse(await readFile(new URL("../../BVCC_Quantum_Wallet_Account/tools/fixtures-uniswap.json", import.meta.url), "utf8")).slice(0, 7);
  const ETH = "0x" + "0".repeat(40), USDC = "0xaf88d065e77c8cc2239327c5edb3a432268e5831", WETH = "0x82af49447d8a07e3bd95bd0d56f35241523fbab1";
  const LINK = "0xf97f4df75117a78c1a5a0dbb814af92458539fb4", ARB = "0x912ce59144191c1204e64559fe8253a0e49e6548";
  const UNI = "0xfa7f8980b0f1e64a2062791cc3b0871572f1f7f0", PEPE = "0x25d887ce7a35172c62febfd67a1856f20faebb00";
  const router = UNIVERSAL_ROUTERS.get(42161), self = "0x00000000000000000000000000000000005e1f00";
  const expected = [
    [USDC, 500_000n, ETH, 355_079_872_542_456n], [USDC, 500_000n, LINK, 71_779_953_176_033_202n],
    [ETH, 200_000_000_000_000n, USDC, 270_472n], [ETH, 200_000_000_000_000n, LINK, 39_356_780_110_814_919n],
    [USDC, 500_000n, ARB, 5_154_628_496_977_383_938n], [USDC, 500_000n, UNI, 130_076_245_006_581_318n],
    [USDC, 500_000n, PEPE, 142_476_520_841_156_815_310_000n],
  ];
  calls.forEach((call, i) => {
    const s = decodeUniversalRouterSwap(hexToBytes(call.data), BigInt(call.value), { self, weth: WETH, router });
    assert.deepEqual([s.tokenIn, s.amountIn, s.tokenOut, s.amountOutMin], expected[i]);
    assert.deepEqual([s.exactOut, s.permit, s.appFeePpm], [false, false, 0n]);
    // For any other caller the money would go to someone else: refused.
    assert.throws(() => decodeUniversalRouterSwap(hexToBytes(call.data), BigInt(call.value), { self: ARB, weth: WETH, router }), /another address/);
  });
});
