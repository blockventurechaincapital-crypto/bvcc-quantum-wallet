// Requests for the firmware comparison (../BVCC_Quantum_Signer_HostTests/compare.sh): real Universal
// Router calls (fixtures-uniswap.json), real position manager calls (fixtures-positions.json: Arbitrum
// One calls of v4 PositionManager and v3 NonfungiblePositionManager, and the requests app.uniswap.org
// sent to a BVCC wallet), real Aave calls (fixtures-aave.json: Arbitrum One calls of the Pool and the
// WrappedTokenGateway, and the requests app.aave.com sent to a BVCC wallet), Aave calls on every
// network, Permit2 approvals and random mutations of all of them, each with the status and screens
// eth.js gives. Half of the accepted ones also carry a contact list made of addresses their screens show
// (and one other), so every address row is checked with and without "Contact: <name>".
// Writes <dir>/requests.txt and <dir>/expected.txt.
//   node tools/compare-firmware.mjs <dir> [seed] [mutations]
import { readFileSync, writeFileSync } from "node:fs";
import { AAVE_MARKETS } from "../../BVCC_Quantum_Wallet_Web/public/aave.js";
import {
  ENTRY_POINT_V09, KNOWN_TOKENS, PERMIT2_ADDRESS, POSITION_MANAGERS, QUANTUM_FACTORY, QUANTUM_LOGIC, UNIVERSAL_ROUTERS, bytesToHex, cloneAddress,
  encodeExecuteBatch, hexToBytes, packUints, packUopRequest, publicKeyHash, reviewScreens, reviewUserOpRequest, rowMark, setContacts,
  toChecksumAddress,
} from "./bvcc-eth.mjs";

const [dir, seedArg = "1", countArg = "20000"] = process.argv.slice(2);
if (!dir) throw new Error("Usage: node tools/compare-firmware.mjs <dir> [seed] [mutations]");
let seed = Number(seedArg) >>> 0;
const random = () => ((seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296);
const pick = (list) => list[Math.floor(random() * list.length)];
const word = (v) => (BigInt(v) % (1n << 256n)).toString(16).padStart(64, "0");

const key = new Uint8Array(1952).fill(7);
const keyHash = publicKeyHash(key);
const self = cloneAddress(QUANTUM_FACTORY, QUANTUM_LOGIC, keyHash).slice(2).toLowerCase();
const calls = JSON.parse(readFileSync(new URL("./fixtures-uniswap.json", import.meta.url), "utf8"))
  .map((c) => ({ chain: c.chain, to: UNIVERSAL_ROUTERS.get(c.chain), value: BigInt(c.value), data: c.data.replaceAll("00000000000000000000000000000000005e1f00", self) }));
const managerOf = (chain, version) => POSITION_MANAGERS.find((m) => m.version === version && m.chains.includes(chain)).address;
for (const c of JSON.parse(readFileSync(new URL("./fixtures-positions.json", import.meta.url), "utf8"))) {
  calls.push({ chain: c.chain, to: managerOf(c.chain, c.version), value: BigInt(c.value), data: c.data.replaceAll("00000000000000000000000000000000005e1f00", self) });
}
for (const c of JSON.parse(readFileSync(new URL("./fixtures-aave.json", import.meta.url), "utf8"))) {
  calls.push({ chain: c.chain, to: c.to, value: BigInt(c.value), data: c.data.replaceAll("00000000000000000000000000000000005e1f00", self) });
}
// Aave on every network: the Pool's standard calls, the gateway's (both of its forms), the debt token's
// allowance and the aToken's approval, for known and unknown tokens.
for (const m of AAVE_MARKETS) {
  const assets = [...KNOWN_TOKENS.filter((t) => t.chains.includes(m.chain)).slice(0, 6).map((t) => t.address), "0x00000000000000000000000000000000000000aa"];
  const amounts = [0n, 1n, 2_500_000n, 10n ** 18n, (1n << 256n) - 1n];
  const pool = m.pool.slice(2), me = "0x" + self;
  for (let i = 0; i < 12; i++) {
    const a = pick(assets), n = pick(amounts), r = pick([0n, 7n]);
    calls.push({ chain: m.chain, to: m.pool, value: 0n, data: pick([
      "0x617ba037" + word(a) + word(n) + word(me) + word(r), "0x69328dec" + word(a) + word(n) + word(me),
      "0xa415bcad" + word(a) + word(n) + word(2) + word(r) + word(me), "0x573ade81" + word(a) + word(n) + word(2) + word(me),
      "0x2dad97d4" + word(a) + word(n) + word(2), "0x5a3b74b9" + word(a) + word(pick([0n, 1n])), "0x28530a47" + word(pick([0n, 1n, 2n])),
      "0x02c205f0" + word(a) + word(n) + word(me) + word(r) + word(1_800_000_000n) + word(27) + word(5) + word(6),
      "0xee3e210b" + word(a) + word(n) + word(2) + word(me) + word(1_800_000_000n) + word(28) + word(5) + word(6)]) });
    const v = pick([1n, 10n ** 15n, 3n * 10n ** 17n]);
    calls.push(pick([{ chain: m.chain, to: m.gateway, value: v, data: "0x474cf53d" + word("0x" + pool) + word(me) + word(r) },
      { chain: m.chain, to: m.gateway, value: 0n, data: "0x80500d20" + word("0x" + pool) + word(n) + word(me) },
      { chain: m.chain, to: m.gateway, value: 0n, data: "0xe74f7b85" + word("0x" + pool) + word(n) + word(r) },
      { chain: m.chain, to: m.gateway, value: 0n, data: "0x66514c97" + word("0x" + pool) + word(n) + word(2) + word(r) },
      { chain: m.chain, to: m.gateway, value: v, data: "0xbcc3c255" + word("0x" + pool) + word(n) + word(me) },
      { chain: m.chain, to: m.gateway, value: v, data: "0x02c5fcf8" + word("0x" + pool) + word(n) + word(2) + word(me) },
      { chain: m.chain, to: m.debtToken, value: 0n, data: "0xc04a8a10" + word(pick([m.gateway, m.pool, "0xbeef"])) + word(n) },
      { chain: m.chain, to: m.aToken, value: 0n, data: "0x095ea7b3" + word(pick([m.gateway, "0xbeef"])) + word(n) }]));
  }
}
const tokens = [...KNOWN_TOKENS.filter((t) => t.chains.includes(42161)).slice(0, 40).map((t) => t.address), "0x00000000000000000000000000000000000000aa"];
for (let i = 0; i < 300; i++) {
  calls.push({ chain: 42161, to: PERMIT2_ADDRESS, value: 0n, data: "0x87517c45" + word(pick(tokens))
    + word(pick([UNIVERSAL_ROUTERS.get(42161), PERMIT2_ADDRESS, "0xbeef", "0x68b3465833fb72a70ecdf485e0e4c7bd8665fc45"]))
    + word(pick([0n, 1n, (1n << 160n) - 1n, 1n << 160n, BigInt(Math.floor(random() * 1e15))]))
    + word(pick([0n, 1n, 1_799_869_769n, (1n << 48n) - 1n, 1n << 48n, (1n << 35n) - 1n, 1n << 35n])) });
}
const values = [0n, 1n, 2n, 32n, 64n, 96n, 1n << 255n, (1n << 128n) - 1n, 1n << 128n, (1n << 160n) - 1n, (1n << 256n) - 1n];
function mutate(c) {
  let d = c.data.slice(10), value = c.value;
  const words = Math.floor(d.length / 64);
  for (let n = 1 + Math.floor(random() * 3); n > 0; n--) {
    const at = Math.floor(random() * words) * 64, current = d.slice(at, at + 64) || "0", r = random();
    let next;
    if (r < 0.25) { const b = Math.floor(random() * 32) * 2; next = current.slice(0, b) + Math.floor(random() * 256).toString(16).padStart(2, "0") + current.slice(b + 2); }
    else if (r < 0.4) next = word(pick(values));
    else if (r < 0.6) { const from = Math.floor(random() * words) * 64; next = d.slice(from, from + 64); }
    else if (r < 0.75) next = word(BigInt("0x" + current) + pick([1n, (1n << 256n) - 1n, 32n, (1n << 256n) - 32n, 1n << 64n]));
    else if (r < 0.85) next = word("0x" + self);
    else if (r < 0.93) { value = pick([0n, 1n, value * 2n, BigInt("0x" + current) % (1n << 200n)]); next = current; }
    else { d = random() < 0.5 ? d.slice(0, Math.max(0, d.length - 2 * Math.floor(random() * 80))) : d + "00".repeat(Math.floor(random() * 80)); continue; }
    d = d.slice(0, at) + next + d.slice(at + 64);
  }
  return { ...c, data: c.data.slice(0, 10) + d, value };
}
const all = [...calls];
for (let i = 0; i < Number(countArg); i++) all.push(mutate(pick(calls)));

const NAMES = ["Mi MetaMask", "Cold storage", "O'Neil (cold) #2", "ABCDEFGHIJ0123456789", "x.y-z_w&v+u/t", "a", "A B C"];
const NAME_BYTES = new TextEncoder();
// Firmware bvcc_contacts_encode: version 1 | count | count x (address 20 | nameLength | name).
const encodeContacts = (list) => bytesToHex(Uint8Array.from([1, list.length, ...list.flatMap(({ address, name }) =>
  [...hexToBytes(address), NAME_BYTES.encode(name).length, ...NAME_BYTES.encode(name)])])).slice(2);
// Some of the addresses a review shows, plus one it does not, each with a name.
function contactsFor(screens) {
  const shown = new Set();
  for (const s of screens) for (const r of s.rows) {
    if (/^0x[0-9a-fA-F]{40}$/.test(r.text) && toChecksumAddress(r.text) === r.text) shown.add(r.text.toLowerCase());
  }
  shown.delete("0x" + "0".repeat(40)); // the device never saves the zero address
  const list = [...shown].filter(() => random() < 0.8).concat("0x" + word(Math.floor(random() * 1e9) + 1).slice(24));
  // Some saved under an address that only looks like the shown one (same first and last two bytes),
  // so the shown address gets the lookalike warning instead of the name.
  const lookalike = (a) => a.slice(0, 6) + (a.slice(6, 8) === "00" ? "11" : "00") + a.slice(8);
  const saved = [...new Set(list)].map((a) => (random() < 0.3 ? lookalike(a) : a));
  return [...new Set(saved)].slice(0, 32).map((address, i) => ({ address, name: NAMES[i] ?? "Contact " + String(i + 1).padStart(2, "0") }));
}
const screensLine = (review) => "0" + reviewScreens(review).map((s) => "|" + s.title + s.rows.map((r) =>
  "~" + rowMark(r) + r.text + (r.icons ?? []).map((i) => " @" + i).join("")).join("")).join("");

const requests = [], expected = [];
for (const c of all) {
  for (const blind of [0, 1]) {
    let callData;
    try { callData = encodeExecuteBatch([{ target: c.to, value: c.value, data: hexToBytes(c.data) }]); } catch { continue; }
    if (callData.length > 8192) continue;
    const request = { kind: "BVCC-UOP-v1", chainId: c.chain, entryPoint: ENTRY_POINT_V09, factory: QUANTUM_FACTORY,
      implementation: QUANTUM_LOGIC, nonce: "3", callData: bytesToHex(callData), validUntil: 1_800_003_600, preVerificationGas: "165000",
      accountGasLimits: bytesToHex(packUints(3_900_000n, 500_000n)), gasFees: bytesToHex(packUints(0n, 24_000_000n)) };
    const line = `${bytesToHex(packUopRequest(request)).slice(2)} ${bytesToHex(keyHash).slice(2)} ${blind}`;
    try {
      const review = reviewUserOpRequest(request, key, { blind: blind === 1 });
      if (random() < 0.5) {
        requests.push(line + " -");
        expected.push(screensLine(review));
      } else {
        const contacts = contactsFor(reviewScreens(review));
        setContacts(contacts);
        requests.push(line + " " + encodeContacts(contacts));
        expected.push(screensLine(review));
        setContacts([]);
      }
    } catch (error) {
      if (error.status === undefined) throw error;
      requests.push(line + " -");
      expected.push(String(error.status));
    }
  }
}
writeFileSync(`${dir}/requests.txt`, requests.join("\n") + "\n");
writeFileSync(`${dir}/expected.txt`, expected.join("\n") + "\n");
console.log(`${requests.length} requests, ${expected.filter((e) => e[0] === "0").length} accepted, `
  + `${expected.filter((e) => e.includes("Contact: ")).length} with a contact shown`);
