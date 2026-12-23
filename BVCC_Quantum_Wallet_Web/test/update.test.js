import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import test from "node:test";
import { WIRE_PREFIX, firmwareCompatible, parseInfo } from "../public/protocol.js";
import { BAUD_RATE, WalletSerial } from "../public/serial.js";
import {
  PROGRAMS, SIGNING_KEYS, UPDATE_CHUNK, boardProgram, compareVersions, inspectFirmware, parseVersion, signingKey, toBase64, updateRows,
} from "../public/update.js";

const encode = (text) => new TextEncoder().encode(text);
const decode = (bytes) => new TextDecoder().decode(bytes);
const sha = (bytes) => createHash("sha256").update(bytes).digest("hex");

// A signed firmware file as BVCC_Quantum_Signer_IDF and espsecure make it: an ESP-IDF image padded to 64 KB
// (header, first segment header, app description) and one signature sector with one RSA block.
function signedImage({ chip = 9, version = "1.4.1", project = "BVCC_Quantum_Signer", size = 65536 * 3, blocks = 1 } = {}) {
  const bytes = new Uint8Array(size + 4096).fill(0xff);
  for (let i = 0; i < size; i++) bytes[i] = (i * 7 + 3) & 255;
  bytes[0] = 0xe9;
  bytes[12] = chip & 255; bytes[13] = chip >> 8;
  const view = new DataView(bytes.buffer);
  view.setUint32(32, 0xabcd5432, true);
  bytes.fill(0, 48, 48 + 64);
  bytes.set(encode(version), 48);
  bytes.set(encode(project), 80);
  for (let b = 0; b < blocks; b++) {
    const at = size + b * 1216;
    bytes[at] = 0xe7; bytes[at + 1] = 0x02;
    for (let i = 36; i < 812; i++) bytes[at + i] = (i * 13 + b) & 255;
  }
  return bytes;
}

test("reads a signed firmware file: board, program, version, SHA-256 and signing keys", async () => {
  const bytes = signedImage();
  const image = await inspectFirmware(bytes);
  const key = sha(bytes.subarray(65536 * 3 + 36, 65536 * 3 + 812));
  assert.deepEqual(image, {
    chip: 9, board: "ESP32-S3", project: "BVCC_Quantum_Signer", version: "1.4.1", size: bytes.length, sha256: sha(bytes), keys: [key],
  });
  assert.equal((await inspectFirmware(signedImage({ chip: 0, blocks: 3 }))).keys.length, 3);
  assert.equal((await inspectFirmware(signedImage({ chip: 0 }))).board, "ESP32");
});

test("refuses files that are not signed firmware images", async () => {
  await assert.rejects(inspectFirmware(new Uint8Array(4096)), /size/);
  await assert.rejects(inspectFirmware(signedImage().subarray(0, 65536 * 3 + 4095)), /size/);
  const notImage = signedImage(); notImage[0] = 0;
  await assert.rejects(inspectFirmware(notImage), /ESP32 firmware/);
  const noDesc = signedImage(); noDesc[32] = 0;
  await assert.rejects(inspectFirmware(noDesc), /ESP-IDF application/);
  await assert.rejects(inspectFirmware(signedImage({ blocks: 0 })), /no signature/);
  await assert.rejects(inspectFirmware("not bytes"), /Not a file/);
});

test("versions compare as numbers, strictly as the firmware parses them", () => {
  assert.deepEqual(parseVersion("1.4.0"), [1, 4, 0]);
  for (const bad of ["1.4", "01.4.0", "1.4.0 ", "65536.0.0", "1.4.x", ""]) assert.equal(parseVersion(bad), null);
  assert.ok(compareVersions("1.4.1", "1.4.0") > 0);
  assert.ok(compareVersions("1.10.0", "1.9.9") > 0);
  assert.equal(compareVersions("1.4.0", "1.4.0"), 0);
});

test("the console and the dashboard sign with any 1.4.x firmware", () => {
  for (const v of ["1.4.0", "1.4.1", "1.4.12"]) assert.equal(firmwareCompatible(v), true);
  for (const v of ["1.3.6", "1.5.0", "2.4.0", "1.4", "1.40.0", "", undefined]) assert.equal(firmwareCompatible(v), false);
});

test("UPDATE FIRMWARE rows: the test key in orange, an unlisted key in orange", () => {
  const test = SIGNING_KEYS[0].digest;
  assert.equal(signingKey(test).test, true);
  const rows = updateRows({ version: "1.4.1", running: "1.4.0", size: 724992, sha256: "ab".repeat(32), key: test });
  assert.deepEqual(rows.map((r) => r.text), [
    "Install: v1.4.1", "Running now: v1.4.0", "Size: 724,992 bytes", "SHA-256 of the file:", "ab".repeat(16), "ab".repeat(16),
    "Signed by: BVCC TEST KEY, tests only", "Key: c31cd8fccb9e7d68...aad8dd3bdf9e3e96",
    "Your PIN next. If the new version does not", "start, v1.4.0 returns by itself.",
  ]);
  assert.deepEqual(rows.map((r) => r.warn), [false, false, false, false, false, false, true, false, false, false]);
  const other = updateRows({ version: "1.4.1", running: "1.4.0", size: 1, sha256: "00".repeat(32), key: "11".repeat(32) });
  assert.equal(other[6].text, "Signed by: a key BVCC does not list");
  assert.equal(other[6].warn, true);
  assert.throws(() => updateRows({ version: "1.4", running: "1.4.0", size: 1, sha256: "00".repeat(32), key: test }));
});

test("base64 as the firmware decodes it", () => {
  for (const n of [1, 2, 3, 4, 5, 4095, 4096, 70000]) {
    const b = Uint8Array.from({ length: n }, (_, i) => (i * 31 + n) & 255);
    assert.equal(toBase64(b), Buffer.from(b).toString("base64"));
  }
});

test("INFO reports whether the wallet installs updates and a version on trial", () => {
  assert.deepEqual(parseInfo("INFO 1.4.0 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=1"),
    { version: "1.4.0", state: "READY", legacy: false, blind: false, blindTyped: false, update: "1" });
  assert.equal(parseInfo("INFO 1.4.1 ML-DSA-65 PIN_REQUIRED DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=TRIAL").update, "TRIAL");
  assert.equal(parseInfo("INFO 1.4.0 ML-DSA-65 UPDATING DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=1").state, "UPDATING");
  assert.equal(parseInfo("INFO 1.3.6 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0").update, undefined);
  assert.equal(parseInfo("INFO 1.4.0 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=2"), null);
  assert.equal(parseInfo("INFO 1.4.4 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=1 SECURITY=DEVELOPMENT").security, "DEVELOPMENT");
  assert.equal(parseInfo("INFO 1.4.4 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=1 SECURITY=REHEARSAL").security, "REHEARSAL");
  assert.equal(parseInfo("INFO 1.4.4 ML-DSA-65 READY DICE=100 BLIND=0 BLIND_TYPED=0 UPDATE=1 SECURITY=MAYBE"), null);
});

class FakePort extends EventTarget {
  commands = [];
  async open(options) {
    assert.equal(options.baudRate, BAUD_RATE);
    this.readable = new ReadableStream({ start: (controller) => { this.incoming = controller; } });
    this.writable = new WritableStream({
      write: (chunk) => {
        const command = decode(chunk).slice(0, -1);
        if (this.nextWrite) { this.nextWrite(command); this.nextWrite = null; } else this.commands.push(command);
      },
    });
  }
  async close() {}
  async takeCommand() {
    if (this.commands.length) return this.commands.shift();
    return new Promise((resolve) => { this.nextWrite = resolve; });
  }
  line(text) { this.incoming.enqueue(encode(text + "\r\n")); }
}

async function start(t) {
  const port = new FakePort();
  const wallet = new WalletSerial(port, { log: () => {} });
  await wallet.open();
  t.after(() => wallet.close());
  return { port, wallet };
}

async function take(port) {
  const line = await port.takeCommand();
  assert.ok(line.startsWith(WIRE_PREFIX));
  const tag = line.slice(0, WIRE_PREFIX.length + 32);
  return { tag, command: line.slice(tag.length + 1) };
}

test("sends a firmware file in order, 4096 bytes a line, then waits for HOLD INSTALL and the PIN", async (t) => {
  const { port, wallet } = await start(t);
  const bytes = signedImage({ size: 65536 });
  const image = await inspectFirmware(bytes);
  const progress = [];
  const done = wallet.updateFirmware(bytes, image, (...event) => progress.push(event));
  let { tag, command } = await take(port);
  assert.equal(command, "UPDATE_BEGIN " + bytes.length);
  port.line(tag + " UPDATE_READY 0");
  const received = new Uint8Array(bytes.length);
  for (let offset = 0; offset < bytes.length; offset += UPDATE_CHUNK) {
    ({ tag, command } = await take(port));
    const m = /^UPDATE_DATA ([0-9]+) ([A-Za-z0-9+/=]+)$/.exec(command);
    assert.ok(m, command.slice(0, 40));
    assert.equal(Number(m[1]), offset);
    const chunk = Buffer.from(m[2], "base64");
    assert.equal(chunk.length, Math.min(UPDATE_CHUNK, bytes.length - offset));
    received.set(chunk, offset);
    port.line(tag + " UPDATE_OK " + (offset + chunk.length));
  }
  assert.deepEqual(received, bytes);
  ({ tag, command } = await take(port));
  assert.equal(command, "UPDATE_END " + image.sha256);
  port.line(tag + " PENDING");
  port.line(tag + " HOLD_REQUIRED");
  port.line(tag + " UPDATE_INSTALLED 1.4.1");
  assert.deepEqual(await done, { version: "1.4.1" });
  assert.deepEqual(progress.at(-1), ["HOLD_REQUIRED"]);
  assert.deepEqual(progress.filter((e) => e[0] === "SENDING").at(-1), ["SENDING", bytes.length, bytes.length]);
});

test("a refused update reports the wallet's reason, and a failed transfer is aborted", async (t) => {
  const { port, wallet } = await start(t);
  const bytes = signedImage({ size: 65536 });
  const image = await inspectFirmware(bytes);
  let done = wallet.updateFirmware(bytes, image);
  let { tag } = await take(port);
  port.line(tag + " ERROR UPDATE_UNSUPPORTED");
  await assert.rejects(done, { code: "UPDATE_UNSUPPORTED" });

  done = wallet.updateFirmware(bytes, image);
  ({ tag } = await take(port));
  port.line(tag + " UPDATE_READY 0");
  ({ tag } = await take(port));
  port.line(tag + " ERROR UPDATE_WRITE");
  const abort = await take(port);
  assert.equal(abort.command, "UPDATE_ABORT");
  port.line(abort.tag + " UPDATE_ABORTED");
  await assert.rejects(done, { code: "UPDATE_WRITE" });

  done = wallet.updateFirmware(bytes, image);
  ({ tag } = await take(port));
  port.line(tag + " UPDATE_READY 0");
  for (let offset = 0; offset < bytes.length; offset += UPDATE_CHUNK) {
    const step = await take(port);
    port.line(step.tag + " UPDATE_OK " + (offset + UPDATE_CHUNK));
  }
  ({ tag } = await take(port));
  port.line(tag + " ERROR UPDATE_SIGNATURE");
  await assert.rejects(done, { code: "UPDATE_SIGNATURE" });

  // A wrong offset in the reply is a protocol error, not progress.
  done = wallet.updateFirmware(bytes, image);
  ({ tag } = await take(port));
  port.line(tag + " UPDATE_READY 0");
  ({ tag } = await take(port));
  port.line(tag + " UPDATE_OK 8192");
  const abort2 = await take(port);
  assert.equal(abort2.command, "UPDATE_ABORT");
  port.line(abort2.tag + " UPDATE_ABORTED");
  await assert.rejects(done, { code: "PROTOCOL" });
});

test("a secured board and an open one run different programs since 1.4.7", () => {
  assert.notEqual(PROGRAMS.secure, PROGRAMS.open);
  for (const v of ["1.4.5", "1.4.6", "1.4.7", "1.5.0"]) assert.equal(boardProgram(true, v), "BVCC_Quantum_Signer");
  for (const v of ["1.4.0", "1.4.6"]) assert.equal(boardProgram(false, v), "BVCC_Quantum_Signer");
  for (const v of ["1.4.7", "1.4.10", "2.0.0"]) assert.equal(boardProgram(false, v), "BVCC_Quantum_Signer_Open");
  for (const name of Object.values(PROGRAMS)) assert.ok(name.length < 32); // esp_app_desc_t.project_name
});
