import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";
import {
  ENTRY_POINT_V09, QUANTUM_FACTORY, QUANTUM_LOGIC, bytesToHex, cloneAddress, encodeExecuteBatch, hexToBytes,
  packUints, publicKeyHash, reviewScreens, reviewUserOpRequest,
} from "../public/eth.js";
import { AAVE_MARKETS, ARBITRUM_RESERVES, aaveRole, decodeAaveCall } from "../public/aave.js";

const PLACEHOLDER = "00000000000000000000000000000000005e1f00";
const ATTACKER = "ab".repeat(20);
const key = new Uint8Array(1952).fill(7);
const self = cloneAddress(QUANTUM_FACTORY, QUANTUM_LOGIC, publicKeyHash(key)).slice(2).toLowerCase();
const fixtures = JSON.parse(await readFile(new URL("./fixtures/aave-arbitrum.json", import.meta.url), "utf8"));
const mine = (c) => ({ ...c, value: BigInt(c.value), data: c.data.replaceAll(PLACEHOLDER, self) });
const [approveUsdc, depositEth] = fixtures.captured.map(mine);
const ARB = AAVE_MARKETS.find((m) => m.chain === 42161);
const USDC = "af88d065e77c8cc2239327c5edb3a432268e5831";
const w = (v) => BigInt(v).toString(16).padStart(64, "0");
const a = (hex) => w("0x" + hex);
const call = (selector, ...words) => "0x" + selector + words.join("");

function review({ to, value = 0n, data }, chainId = 42161) {
  const request = {
    kind: "BVCC-UOP-v1", chainId, entryPoint: ENTRY_POINT_V09, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
    nonce: "1", callData: bytesToHex(encodeExecuteBatch([{ target: to, value, data: hexToBytes(data) }])), validUntil: 1_800_003_600,
    preVerificationGas: "165000", accountGasLimits: bytesToHex(packUints(3_900_000n, 500_000n)), gasFees: bytesToHex(packUints(0n, 24_000_000n)),
  };
  return reviewUserOpRequest(request, key);
}
const screen = (c, chainId) => reviewScreens(review(c, chainId))[0];
const text = (s) => s.rows.map((r) => r.text).join("\n");
const refused = (c, chainId, why) => assert.throws(() => review(c, chainId), why);

test("the captured approval names the Aave Pool", () => {
  const s = screen(approveUsdc);
  assert.equal(s.title, "1/2 APPROVE USDC");
  assert.match(text(s), /Spender: Aave V3 Pool\n0x794a61358D6845594F94dc1DB02A252b5b4814aD\nAllowance: UNLIMITED/);
});

test("the captured ETH supply goes through the gateway, for this wallet", () => {
  const s = screen(depositEth);
  assert.equal(s.title, "1/2 AAVE SUPPLY");
  assert.equal(text(s), "Aave ETH gateway\n0x5283BEcEd7ADF6D003225C13896E536f2D4264FF\nSupply: 0.000005 ETH\nSupplied as WETH\nFor: this wallet\nProtocol fee: none");
});

test("every real call is read or refused, and what is read is this wallet's", () => {
  let read = 0;
  for (const c of fixtures.calls.map(mine)) {
    let s;
    try { s = screen(c); } catch (error) { assert.match(error.message, /^Aave: /); continue; }
    read++;
    assert.match(s.title, /AAVE (SUPPLY|WITHDRAW|BORROW|REPAY|COLLATERAL|E-MODE)$/);
    assert.match(text(s), /this wallet/);
  }
  assert.ok(read > 120, "most real calls are read: " + read);
});

test("the compact form names the reserve by its id and takes the largest amount as all", () => {
  const usdcId = ARBITRUM_RESERVES.indexOf("0x" + USDC);
  assert.equal(usdcId, 12);
  const all = w(((1n << 128n) - 1n) << 16n | 12n);
  assert.match(text(screen({ to: ARB.pool, data: call("8e19899e", all) })), /Withdraw: all your USDC\nRecipient: this wallet/);
  const repay = w((2n << 144n) | (5_000_000n << 16n) | 12n);
  assert.match(text(screen({ to: ARB.pool, data: call("563dd613", repay) })), /Repay: 5 USDC\nVariable-rate debt of: this wallet/);
  const off = w(12n);
  assert.match(text(screen({ to: ARB.pool, data: call("4d013f03", off) })), /Stop using USDC as collateral/);
  assert.match(text(screen({ to: ARB.pool, data: call("4d013f03", w((1n << 16n) | 12n)) })), /Use USDC as collateral/);
});

test("a withdrawal or a loan shows the account's fee on the token received", () => {
  assert.match(text(screen({ to: ARB.pool, data: call("69328dec", a(USDC), w(1_000_000n), a(self)) })), /Protocol fee: 0.15% of USDC received/);
  assert.match(text(screen({ to: ARB.pool, data: call("a415bcad", a(USDC), w(1_000_000n), w(2), w(0), a(self)) })), /Protocol fee: 0.15% of USDC received/);
  assert.match(text(screen({ to: ARB.gateway, data: call("e74f7b85", a(ARB.pool.slice(2)), w(10n ** 15n), w(0)) })), /Paid as ETH\nVariable rate\nOwed by: this wallet\nRecipient: this wallet/);
});

test("nothing for another address, at another rate or in another shape", () => {
  refused({ to: ARB.pool, data: call("617ba037", a(USDC), w(1), a(ATTACKER), w(0)) }, 42161, /for another address/);
  refused({ to: ARB.pool, data: call("69328dec", a(USDC), w(1), a(ATTACKER)) }, 42161, /for another address/);
  refused({ to: ARB.pool, data: call("a415bcad", a(USDC), w(1), w(2), w(0), a(ATTACKER)) }, 42161, /for another address/);
  refused({ to: ARB.pool, data: call("a415bcad", a(USDC), w(1), w(1), w(0), a(self)) }, 42161, /variable rate/);
  refused({ to: ARB.pool, data: call("573ade81", a(USDC), w(1), w(2), a(ATTACKER)) }, 42161, /for another address/);
  refused({ to: ARB.pool, data: call("617ba037", a(USDC), w(1), a(self), w(1n << 16n)) }, 42161, /out of range/);
  refused({ to: ARB.pool, data: call("617ba037", a(USDC), w(1), a(self), w(0)) + "00" }, 42161, /unexpected length/);
  refused({ to: ARB.pool, value: 1n, data: call("617ba037", a(USDC), w(1), a(self), w(0)) }, 42161, /coin sent/);
  refused({ to: ARB.pool, data: call("5a3b74b9", a(USDC), w(2)) }, 42161, /out of range/);
  refused({ to: ARB.pool, data: call("ac9650d8", w(32), w(0)) }, 42161, /unknown function/);
  // compact: unused bits, unknown ids, the stable rate, another network
  refused({ to: ARB.pool, data: call("8e19899e", w((1n << 144n) | 12n)) }, 42161, /unused bits/);
  refused({ to: ARB.pool, data: call("8e19899e", w(21n)) }, 42161, /unknown reserve id/);
  refused({ to: ARB.pool, data: call("d5eed868", w((1n << 144n) | (5n << 16n) | 12n)) }, 42161, /variable rate/);
  refused({ to: ARB.pool, data: call("4d013f03", w(1n << 17n | 12n)) }, 42161, /unused bits/);
  const base = AAVE_MARKETS.find((m) => m.chain === 8453);
  refused({ to: base.pool, data: call("8e19899e", w((5n << 16n) | 4n)) }, 8453, /unknown function/);
});

test("the gateway acts only on its own Pool and for this wallet", () => {
  const pool = a(ARB.pool.slice(2));
  refused({ to: ARB.gateway, value: 5n, data: call("474cf53d", a(ATTACKER), a(self), w(0)) }, 42161, /another pool/);
  refused({ to: ARB.gateway, value: 5n, data: call("474cf53d", pool, a(ATTACKER), w(0)) }, 42161, /for another address/);
  refused({ to: ARB.gateway, value: 0n, data: call("474cf53d", pool, a(self), w(0)) }, 42161, /nothing supplied/);
  refused({ to: ARB.gateway, data: call("80500d20", pool, w(1), a(ATTACKER)) }, 42161, /for another address/);
  refused({ to: ARB.gateway, value: 1n, data: call("80500d20", pool, w(1), a(self)) }, 42161, /coin sent/);
  refused({ to: ARB.gateway, value: 9n, data: call("bcc3c255", pool, w(5), a(ATTACKER)) }, 42161, /for another address/);
  const s = text(screen({ to: ARB.gateway, value: 9n * 10n ** 15n, data: call("bcc3c255", pool, w((1n << 256n) - 1n), a(self)) }));
  assert.match(s, /Repay: all your ETH debt\nETH sent: 0.009\nUnused ETH returned\nVariable-rate debt of: this wallet/);
  assert.match(text(screen({ to: ARB.gateway, data: call("80500d20", pool, w(3n * 10n ** 16n), a(self)) })), /Withdraw: 0.03 ETH\nPaid as ETH\nRecipient: this wallet/);
});

test("Arbitrum Sepolia's older gateway takes the variable rate as an argument", () => {
  const sep = AAVE_MARKETS.find((m) => m.chain === 421614);
  const pool = a(sep.pool.slice(2));
  assert.match(text(screen({ to: sep.gateway, data: call("66514c97", pool, w(10n ** 15n), w(2), w(0)) }, 421614)), /Borrow: 0.001 ETH/);
  refused({ to: sep.gateway, data: call("66514c97", pool, w(10n ** 15n), w(1), w(0)) }, 421614, /variable rate/);
  assert.match(text(screen({ to: sep.gateway, value: 10n ** 15n, data: call("02c5fcf8", pool, w(10n ** 15n), w(2), a(self)) }, 421614)), /Repay: 0.001 ETH/);
});

test("borrowing in the wallet's name: the gateway is named, anyone else is flagged", () => {
  const ok = screen({ to: ARB.debtToken, data: call("c04a8a10", a(ARB.gateway.slice(2)), w(10n ** 16n)) });
  assert.equal(ok.title, "1/2 ALLOW BORROWING");
  assert.equal(text(ok), "Aave debt token: variableDebtArbWETH\n0x0c84331e39d6658Cd6e6b9ba04736cC4c4734351\nMay borrow in your name: Aave ETH gateway\n0x5283BEcEd7ADF6D003225C13896E536f2D4264FF\nAllowance: 0.01 WETH\nThe debt would be this wallet's\nProtocol fee: none");
  const bad = screen({ to: ARB.debtToken, data: call("c04a8a10", a(ATTACKER), w((1n << 256n) - 1n)) });
  assert.ok(bad.rows.some((r) => r.warn && r.text === "Allowance: UNLIMITED"));
  assert.ok(bad.rows.some((r) => r.warn && r.text.toLowerCase() === "0x" + ATTACKER));
  assert.equal(screen({ to: ARB.debtToken, data: call("c04a8a10", a(ARB.gateway.slice(2)), w(0)) }).title, "1/2 REVOKE BORROWING");
  refused({ to: ARB.debtToken, data: call("095ea7b3", a(ATTACKER), w(1)) }, 42161, /unknown function/);
});

test("the aToken the gateway withdraws is named in its approval", () => {
  const s = screen({ to: ARB.aToken, data: call("095ea7b3", a(ARB.gateway.slice(2)), w((1n << 256n) - 1n)) });
  assert.equal(s.title, "1/2 APPROVE aArbWETH");
  assert.match(text(s), /Spender: Aave ETH gateway/);
});

test("other networks read the standard form with their own coin", () => {
  const bnb = AAVE_MARKETS.find((m) => m.chain === 56);
  const s = text(screen({ to: bnb.gateway, value: 10n ** 16n, data: call("474cf53d", a(bnb.pool.slice(2)), a(self), w(0)) }, 56));
  assert.match(s, /Aave BNB gateway\n.*\nSupply: 0.01 BNB\nSupplied as WBNB/);
  const eth = AAVE_MARKETS.find((m) => m.chain === 1);
  assert.match(text(screen({ to: eth.pool, data: call("617ba037", a("a0b86991c6218b36c1d19d4a2e9eb0ce3606eb48"), w(2_000_000n), a(self), w(0)) }, 1)), /Supply: 2 USDC/);
  assert.equal(aaveRole(1, ARB.pool), null);
  assert.equal(aaveRole(137, ARB.pool), "pool"); // the same Pool address on Polygon
});

test("an unknown reserve is shown in raw units with its address", () => {
  const s = screen({ to: ARB.pool, data: call("617ba037", a(ATTACKER), w(777), a(self), w(0)) });
  assert.ok(s.rows.some((r) => r.warn && r.text === "Supply: 777 units of unknown token"));
  assert.ok(s.rows.some((r) => r.warn && r.text.toLowerCase() === "0x" + ATTACKER));
});

test("the decoder refuses what is not an Aave contract", () => {
  assert.throws(() => decodeAaveCall(hexToBytes("0x617ba037"), 0n, { chainId: 10, role: "pool", self: "0x" + self }), /not an Aave contract/);
});
