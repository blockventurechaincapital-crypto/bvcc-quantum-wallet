import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";
import {
  ENTRY_POINT_V09, QUANTUM_FACTORY, QUANTUM_LOGIC, bytesToHex, cloneAddress, encodeExecuteBatch, hexToBytes,
  packUints, publicKeyHash, reviewScreens, reviewUserOpRequest,
} from "../public/eth.js";
import { decodePositionCall, formatSignificant, formatSqrtPrice, sqrtPriceAtTick, usableTicks } from "../public/positions.js";

const PLACEHOLDER = "00000000000000000000000000000000005e1f00";
const ATTACKER = "000000000000000000000000" + "ab".repeat(20);
const MSG_SENDER_WORD = "0".repeat(63) + "1";
const PM = "0xd88f38f930b7952f2db2432cb002e7abbf3dd869";
const key = new Uint8Array(1952).fill(7);
const self = cloneAddress(QUANTUM_FACTORY, QUANTUM_LOGIC, publicKeyHash(key)).slice(2).toLowerCase();
const { calls } = JSON.parse(await readFile(new URL("./fixtures/positions-uniswap.json", import.meta.url), "utf8"));
const [createEth, remove, createAave] = calls.map((c) => ({ value: BigInt(c.value), data: c.data.replaceAll(PLACEHOLDER, self) }));

function screens({ value, data }, target = PM) {
  const request = {
    kind: "BVCC-UOP-v1", chainId: 42161, entryPoint: ENTRY_POINT_V09, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
    nonce: "1", callData: bytesToHex(encodeExecuteBatch([{ target, value, data: hexToBytes(data) }])), validUntil: 1_800_003_600,
    preVerificationGas: "165000", accountGasLimits: bytesToHex(packUints(3_900_000n, 500_000n)), gasFees: bytesToHex(packUints(0n, 24_000_000n)),
  };
  return reviewScreens(reviewUserOpRequest(request, key));
}
const text = (s) => s.flatMap((x) => x.rows.map((r) => r.text));
// The last occurrence of `word` in the data replaced by `by`.
const replaceLast = (data, word, by) => { const i = data.lastIndexOf(word); assert.ok(i > 0); return data.slice(0, i) + by + data.slice(i + word.length); };

test("TickMath gives the contract's prices at the ends and the middle of the scale", () => {
  assert.equal(sqrtPriceAtTick(0), 1n << 96n);
  assert.equal(sqrtPriceAtTick(-887272), 4295128739n);
  assert.equal(sqrtPriceAtTick(887272), 1461446703485210103287273052203988822378723970342n);
  assert.deepEqual(usableTicks(10), [-887270, 887270]);
});

test("prices have 6 significant digits, rounded half up", () => {
  assert.equal(formatSqrtPrice(sqrtPriceAtTick(-203820), 18, 6), "1408.16");
  assert.equal(formatSqrtPrice(sqrtPriceAtTick(-196900), 18, 6), "2813");
  assert.equal(formatSignificant(1n, 3n), "0.333333");
  assert.equal(formatSignificant(2n * 10n ** 20n, 3n), "6.66667e+19");
  assert.equal(formatSignificant(1n, 10n ** 9n), "1e-9");
  assert.equal(formatSignificant(9999995n, 10n ** 7n), "1");
});

test("a new v4 position as app.uniswap.org asks for it", () => {
  const s = screens(createEth);
  assert.match(s[0].title, /NEW POSITION/);
  const t = text(s);
  for (const row of ["Pool: ETH / USDC", "Fee: 0.05%, tick spacing 10", "Hooks: none", "Price range, USDC per ETH:", "1408.16 to 2813",
    "Deposit at most:", "0.000049999999998033 ETH", "0 USDC", "ETH sent: 0.000049999999998033", "Unused ETH returned",
    "Position NFT to: this wallet", "Protocol fee: none"]) assert.ok(t.includes(row), row);
  assert.match(screens(createAave)[0].title, /NEW POSITION/);
});

test("removing liquidity pays this wallet at least the minimums, with the fee on the tokens received", () => {
  const t = text(screens(remove));
  for (const row of ["Position: #269543", "Pool: USDC / AAVE", "Liquidity removed: 22223965822", "Receive at least:", "0.013449 USDC",
    "0.000158513957688949 AAVE", "Recipient: this wallet", "Protocol fee: 0.15% of USDC and AAVE received"]) assert.ok(t.includes(row), row);
});

test("tokens, the NFT or the refund to another address are refused", () => {
  assert.throws(() => screens({ value: remove.value, data: replaceLast(remove.data, MSG_SENDER_WORD, ATTACKER) }));
  assert.throws(() => screens({ value: createEth.value, data: replaceLast(createEth.data, MSG_SENDER_WORD, ATTACKER) }));
  assert.throws(() => screens({ value: createAave.value, data: createAave.data.replace(self, ATTACKER.slice(24)) }));
});

test("ETH sent to a withdrawal, and the NFT's approve and transfer, are refused", () => {
  assert.throws(() => screens({ value: 1n, data: remove.data }));
  const approve = "0x095ea7b3" + ATTACKER + (269543n).toString(16).padStart(64, "0");
  assert.throws(() => screens({ value: 0n, data: approve }));
  assert.throws(() => decodePositionCall(hexToBytes(approve), 0n, { version: 4, self: "0x" + self, manager: PM, weth: "0x82af49447d8a07e3bd95bd0d56f35241523fbab1" }));
  const transfer = "0x42842e0e" + "0".repeat(24) + self + ATTACKER + (269543n).toString(16).padStart(64, "0");
  assert.throws(() => screens({ value: 0n, data: transfer }));
});
