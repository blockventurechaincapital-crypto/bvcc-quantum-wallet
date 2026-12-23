// Writes ../BVCC_Quantum_Signer_HostTests/vectors.h: expected outputs of the firmware's
// src/bvcc_eth.c and bvcc_router.c (firmware 1.1), computed with tools/bvcc-eth.mjs (itself checked
// against the contracts and EntryPoint v0.9 by `forge test`), including the exact
// text of every review screen the device draws, the logos beside its rows and the
// token table they come from.
//
// Usage: node tools/gen-firmware-vectors.mjs [output]
import { createHash } from "node:crypto";
import { readFile, writeFile } from "node:fs/promises";
import { AAVE_MARKETS } from "../../BVCC_Quantum_Wallet_Web/public/aave.js";
import {
  ENTRY_POINT_V09, QUANTUM_FACTORY, ICONS, KNOWN_TOKENS, QUANTUM_LOGIC, NATIVE_ICONS, NATIVE_SYMBOLS, NETWORK_ICONS, ReviewError, SUPPORTED_CHAINS, TYPED_KIND, UOP_STATUS, bindingDigest, bindingRows, bytesToHex,
  cloneAddress, concatBytes, encodeExecuteBatch, encodeExecuteSingle, formatUnits, formatUtc, hexToBytes, keccak256,
  messageScreens, packMessageRequest, packTypedRequest, packUints, packUopRequest, publicKeyHash, reviewMessageRequest,
  PERMIT2_ADDRESS, UNIVERSAL_ROUTERS, contactNameOk, contactRows, contactsScreens, rowMark, setContacts, reviewScreens, reviewTypedRequest, reviewUserOpRequest, screensText, toChecksumAddress, typedScreens, word,
} from "./bvcc-eth.mjs";

const output = process.argv[2] ?? new URL("../../BVCC_Quantum_Signer_HostTests/vectors.h", import.meta.url);
const readJson = async (path) => JSON.parse(await readFile(new URL(path, import.meta.url), "utf8"));
const fixture = await readJson("../test/fixtures/synthetic-v0.7.json");
const hardware = await readJson("../test/fixtures/hardware-v0.7.json");
// Calls to the Universal Router as people and app.uniswap.org made them, one per shape, with the
// caller replaced by PLACEHOLDER.
const uniswapCalls = await readJson("./fixtures-uniswap.json");
const aaveCalls = await readJson("./fixtures-aave.json");
const PLACEHOLDER = "00000000000000000000000000000000005e1f00";
const pkA = hexToBytes(fixture.keyA.publicKey);
const pkB = hexToBytes(fixture.keyB.publicKey);
const pkDevice = hexToBytes(hardware.publicKey);
const hex = (bytes) => bytesToHex(bytes).slice(2);
const cstr = (s) => JSON.stringify(s);
const sha256 = (bytes) => new Uint8Array(createHash("sha256").update(bytes).digest());
const lines = [];

// The pairs the firmware pins: BVCC Quantum Wallet 1.0 (CREATE2, the same on every chain) and
// the Foundry test pair 0x…b0cc0003 / 0x…b0cc0004 (Anvil only, never in a binding).
const V1 = { factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC };
const TEST = { factory: fixture.factory, implementation: fixture.implementation };
const USDC = "0x75faf114eafb1BDbe2F0316DF893fd58CE46AA4d";
const WETH = "0x980B62Da83eFf3D4576C647993b0c1D7faf17c73";
const ROUTER = "0x101F443B4d1b059569D643917553c771E1b9663E";
const OTHER = "0x000000000000000000000000000000000000beef";
const MAX = (1n << 256n) - 1n;
if (cloneAddress(TEST.factory, TEST.implementation, publicKeyHash(pkA)) !== fixture.keyA.wallet) {
  throw new Error("fixture keyA.wallet does not match the clone derivation");
}

// Keccak-256 over deterministic inputs around the 136-byte rate.
const pattern = (n) => Uint8Array.from({ length: n }, (_, i) => (i * 7 + 3) & 255);
lines.push("static const keccak_vector KECCAK_VECTORS[] = {");
for (const n of [0, 1, 3, 31, 32, 135, 136, 137, 271, 272, 273, 1000, 1228]) {
  lines.push(`  {${n}u, ${cstr(hex(keccak256(pattern(n))))}},`);
}
lines.push("};", "");

// EIP-55 checksums.
const addresses = [
  "0x5aaeb6053f3e94c9b9a09f33669435e7ef1beaed", "0xfb6916095ca1df60bb79ce92ce3ea74c37c5d359",
  "0xdbf03b407c01e7cd3cbea99509d93f8dddc8c6fb", "0xd1220a0cf47c7b9be7a2e6ba89f429762e7b9adb",
  fixture.keyA.wallet.toLowerCase(), ENTRY_POINT_V09, "0x000000000000000000000000000000000000cafe",
];
lines.push("static const checksum_vector CHECKSUM_VECTORS[] = {");
for (const a of addresses) lines.push(`  {${cstr(a.slice(2))}, ${cstr(toChecksumAddress(a))}},`);
lines.push("};", "");

// CREATE2 clone addresses, binding digests and binding screens.
const deployments = [
  TEST, V1,
  { factory: TEST.factory, implementation: V1.implementation }, // not a pinned pair
  { factory: V1.factory, implementation: TEST.implementation }, // not a pinned pair
];
const rowsText = (rows) => rows.map((r) => rowMark(r) + r.text + "\n").join("");
// The binding screen, or "" where the device refuses to bind: the test pair, never in a binding,
// and pairs it does not pin.
function bindText(wallet, d, fingerprint) {
  try {
    return rowsText(bindingRows(wallet, d.factory, d.implementation, bytesToHex(fingerprint)));
  } catch (error) {
    if (error instanceof ReviewError && error.status === UOP_STATUS.IMPLEMENTATION) return "";
    throw error;
  }
}
lines.push("static const clone_vector CLONE_VECTORS[] = {");
for (const d of deployments) {
  for (const pk of [pkA, pkB, pkDevice]) {
    const keyHash = publicKeyHash(pk);
    const wallet = cloneAddress(d.factory, d.implementation, keyHash);
    const fingerprint = sha256(pk);
    lines.push(`  {${cstr(d.factory.slice(2).toLowerCase())}, ${cstr(d.implementation.slice(2).toLowerCase())}, `
      + `${cstr(hex(keyHash))}, ${cstr(wallet.slice(2).toLowerCase())}, ${cstr(hex(bindingDigest(wallet, keyHash)))}, `
      + `${cstr(hex(fingerprint))}, ${cstr(bindText(wallet, d, fingerprint))}},`);
  }
}
lines.push("};", "");

// UserOperation requests: accepted and rejected ones.
const base = {
  kind: "BVCC-UOP-v1", chainId: 31337, entryPoint: ENTRY_POINT_V09,
  factory: fixture.factory, implementation: fixture.implementation,
  nonce: "0", callData: fixture.userOp.callData, accountGasLimits: fixture.userOp.accountGasLimits,
  preVerificationGas: String(fixture.userOp.preVerificationGas), gasFees: fixture.userOp.gasFees,
  validUntil: fixture.userOp.validUntil,
};
const sepolia = {
  ...base, chainId: 421614, ...V1, nonce: "4",
  accountGasLimits: bytesToHex(packUints(3_900_000n, 1_200_000n)), preVerificationGas: "120000",
  gasFees: bytesToHex(packUints(1_000_000n, 41_000_000n)), validUntil: 1800003600,
};
const self = cloneAddress(V1.factory, V1.implementation, publicKeyHash(pkA));
const transfer = (to, amount) => concatBytes(hexToBytes("0xa9059cbb"), word(BigInt(to)), word(amount));
const approve = (spender, amount) => concatBytes(hexToBytes("0x095ea7b3"), word(BigInt(spender)), word(amount));
const swap = ({ tokenIn = USDC, tokenOut = WETH, fee = 3000n, recipient = self, amountIn = 10_000_000n,
  amountOutMin = 3_100_000_000_000_000n, limit = 0n } = {}) => concatBytes(hexToBytes("0x04e45aaf"),
  word(BigInt(tokenIn)), word(BigInt(tokenOut)), word(fee), word(BigInt(recipient)), word(amountIn),
  word(amountOutMin), word(limit));
const batch = (...calls) => bytesToHex(encodeExecuteBatch(calls));
const native = (target, value) => ({ target, value, data: new Uint8Array() });
const longData = Uint8Array.from({ length: 650 }, (_, i) => (i * 13 + 1) & 255);
// Mainnets: the 1.0 logic at its CREATE2 address, the same on every chain.
const mainnet = (chainId, extra = {}) => ({ ...sepolia, chainId, ...extra });
const M = {
  ETH_USDC: "0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eB48", ETH_WETH: "0xC02aaA39b223FE8D0A0e5C4F27eAD9083C756Cc2",
  ARB_USDC: "0xaf88d065e77c8cC2239327C5EDb3A432268e5831", ARB_ARB: "0x912CE59144191C1204E64559FE8253a0e49E6548",
  BASE_USDC: "0x833589fCD6eDb6E08f4c7C32D4f71b54bdA02913", BSC_WBNB: "0xbb4CdB9CBd36B01bD1cBaEBF2De08d9173bc095c",
  BSC_USDT: "0x55d398326f99059fF775485246999027B3197955", POL_WPOL: "0x0d500B1d8E8eF31E21C99d1Db9A6444d3ADf1270",
  POL_USDC: "0x3c499c542cEF5E3811e1192ce70d8cC03d5c3359", POL_WETH: "0x7ceB23fD6bC0adD59E62ac25578270cFf1b9f619",
  ROUTER02: "0x68b3465833fb72A70ecDF485E0e4C7bD8665Fc45", BASE_ROUTER: "0x2626664c2603336E57B271c5C0b26F421741e481",
  BSC_ROUTER: "0xB971eF87ede563556b2ED4b1C0b0019111Dd85d2",
};
// Names of tokens.js, which has no logos.
const L = {
  ARB_LINK: "0xf97f4df75117a78c1A5a0DBb814Af92458539FB4", ARB_UNI: "0xFa7F8980b0f1E64A2062791cc3b0871572f1F7f0",
  BASE_AERO: "0x940181a94A35A4569E4529A3CDfB74e38FD98631", ETH_SAI: "0x89d24A6b4CcB1B6fAA2625fE562bDD9a23260359",
  ARB_USDC_E: "0xFF970A61A04b1cA14834A43f5dE4533eBDDB5CC8", BASE_WSTETH: "0xc1CBa3fCea344f92D9239c08C0568f6F2F0ee452",
};
const polygonFees = { gasFees: bytesToHex(packUints(30_000_000_000n, 300_000_000_000n)) };

function mutateCallData(callData, fn) {
  const cd = hexToBytes(callData);
  fn(cd);
  return bytesToHex(cd);
}

const ok = UOP_STATUS.OK, CALL = UOP_STATUS.CALL;
const cases = [
  ["fixture operation", base, ok],
  ["native send 1 ETH", { ...sepolia, callData: batch(native(OTHER, 10n ** 18n)) }, ok],
  ["USDC transfer", { ...sepolia, callData: batch({ target: USDC, data: transfer(OTHER, 100_000_000n) }) }, ok],
  ["unknown token transfer", { ...sepolia, callData: batch({ target: "0x00000000000000000000000000000000000c0ffe", data: transfer(OTHER, 123456789n) }) }, ok],
  ["approve + swap (dashboard)", { ...sepolia, callData: batch({ target: USDC, data: approve(ROUTER, 10_000_000n) }, { target: ROUTER, data: swap() }) }, ok],
  ["unlimited approve", { ...sepolia, callData: batch({ target: WETH, data: approve(ROUTER, MAX) }) }, ok],
  ["revoke, unknown spender", { ...sepolia, callData: batch({ target: USDC, data: approve(OTHER, 0n) }) }, ok],
  ["swap paid in ETH", { ...sepolia, callData: batch({ target: ROUTER, value: 10n ** 16n, data: swap({ tokenIn: WETH, tokenOut: USDC, amountIn: 10n ** 16n, amountOutMin: 30_000_000n, fee: 500n }) }) }, ok],
  ["swap to another address", { ...sepolia, callData: batch({ target: ROUTER, data: swap({ recipient: OTHER }) }) }, ok],
  ["four calls", { ...sepolia, callData: batch(
    { target: USDC, data: transfer(OTHER, 1_000_000n) }, native(OTHER, 5n),
    { target: USDC, data: approve(ROUTER, 2_000_000n) }, native(self, 7n)) }, ok],
  ["approve + swap + send", { ...sepolia, callData: batch({ target: USDC, data: approve(ROUTER, 2_000_000n) },
    { target: ROUTER, data: swap({ amountIn: 2_000_000n, amountOutMin: 1n }) }, native(OTHER, 1n)) }, ok],
  ["maximum swap, two screens", { ...sepolia, callData: batch({ target: ROUTER, value: MAX, data: swap({ tokenIn: WETH, tokenOut: USDC, amountIn: MAX, amountOutMin: MAX }) }) }, ok],
  ["chain 10 (Optimism)", { ...base, chainId: 10 }, UOP_STATUS.CHAIN],
  // Logic and factory are pinned as a pair (security review 2026-12-09, finding 3).
  ["1.0 logic with the test factory", { ...sepolia, factory: TEST.factory }, UOP_STATUS.IMPLEMENTATION],
  ["1.0 logic with an unknown factory", { ...sepolia, factory: OTHER }, UOP_STATUS.IMPLEMENTATION],
  ["test logic on Ethereum", { ...base, chainId: 1 }, UOP_STATUS.IMPLEMENTATION],
  ["EntryPoint v0.8", { ...base, entryPoint: "0x4337084d9e255ff0702461cf8895ce9e3b5ff108" }, UOP_STATUS.ENTRY_POINT],
  ["unknown account logic", { ...sepolia, implementation: OTHER }, UOP_STATUS.IMPLEMENTATION],
  ["test logic on Arbitrum Sepolia", { ...base, chainId: 421614 }, UOP_STATUS.IMPLEMENTATION],
  ["validUntil 0", { ...base, validUntil: 0 }, UOP_STATUS.EXPIRY],
  ["nonce key 1", { ...base, nonce: (1n << 64n).toString() }, UOP_STATUS.NONCE],
  ["verificationGasLimit 2^64", { ...base, accountGasLimits: bytesToHex(packUints(1n << 64n, 100000n)) }, UOP_STATUS.GAS],
  ["callGasLimit 2^64", { ...base, accountGasLimits: bytesToHex(packUints(100000n, 1n << 64n)) }, UOP_STATUS.GAS],
  ["preVerificationGas 2^64", { ...base, preVerificationGas: (1n << 64n).toString() }, UOP_STATUS.GAS],
  ["other selector", { ...base, callData: mutateCallData(base.callData, (cd) => { cd[0] = 0x34; }) }, CALL],
  ["single-call mode 0x00", { ...base, callData: mutateCallData(base.callData, (cd) => { cd[4] = 0x00; }) }, CALL],
  ["two calls declared", { ...base, callData: mutateCallData(base.callData, (cd) => { cd[4 + 96 + 63] = 2; }) }, CALL],
  ["target above 160 bits", { ...base, callData: mutateCallData(base.callData, (cd) => { cd[4 + 96 + 96 + 11] = 1; }) }, CALL],
  ["data offset 0x40", { ...base, callData: mutateCallData(base.callData, (cd) => { cd[4 + 96 + 191] = 0x40; }) }, CALL],
  ["trailing word", { ...base, callData: bytesToHex(concatBytes(hexToBytes(base.callData), new Uint8Array(32))) }, CALL],
  ["non-zero data padding", { ...sepolia, callData: mutateCallData(batch({ target: USDC, data: transfer(OTHER, 1n) }), (cd) => { cd[cd.length - 1] = 9; }) }, CALL],
  ["second call offset", { ...sepolia, callData: mutateCallData(batch(native(OTHER, 1n), native(OTHER, 2n)), (cd) => { cd[4 + 96 + 64 + 32 + 31] += 32; }) }, CALL],
  ["no calls", { ...sepolia, callData: batch() }, CALL],
  ["five calls", { ...sepolia, callData: batch(...Array.from({ length: 5 }, (_, i) => native(OTHER, BigInt(i + 1)))) }, CALL],
  ["650 bytes of arbitrary data", { ...base, callData: bytesToHex(encodeExecuteSingle(fixture.keyB.wallet, 5n, longData)) }, CALL],
  ["empty call", { ...sepolia, callData: batch(native(OTHER, 0n)) }, CALL],
  ["three-byte data", { ...sepolia, callData: batch({ target: USDC, data: new Uint8Array([0xa9, 0x05, 0x9c]) }) }, CALL],
  ["transfer with ETH", { ...sepolia, callData: batch({ target: USDC, value: 1n, data: transfer(OTHER, 1n) }) }, CALL],
  ["transfer with extra data", { ...sepolia, callData: batch({ target: USDC, data: concatBytes(transfer(OTHER, 1n), new Uint8Array(32)) }) }, CALL],
  ["transfer recipient above 160 bits", { ...sepolia, callData: mutateCallData(batch({ target: USDC, data: transfer(OTHER, 1n) }), (cd) => { cd[cd.length - 96 + 4 + 11] = 1; }) }, CALL],
  ["transfer overflowing the fee", { ...sepolia, callData: batch({ target: USDC, data: transfer(OTHER, MAX) }) }, CALL],
  ["swap via unknown router", { ...sepolia, callData: batch({ target: OTHER, data: swap() }) }, CALL],
  ["swap of unknown token", { ...sepolia, callData: batch({ target: ROUTER, data: swap({ tokenOut: OTHER }) }) }, CALL],
  ["swap of one token", { ...sepolia, callData: batch({ target: ROUTER, data: swap({ tokenOut: USDC }) }) }, CALL],
  ["swap with price limit", { ...sepolia, callData: batch({ target: ROUTER, data: swap({ limit: 1n }) }) }, CALL],
  ["swap pool fee 2^24", { ...sepolia, callData: batch({ target: ROUTER, data: swap({ fee: 1n << 24n }) }) }, CALL],
  ["swap ETH unequal to input", { ...sepolia, callData: batch({ target: ROUTER, value: 1n, data: swap({ tokenIn: WETH, tokenOut: USDC }) }) }, CALL],
  ["swap ETH for USDC input", { ...sepolia, callData: batch({ target: ROUTER, value: 10_000_000n, data: swap() }) }, CALL],
  // Blind calls (only with blind signing on) and up to 8 KB of callData.
  ["blind: swap via unknown router", { ...sepolia, callData: batch({ target: OTHER, data: swap() }) }, ok, pkA, 1],
  ["blind off: same call refused", { ...sepolia, callData: batch({ target: OTHER, data: swap() }) }, CALL, pkA, 0],
  ["blind: 650 bytes of arbitrary data with ETH", { ...base, callData: bytesToHex(encodeExecuteSingle(fixture.keyB.wallet, 5n, longData)) }, ok, pkA, 1],
  ["blind: three-byte data", { ...sepolia, callData: batch({ target: USDC, data: new Uint8Array([0xa9, 0x05, 0x9c]) }) }, ok, pkA, 1],
  ["blind: transfer overflowing the fee", { ...sepolia, callData: batch({ target: USDC, data: transfer(OTHER, MAX) }) }, ok, pkA, 1],
  ["blind: empty call still refused", { ...sepolia, callData: batch(native(OTHER, 0n)) }, CALL, pkA, 1],
  ["blind: approve + unknown call + send", { ...sepolia, callData: batch({ target: USDC, data: approve(OTHER, 5n) },
    { target: OTHER, value: 3n, data: concatBytes(hexToBytes("0x3593564c"), new Uint8Array(200)) }, native(OTHER, 1n)) }, ok, pkA, 1],
  ["blind: 3,900 bytes of callData", { ...sepolia, callData: batch({ target: OTHER, data: Uint8Array.from({ length: 3600 }, (_, i) => (i * 7) & 255) }) }, ok, pkA, 1],
  ["blind: 8,164 bytes of callData, the largest canonical batch", { ...sepolia, callData: batch({ target: OTHER, data: Uint8Array.from({ length: 7840 }, (_, i) => (i * 13) & 255) }) }, ok, pkA, 1],
  ["blind: five bytes of data", { ...sepolia, callData: batch({ target: OTHER, data: new Uint8Array([1, 2, 3, 4, 5]) }) }, ok, pkA, 1],
  // Mainnets: native coin, tokens and SwapRouter02 of each chain.
  ["Ethereum: USDC transfer", mainnet(1, { callData: batch({ target: M.ETH_USDC, data: transfer(OTHER, 250_000_000n) }) }), ok],
  ["Ethereum: the Arbitrum Sepolia router is unknown", mainnet(1, { callData: batch({ target: ROUTER, data: swap({ tokenIn: M.ETH_USDC, tokenOut: M.ETH_WETH, recipient: self }) }) }), CALL],
  ["BNB Chain: send 1 BNB", mainnet(56, { callData: batch(native(OTHER, 10n ** 18n)) }), ok],
  ["BNB Chain: swap paid in BNB for USDT", mainnet(56, { callData: batch({ target: M.BSC_ROUTER, value: 10n ** 17n,
    data: swap({ tokenIn: M.BSC_WBNB, tokenOut: M.BSC_USDT, amountIn: 10n ** 17n, amountOutMin: 60n * 10n ** 18n, fee: 500n, recipient: self }) }) }), ok],
  ["BNB Chain: blind call with BNB", mainnet(56, { callData: batch({ target: OTHER, value: 5n * 10n ** 15n, data: new Uint8Array([9, 8, 7, 6]) }) }), ok, pkA, 1],
  ["Polygon: swap paid in POL for USDC", mainnet(137, { ...polygonFees, callData: batch({ target: M.ROUTER02, value: 50n * 10n ** 18n,
    data: swap({ tokenIn: M.POL_WPOL, tokenOut: M.POL_USDC, amountIn: 50n * 10n ** 18n, amountOutMin: 9_000_000n, fee: 500n, recipient: self }) }) }), ok],
  ["Polygon: POL sent to a WETH swap refused", mainnet(137, { ...polygonFees, callData: batch({ target: M.ROUTER02, value: 10n ** 18n,
    data: swap({ tokenIn: M.POL_WETH, tokenOut: M.POL_USDC, amountIn: 10n ** 18n, recipient: self }) }) }), CALL],
  ["Base: approve USDC to SwapRouter02", mainnet(8453, { callData: batch({ target: M.BASE_USDC, data: approve(M.BASE_ROUTER, 5_000_000n) }) }), ok],
  ["Base: Arbitrum One USDC is not named", mainnet(8453, { callData: batch({ target: M.ARB_USDC, data: transfer(OTHER, 1_000_000n) }) }), ok],
  ["Arbitrum One: approve + swap USDC for ARB", mainnet(42161, { callData: batch({ target: M.ARB_USDC, data: approve(M.ROUTER02, 20_000_000n) },
    { target: M.ROUTER02, data: swap({ tokenIn: M.ARB_USDC, tokenOut: M.ARB_ARB, amountIn: 20_000_000n, amountOutMin: 10n ** 19n, fee: 500n, recipient: self }) }) }), ok],
  // Listed tokens (tokens.js): far down the table, without a logo, and with part of the address in the name.
  ["Arbitrum One: approve + swap LINK for UNI", mainnet(42161, { callData: batch({ target: L.ARB_LINK, data: approve(M.ROUTER02, 5n * 10n ** 18n) },
    { target: M.ROUTER02, data: swap({ tokenIn: L.ARB_LINK, tokenOut: L.ARB_UNI, amountIn: 5n * 10n ** 18n, amountOutMin: 12n * 10n ** 18n, fee: 3000n, recipient: self }) }) }), ok],
  ["Arbitrum One: swap LINK for USDC", mainnet(42161, { callData: batch({ target: M.ROUTER02,
    data: swap({ tokenIn: L.ARB_LINK, tokenOut: M.ARB_USDC, amountIn: 10n ** 18n, amountOutMin: 9_000_000n, fee: 3000n, recipient: self }) }) }), ok],
  ["Arbitrum One: ETH cannot pay a LINK swap", mainnet(42161, { callData: batch({ target: M.ROUTER02, value: 10n ** 18n,
    data: swap({ tokenIn: L.ARB_LINK, tokenOut: M.ARB_USDC, amountIn: 10n ** 18n, recipient: self }) }) }), CALL],
  ["Base: send a token whose name two contracts use", mainnet(8453, { callData: batch({ target: L.BASE_AERO, data: transfer(OTHER, 7n * 10n ** 18n) }) }), ok],
  ["Base: unlimited approval of a listed token", mainnet(8453, { callData: batch({ target: L.BASE_AERO, data: approve(OTHER, MAX) }) }), ok],
  ["Arbitrum One: send bridged USDC.e", mainnet(42161, { callData: batch({ target: L.ARB_USDC_E, data: transfer(OTHER, 2_500_000n) }) }), ok],
  ["Base: send wstETH", mainnet(8453, { callData: batch({ target: L.BASE_WSTETH, data: transfer(OTHER, 10n ** 17n) }) }), ok],
  ["Ethereum: the old Sai, whose contract says DAI, is not named", mainnet(1, { callData: batch({ target: L.ETH_SAI, data: transfer(OTHER, 10n ** 18n) }) }), ok],
];

// ── Uniswap's Universal Router and Permit2 ────────────────────────────────────
const paddedBytes = (b) => concatBytes(word(BigInt(b.length)), b, new Uint8Array((32 - (b.length % 32)) % 32));
const bytesArray = (list) => {
  const items = list.map(paddedBytes);
  let at = 32 * items.length;
  const offsets = items.map((i) => { const o = word(BigInt(at)); at += i.length; return o; });
  return concatBytes(word(BigInt(items.length)), ...offsets, ...items);
};
const twoBytes = (first, list, head) => { // (bytes, bytes[], ...head)
  const a = paddedBytes(first), start = 64 + 32 * head.length;
  return concatBytes(word(BigInt(start)), word(BigInt(start + a.length)), ...head.map(word), a, bytesArray(list));
};
const routerCall = (steps, tail = new Uint8Array(0)) => concatBytes(hexToBytes("0x3593564c"),
  twoBytes(Uint8Array.from(steps, (x) => x[0]), steps.map((x) => x[1]), [1_900_000_000n]), tail);
const words = (...v) => concatBytes(...v.map((x) => word(typeof x === "string" ? BigInt(x) : BigInt(x))));
const ETH = "0x0000000000000000000000000000000000000000", SELF1 = "0x0000000000000000000000000000000000000001", HERE = "0x0000000000000000000000000000000000000002";
const v3Swap = (recipient, amountIn, min, path, userPays = 1, tail = words(0)) =>
  [0x00, concatBytes(words(recipient, amountIn, min, 0xc0, userPays, 0xc0 + 32 + Math.ceil(path.length / 32) * 32), paddedBytes(path), tail)];
const v3Path = (...hops) => concatBytes(...hops.map((h) => (typeof h === "string" ? hexToBytes(h) : word(BigInt(h)).slice(29))));
const v4 = (...actions) => [0x10, twoBytes(Uint8Array.from(actions, (x) => x[0]), actions.map((x) => x[1]), [])];
const v4Sell = (amountIn, min) => [0x06, words(0x20, ETH, M.ARB_USDC, 500, 10, ETH, 0, amountIn, min, 0, 0x140, 0)]; // USDC for ETH
const settle = (token, amount, user = 1) => [0x0b, words(token, amount, user)];
const take = (token, to, amount = 0n) => [0x0e, words(token, to, amount)];
const sweep = (token, to, min = 0n) => [0x04, words(token, to, min)];
const UR = UNIVERSAL_ROUTERS.get(42161), LINK_PATH = v3Path(M.ARB_USDC, 3000, L.ARB_LINK);
const routed = (data, extra = {}) => mainnet(42161, { callData: batch({ target: UR, data, ...extra }) });
const permit2Approve = (token, spender, amount, until, extra = {}) => ({ target: PERMIT2_ADDRESS, data: concatBytes(hexToBytes("0x87517c45"), words(token, spender, amount, until)), ...extra });
const MAX160 = (1n << 160n) - 1n;
cases.push(
  ["Uniswap: USDC for ETH, as the website sends it", routed(routerCall([v4(settle(M.ARB_USDC, 500_000n), v4Sell(500_000n, 355_079_872_542_456n), take(ETH, self))], new Uint8Array(22).fill(0x75))), ok],
  ["Uniswap: allowance and swap in one batch", mainnet(42161, { callData: batch(permit2Approve(M.ARB_USDC, UR, 3_000_000n, 1_799_869_769n), { target: UR, data: routerCall([v3Swap(self, 1_000_000n, 10n ** 17n, LINK_PATH)]) }) }), ok],
  ["Uniswap: approve USDC to Permit2", mainnet(42161, { callData: batch({ target: M.ARB_USDC, data: approve(PERMIT2_ADDRESS, 2_000_000n) }) }), ok],
  ["Uniswap: bought into the router, then swept, with an app fee of 1%", routed(routerCall([v3Swap(HERE, 5_000_000n, 0n, LINK_PATH), [0x06, words(L.ARB_LINK, OTHER, 100)], sweep(L.ARB_LINK, SELF1, 7n * 10n ** 17n)])), ok],
  // What a hostile app could try. The device has to show the real limit, or refuse.
  ["Uniswap: USDC borrowed from the pool and charged to the wallet is shown", routed(routerCall([
    v4(take(M.ARB_USDC, HERE, 500_000_000n), v4Sell(5_000_000n, 10n ** 15n), settle(M.ARB_USDC, 0n), take(ETH, self)), sweep(M.ARB_USDC, self)])), ok],
  ["Uniswap: a purchase taken twice has no minimum", routed(routerCall([v4(v4Sell(5_000_000n, 10n ** 15n), settle(M.ARB_USDC, 0n), take(ETH, HERE), take(ETH, self)), sweep(ETH, self)])), ok],
  ["Uniswap: pays another address", routed(routerCall([v3Swap(OTHER, 5_000_000n, 10n ** 17n, LINK_PATH)])), CALL],
  ["Uniswap: V4 pays another address", routed(routerCall([v4(v4Sell(5_000_000n, 10n ** 15n), settle(M.ARB_USDC, 0n), take(ETH, OTHER))])), CALL],
  ["Uniswap: swept to another address", routed(routerCall([v3Swap(HERE, 5_000_000n, 0n, LINK_PATH), sweep(L.ARB_LINK, OTHER, 1n)])), CALL],
  ["Uniswap: left in the router", routed(routerCall([v3Swap(HERE, 5_000_000n, 10n ** 17n, LINK_PATH)])), CALL],
  ["Uniswap: app fee above 3%", routed(routerCall([v3Swap(HERE, 5_000_000n, 0n, LINK_PATH), [0x06, words(L.ARB_LINK, OTHER, 301)], sweep(L.ARB_LINK, SELF1, 1n)])), CALL],
  ["Uniswap: two tokens sold", routed(routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH), v3Swap(self, 10n ** 18n, 1n, v3Path(M.ARB_ARB, 500, M.ARB_USDC))])), CALL],
  ["Uniswap: ETH sent along with a token sale", routed(routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH)]), { value: 1n }), CALL],
  ["Uniswap: transfer from the wallet", routed(routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH), [0x02, words(M.ARB_USDC, OTHER, 1n)]])), CALL],
  ["Uniswap: a command that may fail", routed(routerCall([[0x80, v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH)[1]]])), CALL],
  ["Uniswap: unlimited payment", routed(routerCall([v3Swap(self, 1n << 255n, 10n ** 17n, LINK_PATH)])), CALL],
  ["Uniswap: an address with high bits", routed(routerCall([v3Swap((1n << 200n) + BigInt(self), 5_000_000n, 10n ** 17n, LINK_PATH)])), CALL],
  ["Uniswap: 64 bytes after the calldata", routed(routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH)], new Uint8Array(64))), ok],
  ["Uniswap: 65 bytes after the calldata", routed(routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH)], new Uint8Array(65))), CALL],
  ["Uniswap: another chain's router", mainnet(8453, { callData: batch({ target: UR, data: routerCall([v3Swap(self, 5_000_000n, 10n ** 17n, LINK_PATH)]) }) }), CALL],
  ["Uniswap: unknown token bought", routed(routerCall([v3Swap(self, 5_000_000n, 12345n, v3Path(M.ARB_USDC, 3000, OTHER))])), ok],
  ["Permit2: unlimited allowance", mainnet(42161, { callData: batch(permit2Approve(L.ARB_LINK, UR, MAX160, (1n << 48n) - 1n)) }), ok],
  ["Permit2: revoke", mainnet(42161, { callData: batch(permit2Approve(M.ARB_USDC, OTHER, 0n, 0n)) }), ok],
  ["Permit2: amount over 160 bits", mainnet(42161, { callData: batch(permit2Approve(M.ARB_USDC, UR, MAX160 + 1n, 1n)) }), CALL],
  ["Permit2: same call to another contract", mainnet(42161, { callData: batch({ ...permit2Approve(M.ARB_USDC, UR, 1n, 1n), target: OTHER }) }), CALL],
);
// Aave: the requests app.aave.com sent to a BVCC wallet, real calls, every network and hostile shapes.
{
  const A = Object.fromEntries(AAVE_MARKETS.map((m) => [m.chain, m]));
  const arb = A[42161], me = self, w = (v) => word(BigInt(v)), cd = (sel, ...v) => concatBytes(hexToBytes(sel), ...v.map(w));
  const aave = (chain, target, data, value = 0n) => mainnet(chain, { callData: batch({ target, value, data }) });
  const MAX128 = (1n << 128n) - 1n;
  cases.push(
    ["Aave: approve USDC to the Pool, as app.aave.com sends it", aave(42161, M.ARB_USDC, approve(arb.pool, MAX)), ok],
    ["Aave: supply ETH through the gateway, as app.aave.com sends it", aave(42161, arb.gateway, cd("0x474cf53d", arb.pool, me, 0), 5_000_000_000_000n), ok],
    ["Aave: supply USDC", aave(42161, arb.pool, cd("0x617ba037", M.ARB_USDC, 10_000n, me, 0)), ok],
    ["Aave: supply with a permit", aave(42161, arb.pool, cd("0x02c205f0", M.ARB_USDC, 10_000n, me, 0, 1_800_000_000n, 27, 5, 6)), ok],
    ["Aave: withdraw all USDC, standard form", aave(42161, arb.pool, cd("0x69328dec", M.ARB_USDC, MAX, me)), ok],
    ["Aave: withdraw USDC, compact form", aave(42161, arb.pool, cd("0x8e19899e", (5_000_000n << 16n) | 12n)), ok],
    ["Aave: withdraw all, compact form", aave(42161, arb.pool, cd("0x8e19899e", (MAX128 << 16n) | 12n)), ok],
    ["Aave: borrow USDC", aave(42161, arb.pool, cd("0xa415bcad", M.ARB_USDC, 1_000_000n, 2, 0, me)), ok],
    ["Aave: borrow, compact form", aave(42161, arb.pool, cd("0xd5eed868", (2n << 144n) | (1_000_000n << 16n) | 12n)), ok],
    ["Aave: repay all USDC debt, compact form", aave(42161, arb.pool, cd("0x563dd613", (2n << 144n) | (MAX128 << 16n) | 12n)), ok],
    ["Aave: repay with aTokens", aave(42161, arb.pool, cd("0x2dad97d4", M.ARB_USDC, 1_000_000n, 2)), ok],
    ["Aave: repay with a permit, compact form", aave(42161, arb.pool, cd("0x94b576de", (28n << 184n) | (1_800_000_000n << 152n) | (2n << 144n) | (7n << 16n) | 12n, 5, 6)), ok],
    ["Aave: stop using USDC as collateral, compact form", aave(42161, arb.pool, cd("0x4d013f03", 12n)), ok],
    ["Aave: use an unknown reserve as collateral", aave(42161, arb.pool, cd("0x5a3b74b9", OTHER, 1)), ok],
    ["Aave: E-Mode category 1", aave(42161, arb.pool, cd("0x28530a47", 1)), ok],
    ["Aave: withdraw ETH", aave(42161, arb.gateway, cd("0x80500d20", arb.pool, MAX, me)), ok],
    ["Aave: borrow ETH", aave(42161, arb.gateway, cd("0xe74f7b85", arb.pool, 10n ** 15n, 0)), ok],
    ["Aave: repay ETH debt, the rest returned", aave(42161, arb.gateway, cd("0xbcc3c255", arb.pool, MAX, me), 9n * 10n ** 15n), ok],
    ["Aave: let the gateway borrow ETH in the wallet's name", aave(42161, arb.debtToken, cd("0xc04a8a10", arb.gateway, 10n ** 16n)), ok],
    ["Aave: let another address borrow, unlimited", aave(42161, arb.debtToken, cd("0xc04a8a10", OTHER, MAX)), ok],
    ["Aave: approve aArbWETH to the gateway", aave(42161, arb.aToken, approve(arb.gateway, MAX)), ok],
    ["Aave: supply BNB on BNB Chain", aave(56, A[56].gateway, cd("0x474cf53d", A[56].pool, me, 0), 10n ** 16n), ok],
    ["Aave: supply USDC on Ethereum", aave(1, A[1].pool, cd("0x617ba037", M.ETH_USDC, 2_000_000n, me, 0)), ok],
    ["Aave: borrow POL on Polygon", { ...aave(137, A[137].gateway, cd("0xe74f7b85", A[137].pool, 10n ** 18n, 0)), ...polygonFees }, ok],
    ["Aave: withdraw on Base", aave(8453, A[8453].pool, cd("0x69328dec", M.BASE_USDC, 1_000_000n, me)), ok],
    ["Aave: Arbitrum Sepolia gateway borrows with a rate mode", aave(421614, A[421614].gateway, cd("0x66514c97", A[421614].pool, 10n ** 15n, 2, 0)), ok],
    // What a hostile app could try. The device has to refuse.
    ["Aave: supply for another address", aave(42161, arb.pool, cd("0x617ba037", M.ARB_USDC, 10_000n, OTHER, 0)), CALL],
    ["Aave: withdraw to another address", aave(42161, arb.pool, cd("0x69328dec", M.ARB_USDC, MAX, OTHER)), CALL],
    ["Aave: borrow at the stable rate", aave(42161, arb.pool, cd("0xa415bcad", M.ARB_USDC, 1n, 1, 0, me)), CALL],
    ["Aave: repay another address's debt", aave(42161, arb.pool, cd("0x573ade81", M.ARB_USDC, 1n, 2, OTHER)), CALL],
    ["Aave: compact call with bits above its fields", aave(42161, arb.pool, cd("0x8e19899e", (1n << 144n) | 12n)), CALL],
    ["Aave: compact call with an unknown reserve id", aave(42161, arb.pool, cd("0x8e19899e", 21n)), CALL],
    ["Aave: compact call on Base", aave(8453, A[8453].pool, cd("0x8e19899e", 4n)), CALL],
    ["Aave: ETH sent to the Pool", aave(42161, arb.pool, cd("0x617ba037", M.ARB_USDC, 1n, me, 0), 1n), CALL],
    ["Aave: gateway asked to use another pool", aave(42161, arb.gateway, cd("0x474cf53d", OTHER, me, 0), 1n), CALL],
    ["Aave: ETH supplied for another address", aave(42161, arb.gateway, cd("0x474cf53d", arb.pool, OTHER, 0), 1n), CALL],
    ["Aave: a byte after the call", aave(42161, arb.pool, concatBytes(cd("0x617ba037", M.ARB_USDC, 1n, me, 0), new Uint8Array(1))), CALL],
    ["Aave: a Pool function the device does not read", aave(42161, arb.pool, cd("0xe8eda9df", M.ARB_USDC, 1n, me, 0)), CALL],
  );
  for (const [i, c] of aaveCalls.slice(0, 40).entries()) {
    const request = aave(c.chain, c.to, hexToBytes(c.data.replaceAll(PLACEHOLDER, self.slice(2).toLowerCase())), BigInt(c.value));
    let expected = ok;
    try { reviewUserOpRequest(request, pkA, {}); } catch (error) { if (!(error instanceof ReviewError)) throw error; expected = error.status; }
    cases.push([`Aave call ${i}: ${c.data.slice(0, 10)}`, request, expected]);
  }
}
for (const [i, c] of uniswapCalls.entries()) {
  const data = hexToBytes(c.data.replaceAll(PLACEHOLDER, self.slice(2).toLowerCase()));
  const request = mainnet(c.chain, { callData: batch({ target: UNIVERSAL_ROUTERS.get(c.chain), value: BigInt(c.value), data }) });
  let expected = ok;
  try { reviewUserOpRequest(request, pkA, {}); } catch (error) { if (!(error instanceof ReviewError)) throw error; expected = error.status; }
  cases.push([`Uniswap call ${i}: chain ${c.chain}, commands ${c.commands}`, request, expected]);
}

lines.push("static const uop_vector UOP_VECTORS[] = {");
let screenCount = 0;
for (const c of cases) lines.push(uopLine(...c));
function uopLine(label, request, expected, key = pkA, blind = 0) {
  let status = UOP_STATUS.OK;
  let review;
  try {
    review = reviewUserOpRequest(request, key, { blind: blind === 1 });
  } catch (error) {
    if (!(error instanceof ReviewError)) throw error;
    status = error.status;
  }
  if (status !== expected) throw new Error(`${label}: reference policy returned ${status}, expected ${expected}`);
  const packed = hex(packUopRequest(request));
  const keyHash = cstr(hex(publicKeyHash(key)));
  if (review) {
    const screens = reviewScreens(review);
    screenCount += screens.length;
    return `  {${cstr(label)}, ${cstr(packed)}, ${keyHash}, ${blind}, ${status}, ${cstr(review.sender.slice(2).toLowerCase())}, `
      + `${review.logic.version}u, ${review.logic.feePpm}u, ${review.calls.length}u, ${review.nonce}ull, `
      + `${cstr(hex(word(review.maxGasCost)))}, ${review.validUntil}ull, ${cstr(hex(review.userOpHash))}, `
      + `${cstr(hex(review.digest))}, ${screens.length}u, ${cstr(screensText(screens, { icons: true }))}},`;
  }
  return `  {${cstr(label)}, ${cstr(packed)}, ${keyHash}, ${blind}, ${status}, 0, 0u, 0u, 0u, 0ull, 0, 0ull, 0, 0, 0u, 0},`;
}
lines.push("};", "");

// Layout errors the JSON form cannot express.
const fixturePacked = packUopRequest(base);
const tooLong = concatBytes(fixturePacked.slice(0, 202), new Uint8Array([0x20, 0x01]), new Uint8Array(8193));
lines.push("static const raw_vector RAW_FORMAT_VECTORS[] = {");
lines.push(`  {"truncated", ${cstr(hex(fixturePacked.slice(0, fixturePacked.length - 1)))}},`);
lines.push(`  {"extra byte", ${cstr(hex(concatBytes(fixturePacked, new Uint8Array(1))))}},`);
lines.push(`  {"header only", ${cstr(hex(fixturePacked.slice(0, 203)))}},`);
lines.push(`  {"callData over 8192 bytes", ${cstr(hex(tooLong))}},`);
lines.push("};", "");

// Messages (personal_sign).
const msgBase = { kind: "BVCC-MSG-v1", chainId: 31337, ...TEST };
const text = (t) => bytesToHex(new TextEncoder().encode(t));
const walletTest = fixture.keyA.wallet;
const siwe = (domain, address, chain, extra = "") => text(domain + " wants you to sign in with your Ethereum account:\n"
  + address + "\n\nSign in.\n\nURI: https://" + domain + "\nVersion: 1\nChain ID: " + chain + "\nNonce: 7" + extra);
const msgCases = [
  ["SIWE for this wallet", { ...msgBase, message: siwe("app.example", walletTest, 31337) }, ok],
  ["SIWE lowercase address", { ...msgBase, message: siwe("dapp.example", walletTest.toLowerCase(), 31337) }, ok],
  ["SIWE for another address", { ...msgBase, message: siwe("evil.example", OTHER, 31337) }, ok],
  ["SIWE chain mismatch", { ...msgBase, message: siwe("dapp.example", walletTest, 1) }, ok],
  ["SIWE invalid chain id", { ...msgBase, message: siwe("dapp.example", walletTest, "0x7a69") }, ok],
  ["SIWE without chain id", { ...msgBase, message: text("dapp.example wants you to sign in with your Ethereum account:\n" + walletTest + "\n\nHi") }, ok],
  ["SIWE long domain", { ...msgBase, message: siwe("a".repeat(120) + ".example", walletTest, 31337) }, ok],
  ["not SIWE: bad address line", { ...msgBase, message: text("dapp.example wants you to sign in with your Ethereum account:\n0x12\nNonce: 1") }, ok],
  ["not SIWE: one line", { ...msgBase, message: text("dapp.example wants you to sign in with your Ethereum account:") }, ok],
  ["plain text", { ...msgBase, message: text("Hello BVCC") }, ok],
  ["text, trailing and empty lines", { ...msgBase, message: text("line one\n\nline three\n") }, ok],
  ["text, one long line", { ...msgBase, message: text("x".repeat(500)) }, ok],
  ["binary message", { ...msgBase, message: bytesToHex(Uint8Array.from({ length: 77 }, (_, i) => (i * 37) & 255)) }, ok],
  ["carriage return is not text", { ...msgBase, message: text("a\r\nb") }, ok],
  ["65 lines: shown in hex", { ...msgBase, message: text(Array.from({ length: 65 }, (_, i) => "l" + i).join("\n")) }, ok],
  ["64 lines: text", { ...msgBase, message: text(Array.from({ length: 64 }, (_, i) => "l" + i).join("\n")) }, ok],
  ["1,024 bytes", { ...msgBase, message: text("ABCDEFGH".repeat(128)) }, ok],
  ["one byte", { ...msgBase, message: "0x00" }, ok],
  ["Arbitrum Sepolia, 1.0 logic", { ...msgBase, chainId: 421614, ...V1, message: siwe("app.example", self, 421614) }, ok],
  ["chain 10 (Optimism)", { ...msgBase, chainId: 10, message: text("hi") }, UOP_STATUS.CHAIN],
  ["1.0 logic with the test factory", { ...msgBase, chainId: 421614, ...V1, factory: TEST.factory, message: text("hi") }, UOP_STATUS.IMPLEMENTATION],
  ["test logic on Ethereum", { ...msgBase, chainId: 1, message: text("hi") }, UOP_STATUS.IMPLEMENTATION],
  ["Ethereum sign-in", { ...msgBase, chainId: 1, ...V1, message: siwe("app.example", self, 1) }, ok],
  ["BNB Chain text", { ...msgBase, chainId: 56, ...V1, message: text("Hello from BNB Chain") }, ok],
  ["test logic on Arbitrum Sepolia", { ...msgBase, chainId: 421614, message: text("hi") }, UOP_STATUS.IMPLEMENTATION],
  ["unknown logic", { ...msgBase, implementation: OTHER, message: text("hi") }, UOP_STATUS.IMPLEMENTATION],
];
lines.push("static const msg_vector MSG_VECTORS[] = {");
let msgScreens = 0;
for (const c of msgCases) lines.push(msgLine(...c));
function msgLine(label, request, expected) {
  let status = UOP_STATUS.OK;
  let review;
  try {
    review = reviewMessageRequest(request, pkA);
  } catch (error) {
    if (!(error instanceof ReviewError)) throw error;
    status = error.status;
  }
  if (status !== expected) throw new Error(`${label}: reference policy returned ${status}, expected ${expected}`);
  const packed = hex(packMessageRequest(request));
  if (review) {
    const screens = messageScreens(review);
    msgScreens += screens.length;
    const mode = { text: 0, siwe: 1, hex: 2, long: 3 }[review.mode];
    return `  {${cstr(label)}, ${cstr(packed)}, ${status}, ${cstr(review.wallet.slice(2).toLowerCase())}, ${mode}, `
      + `${cstr(hex(review.eip191))}, ${cstr(hex(review.digest))}, ${screens.length}u, ${cstr(screensText(screens, { icons: true }))}},`;
  }
  return `  {${cstr(label)}, ${cstr(packed)}, ${status}, 0, 0, 0, 0, 0u, 0},`;
}
lines.push("};", "");
const msgOk = packMessageRequest({ ...msgBase, message: text("hi") });
lines.push("static const raw_vector RAW_MSG_VECTORS[] = {");
lines.push(`  {"empty message", ${cstr(hex(concatBytes(msgOk.slice(0, 48), new Uint8Array([0, 0]))))}},`);
lines.push(`  {"truncated", ${cstr(hex(msgOk.slice(0, msgOk.length - 1)))}},`);
lines.push(`  {"extra byte", ${cstr(hex(concatBytes(msgOk, new Uint8Array(1))))}},`);
lines.push(`  {"1,025 bytes", ${cstr(hex(concatBytes(msgOk.slice(0, 48), new Uint8Array([0x04, 0x01]), new Uint8Array(1025).fill(0x41))))}},`);
lines.push(`  {"header only", ${cstr(hex(msgOk.slice(0, 49)))}},`);
lines.push("};", "");

// Typed data (permits).
const p2 = fixture.v10.permit2;
const p2612 = fixture.v10.permit2612;
const permit2 = { kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.PERMIT2_SINGLE, chainId: 31337, ...TEST,
  token: p2.token, amount: p2.amount, expiration: p2.expiration, nonce: p2.nonce, spender: p2.spender, sigDeadline: p2.sigDeadline };
const permit2612 = { kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.PERMIT_2612, chainId: 31337, ...TEST,
  token: p2612.verifyingContract, name: p2612.name, version: p2612.version, spender: p2612.spender, value: p2612.value,
  nonce: p2612.nonce, deadline: p2612.deadline };
const permitBatch = { kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.PERMIT2_BATCH, chainId: 31337, ...TEST,
  details: [{ token: p2.token, amount: p2.amount, expiration: p2.expiration, nonce: p2.nonce }], spender: p2.spender, sigDeadline: p2.sigDeadline };
const typedCases = [
  ["Permit2 fixture", permit2, ok],
  ["PermitBatch, one token", permitBatch, ok],
  ["PermitBatch USDC unlimited and WETH, never", { ...permitBatch, details: [
    { token: USDC, amount: ((1n << 160n) - 1n).toString(), expiration: ((1n << 48n) - 1n).toString(), nonce: "0" },
    { token: WETH, amount: (10n ** 18n).toString(), expiration: "0", nonce: "281474976710655" }], sigDeadline: MAX.toString() }, ok],
  ["PermitBatch unknown token, unknown spender", { ...permitBatch, spender: OTHER, details: [{ token: OTHER, amount: "12345", expiration: "1800000000", nonce: "7" }] }, ok],
  ["PermitBatch to the v4 PositionManager on Arbitrum", { ...permitBatch, chainId: 42161, ...V1, spender: "0xd88f38f930b7952f2db2432cb002e7abbf3dd869",
    details: [{ token: "0xaf88d065e77c8cc2239327c5edb3a432268e5831", amount: "2881", expiration: "1797490000", nonce: "0" },
      { token: "0xba5ddd1f9d7f570dc94a51479a000e3bce967196", amount: "999999999991791", expiration: "1797490000", nonce: "1" }] }, ok],
  ["Permit2 USDC unlimited, never", { ...permit2, token: USDC, amount: ((1n << 160n) - 1n).toString(), expiration: ((1n << 48n) - 1n).toString(), sigDeadline: MAX.toString() }, ok],
  ["Permit2 WETH to unknown spender", { ...permit2, token: WETH, spender: OTHER, amount: (10n ** 18n).toString(), nonce: "281474976710655" }, ok],
  ["Permit2 expiration 0, deadline 2^35", { ...permit2, expiration: "0", sigDeadline: (1n << 35n).toString() }, ok],
  ["Permit2 deadline 2^35 - 1", { ...permit2, sigDeadline: ((1n << 35n) - 1n).toString() }, ok],
  ["EIP-2612 fixture", permit2612, ok],
  ["EIP-2612 USDC unlimited", { ...permit2612, token: USDC, name: "USD Coin", version: "2", spender: ROUTER, value: MAX.toString(), deadline: MAX.toString() }, ok],
  ["EIP-2612 40-character name", { ...permit2612, name: "N".repeat(40), version: "v".repeat(40), nonce: MAX.toString() }, ok],
  ["Arbitrum Sepolia, 1.0 logic", { ...permit2, chainId: 421614, ...V1, token: USDC, spender: ROUTER }, ok],
  ["chain 10 (Optimism)", { ...permit2, chainId: 10 }, UOP_STATUS.CHAIN],
  ["1.0 logic with an unknown factory", { ...permit2, chainId: 421614, ...V1, factory: OTHER }, UOP_STATUS.IMPLEMENTATION],
  ["Base: Permit2 USDC to SwapRouter02", { ...permit2, chainId: 8453, ...V1, token: M.BASE_USDC, spender: M.BASE_ROUTER }, ok],
  ["Polygon: EIP-2612 USDC", { ...permit2612, chainId: 137, ...V1, token: M.POL_USDC, name: "USD Coin", version: "2", spender: M.ROUTER02, value: "1000000" }, ok],
  ["test logic on Arbitrum Sepolia", { ...permit2612, chainId: 421614 }, UOP_STATUS.IMPLEMENTATION],
];
// Blind typed data (kind 4): what app.aave.com asked a BVCC wallet to sign for a CoW adapter order,
// the fixture's nested type with every domain field, and what the device has to refuse.
{
  const order = "AdapterOrderSig(address instance,address sellToken,address buyToken,uint256 sellAmount,uint256 buyAmount,bytes32 kind,uint32 validTo,bytes32 appData)";
  const aave = { kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.BLIND, chainId: 42161, ...V1,
    domain: { name: "AaveV3AdapterV3Factory", version: "1", chainId: 42161, verifyingContract: "0xd2cc30cb0e77b80a34b879ccb6da67799e4ecd83" },
    contentsType: order, contentsHash: "0x17fb469cf5411df1af5547b25df64a1cfd5dabae20f2690b7be9d9b508b38f91" };
  const bt = fixture.v10.blindTyped;
  const nested = { kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.BLIND, chainId: 31337, ...TEST,
    domain: { name: bt.name, version: bt.version, chainId: BigInt(bt.chainId), verifyingContract: bt.verifyingContract, salt: bt.salt },
    contentsType: bt.contentsType, contentsHash: bt.contentsHash };
  const BLIND = UOP_STATUS.BLIND_TYPED, FORMAT = UOP_STATUS.FORMAT;
  typedCases.push(
    ["Blind: CoW adapter order from app.aave.com", aave, ok, 1],
    ["Blind: the same with BLIND TYPED DATA off", aave, BLIND, 0],
    ["Blind: nested type, every domain field (fixture)", nested, ok, 1],
    ["Blind: domain without name or version", { ...aave, domain: { chainId: 42161, verifyingContract: OTHER } }, ok, 1],
    ["Blind: domain for another network", { ...aave, domain: { ...aave.domain, chainId: 1 } }, ok, 1],
    ["Blind: domain chain id above 64 bits", { ...aave, domain: { ...aave.domain, chainId: MAX } }, ok, 1],
    ["Blind: salt only", { ...aave, domain: { salt: "0x" + "ab".repeat(32) } }, ok, 1],
    ["Blind: 40-character type name", { ...aave, contentsType: "T".repeat(40) + "(uint256 a)" }, ok, 1],
    ["Blind: type of 900 bytes", { ...aave, contentsType: "Big(" + "uint256 a,".repeat(88) + "uint256 abcdefg)" }, ok, 1],
    ["Blind: type of 901 bytes", { ...aave, contentsType: "Big(" + "uint256 a,".repeat(88) + "uint256 abcdefgh)" }, FORMAT, 1],
    ["Blind: 41-character type name", { ...aave, contentsType: "T".repeat(41) + "(uint256 a)" }, FORMAT, 1],
    ["Blind: type name with a space", { ...aave, contentsType: "Order X(uint256 a)" }, FORMAT, 1],
    ["Blind: type name with a comma", { ...aave, contentsType: "Order,X(uint256 a)" }, FORMAT, 1],
    ["Blind: type without a name", { ...aave, contentsType: "(uint256 a)" }, FORMAT, 1],
    ["Blind: type not ending in a parenthesis", { ...aave, contentsType: "Order(uint256 a)X" }, FORMAT, 1],
    ["Blind: type without a parenthesis", { ...aave, contentsType: "Order)" }, FORMAT, 1],
    ["Blind: type with a line feed", { ...aave, contentsType: "Order(uint256 a,\nuint8 b)" }, FORMAT, 1],
    ["Blind: 41-character app name", { ...aave, domain: { ...aave.domain, name: "N".repeat(41) } }, FORMAT, 1],
    ["Blind: chain 10 (Optimism)", { ...aave, chainId: 10 }, UOP_STATUS.CHAIN, 1],
    ["Blind: unknown account logic", { ...aave, implementation: OTHER }, UOP_STATUS.IMPLEMENTATION, 1],
  );
}
lines.push("static const typed_vector TYPED_VECTORS[] = {");
let typedCount = 0;
for (const c of typedCases) lines.push(typedLine(...c));
function typedLine(label, request, expected, blind = 0) {
  let status = UOP_STATUS.OK;
  let review;
  try {
    review = reviewTypedRequest(request, pkA, { blindTyped: blind === 1 });
  } catch (error) {
    if (!(error instanceof ReviewError)) throw error;
    status = error.status;
  }
  if (status !== expected) throw new Error(`${label}: reference policy returned ${status}, expected ${expected}`);
  const packed = hex(packTypedRequest(request));
  if (review) {
    const screens = typedScreens(review);
    typedCount += screens.length;
    return `  {${cstr(label)}, ${cstr(packed)}, ${blind}, ${status}, ${cstr(review.wallet.slice(2).toLowerCase())}, `
      + `${cstr(hex(review.appSeparator))}, ${cstr(hex(review.contentsHash))}, ${cstr(hex(review.appHash))}, `
      + `${cstr(hex(review.digest))}, ${screens.length}u, ${cstr(screensText(screens, { icons: true }))}},`;
  }
  return `  {${cstr(label)}, ${cstr(packed)}, ${blind}, ${status}, 0, 0, 0, 0, 0, 0u, 0},`;
}
lines.push("};", "");
const p2Packed = packTypedRequest(permit2);
const p2612Packed = packTypedRequest(permit2612);
const withByte = (bytes, at, value) => { const b = bytes.slice(); b[at] = value; return b; };
lines.push("static const raw_status_vector RAW_TYPED_VECTORS[] = {");
lines.push(`  {"kind 4 with BLIND TYPED DATA off", ${cstr(hex(withByte(p2Packed, 0, 4)))}, ${UOP_STATUS.BLIND_TYPED}},`);
lines.push(`  {"kind 5", ${cstr(hex(withByte(p2Packed, 0, 5)))}, ${UOP_STATUS.TYPED}},`);
const batchPacked = packTypedRequest(permitBatch);
lines.push(`  {"PermitBatch count 0", ${cstr(hex(withByte(batchPacked, 49, 0)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"PermitBatch count 2, one token", ${cstr(hex(withByte(batchPacked, 49, 2)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"PermitBatch count 3", ${cstr(hex(concatBytes(withByte(batchPacked, 49, 3).slice(0, 50), new Uint8Array(52 * 3 + 52))))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"PermitBatch truncated", ${cstr(hex(batchPacked.slice(0, batchPacked.length - 1)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"Permit2 single body as a permitBatch", ${cstr(hex(withByte(p2Packed, 0, 3)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"kind 0", ${cstr(hex(withByte(p2Packed, 0, 0)))}, ${UOP_STATUS.TYPED}},`);
lines.push(`  {"Permit2 truncated", ${cstr(hex(p2Packed.slice(0, p2Packed.length - 1)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"Permit2 extra byte", ${cstr(hex(concatBytes(p2Packed, new Uint8Array(1))))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"header only", ${cstr(hex(p2Packed.slice(0, 48)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"2612 name length 0", ${cstr(hex(withByte(p2612Packed, 69, 0)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"2612 name with a control byte", ${cstr(hex(withByte(p2612Packed, 70, 0x0a)))}, ${UOP_STATUS.FORMAT}},`);
lines.push(`  {"2612 truncated", ${cstr(hex(p2612Packed.slice(0, p2612Packed.length - 1)))}, ${UOP_STATUS.FORMAT}},`);
lines.push("};", "");
// Kind 4 layouts the JSON form cannot express, reviewed with BLIND TYPED DATA on.
{
  const blindPacked = packTypedRequest({ kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.BLIND, chainId: 42161, ...V1,
    domain: { name: "App", chainId: 42161 }, contentsType: "Order(uint256 a)", contentsHash: "0x" + "11".repeat(32) });
  const typeAt = 49 + 1 + 1 + 3 + 32; // fields | nameLength | "App" | chainId
  lines.push("static const raw_status_vector RAW_BLIND_TYPED_VECTORS[] = {");
  lines.push(`  {"as packed", ${cstr(hex(blindPacked))}, ${UOP_STATUS.OK}},`);
  lines.push(`  {"unknown domain field bit", ${cstr(hex(withByte(blindPacked, 49, 0x25)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"no domain fields, so the name is read as the type", ${cstr(hex(withByte(blindPacked, 49, 0)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"type length 0", ${cstr(hex(withByte(withByte(blindPacked, typeAt, 0), typeAt + 1, 0)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"type length one too long", ${cstr(hex(withByte(blindPacked, typeAt + 1, 17)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"type with a NUL byte", ${cstr(hex(withByte(blindPacked, typeAt + 4, 0)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"type with a byte above 0x7e", ${cstr(hex(withByte(blindPacked, typeAt + 4, 0x80)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"truncated", ${cstr(hex(blindPacked.slice(0, blindPacked.length - 1)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"extra byte", ${cstr(hex(concatBytes(blindPacked, new Uint8Array(1))))}, ${UOP_STATUS.FORMAT}},`);
  lines.push(`  {"header and fields only", ${cstr(hex(blindPacked.slice(0, 50)))}, ${UOP_STATUS.FORMAT}},`);
  lines.push("};", "");
}

// Token table and logos: every (chain, address) the firmware names, the same addresses
// on a chain where they are not listed, and the network and native-coin logo of each chain.
lines.push("static const char *const ICON_NAMES[] = {" + ICONS.map(cstr).join(", ") + "};", "");
lines.push("static const token_vector TOKEN_VECTORS[] = {");
let tokenEntries = 0;
for (const t of KNOWN_TOKENS) {
  for (const chain of t.chains) {
    tokenEntries++;
    lines.push(`  {${chain}ull, ${cstr(t.address.slice(2))}, ${cstr(t.symbol)}, ${t.decimals}u, ${t.icon ? cstr(t.icon) : "NULL"}, ${t.wrapsNative ? 1 : 0}},`);
  }
  lines.push(`  {10ull, ${cstr(t.address.slice(2))}, NULL, 0u, NULL, 0},`); // Optimism: not listed
}
lines.push("};", `#define TOKEN_ENTRIES ${tokenEntries}u`, "");
lines.push("static const chain_icon_vector CHAIN_ICON_VECTORS[] = {");
for (const chain of [1, 10, 56, 137, 8453, 31337, 42161, 421614, 11155111]) {
  const of = (m) => (m.has(chain) ? cstr(m.get(chain)) : "NULL");
  lines.push(`  {${chain}ull, ${of(SUPPORTED_CHAINS)}, ${of(NATIVE_SYMBOLS)}, ${of(NETWORK_ICONS)}, ${of(NATIVE_ICONS)}},`);
}
lines.push("};", "");

// Display formatting.
const amounts = [
  [0n, 18], [1n, 18], [10n ** 16n, 18], [10n ** 18n, 18], [1234567890123456789n, 18],
  [(1n << 256n) - 1n, 18], [1500000000n, 9], [42n, 0], [10n ** 30n + 5n, 18],
];
lines.push("static const units_vector UNITS_VECTORS[] = {");
for (const [v, d] of amounts) lines.push(`  {${cstr(hex(word(v)))}, ${d}u, ${cstr(formatUnits(v, d))}},`);
lines.push("};", "");
const times = [0, 951782400, 1800003600, 4102444800, 253402300799, 1709251199];
lines.push("static const utc_vector UTC_VECTORS[] = {");
for (const t of times) lines.push(`  {${t}ull, ${cstr(formatUtc(t))}},`);
lines.push("};");

// ---------------------------------------------------------------------------
// Contacts (bvcc_contacts.c): names, the serialized list the firmware keeps, the SAVE CONTACT
// screen, and every review above again with a contact list set: each address row is then followed
// by "Contact: <name>". The list takes the addresses the reviews show most (the wallets included,
// which the device never accepts as contacts, so that every address row is covered).
// ---------------------------------------------------------------------------
const NAME_BYTES = new TextEncoder();
const encodeContacts = (list, { version = 1, count = list.length } = {}) => concatBytes(Uint8Array.of(version, count),
  ...list.map(({ address, name }) => concatBytes(hexToBytes(address), Uint8Array.of(NAME_BYTES.encode(name).length), NAME_BYTES.encode(name))));
const contactNames = [
  ["Mi MetaMask", 1], ["a", 1], ["ABCDEFGHIJ0123456789", 1], ["O'Neil (cold) #2", 1], ["x.y-z_w&v+u/t", 1], ["A B C", 1],
  ["", 0], ["ABCDEFGHIJ01234567890", 0], [" lead", 0], ["trail ", 0], ["two  spaces", 0], ["colon: no", 0],
  ["tab\tx", 0], ["\u00f1and\u00fa", 0], ["semi;colon", 0], ["quote\"", 0], ["at@", 0], ["star*", 0], ["bang!", 0],
];
lines.push("static const contact_name_vector CONTACT_NAME_VECTORS[] = {");
for (const [name, ok] of contactNames) {
  if (contactNameOk(name) !== (ok === 1)) throw new Error(`contact name ${JSON.stringify(name)}: eth.js says ${contactNameOk(name)}`);
  lines.push(`  {${cstr(name)}, ${ok}},`);
}
lines.push("};", "");

const addressCount = new Map();
const countAddresses = (screens) => {
  // EIP-55 rows only: a sign-in message's own text may spell an address in another case.
  for (const s of screens) for (const r of s.rows) {
    if (/^0x[0-9a-fA-F]{40}$/.test(r.text) && toChecksumAddress(r.text) === r.text) addressCount.set(r.text, (addressCount.get(r.text) ?? 0) + 1);
  }
};
const quiet = (fn) => { try { return fn(); } catch (error) { if (error instanceof ReviewError) return null; throw error; } };
for (const [, request, , key = pkA, blind = 0] of cases) { const r = quiet(() => reviewUserOpRequest(request, key, { blind: blind === 1 })); if (r) countAddresses(reviewScreens(r)); }
for (const [, request] of msgCases) { const r = quiet(() => reviewMessageRequest(request, pkA)); if (r) countAddresses(messageScreens(r)); }
for (const [, request, , blind = 0] of typedCases) { const r = quiet(() => reviewTypedRequest(request, pkA, { blindTyped: blind === 1 })); if (r) countAddresses(typedScreens(r)); }
const contactNamePool = ["Mi MetaMask", "Cold storage", "O'Neil (cold) #2", "ABCDEFGHIJ0123456789", "x.y-z_w&v+u/t", "a"];
const CONTACT_LIST = [...addressCount.entries()].sort((x, y) => y[1] - x[1] || (x[0] < y[0] ? -1 : 1)).slice(0, 32)
  .map(([address], i) => ({ address, name: contactNamePool[i] ?? "Contact " + String(i + 1).padStart(2, "0") }));
// The binding's factory is shown only on the binding screen: make sure it is in the list.
if (!CONTACT_LIST.some((c) => c.address.toLowerCase() === V1.factory.toLowerCase())) CONTACT_LIST[31] = { address: toChecksumAddress(V1.factory), name: "BVCC factory" };

const zero = "0x0000000000000000000000000000000000000000";
const full = Array.from({ length: 32 }, (_, i) => ({ address: "0x" + (i + 1).toString(16).padStart(40, "0"), name: "Contact " + String(i + 1).padStart(2, "0") }));
const blobs = [
  ["review list", encodeContacts(CONTACT_LIST), 1, CONTACT_LIST.length],
  ["empty", encodeContacts([]), 1, 0],
  ["one", encodeContacts([{ address: OTHER, name: "Mi MetaMask" }]), 1, 1],
  ["32 contacts", encodeContacts(full), 1, 32],
  ["33 contacts", encodeContacts([...full, { address: "0x" + "21".padStart(40, "0"), name: "One more" }]), 0, 0],
  ["version 2", encodeContacts([{ address: OTHER, name: "x" }], { version: 2 }), 0, 0],
  ["count above the entries", encodeContacts([{ address: OTHER, name: "x" }], { count: 2 }), 0, 0],
  ["count below the entries", encodeContacts([{ address: OTHER, name: "x" }, { address: USDC, name: "y" }], { count: 1 }), 0, 0],
  ["trailing byte", concatBytes(encodeContacts([{ address: OTHER, name: "x" }]), Uint8Array.of(0)), 0, 0],
  ["truncated", encodeContacts([{ address: OTHER, name: "xyz" }]).slice(0, -1), 0, 0],
  ["repeated address", encodeContacts([{ address: OTHER, name: "x" }, { address: OTHER, name: "y" }]), 0, 0],
  ["repeated name, other case", encodeContacts([{ address: OTHER, name: "Cold" }, { address: USDC, name: "cOLD" }]), 0, 0],
  ["zero address", encodeContacts([{ address: zero, name: "x" }]), 0, 0],
  ["empty name", encodeContacts([{ address: OTHER, name: "" }]), 0, 0],
  ["name of 21", encodeContacts([{ address: OTHER, name: "ABCDEFGHIJ01234567890" }]), 0, 0],
  ["colon in a name", encodeContacts([{ address: OTHER, name: "To: me" }]), 0, 0],
  ["two bytes", Uint8Array.of(1, 0), 1, 0],
  ["one byte", Uint8Array.of(1), 0, 0],
];
lines.push("static const contact_blob_vector CONTACT_BLOB_VECTORS[] = {");
for (const [label, bytes, ok, count] of blobs) lines.push(`  {${cstr(label)}, ${cstr(hex(bytes))}, ${ok}, ${count}u},`);
lines.push("};", "");

lines.push("static const contact_rows_vector CONTACT_ROWS_VECTORS[] = {");
for (const [address, name, replaces] of [[OTHER, "Mi MetaMask", null], [USDC, "ABCDEFGHIJ0123456789", "O'Neil (cold) #2"], [ROUTER, "a", "b"]]) {
  lines.push(`  {${cstr(address.slice(2).toLowerCase())}, ${cstr(name)}, ${replaces === null ? "NULL" : cstr(replaces)}, ${cstr(rowsText(contactRows(address, name, replaces)))}},`);
}
lines.push("};", "");

const counted = [screenCount, msgScreens, typedCount]; // the totals below count the reviews above only
setContacts(CONTACT_LIST);
lines.push(`#define CONTACT_LIST_HEX ${cstr(hex(encodeContacts(CONTACT_LIST)))}`, "");
const withContact = (line) => line.includes("Contact: ");
let contactVectors = 0;
lines.push("static const uop_vector UOP_CONTACT_VECTORS[] = {");
for (const c of cases) { const line = uopLine(...c); if (withContact(line)) { lines.push(line); contactVectors++; } }
lines.push("};", "", "static const msg_vector MSG_CONTACT_VECTORS[] = {");
for (const c of msgCases) { const line = msgLine(...c); if (withContact(line)) { lines.push(line); contactVectors++; } }
lines.push("};", "", "static const typed_vector TYPED_CONTACT_VECTORS[] = {");
for (const c of typedCases) { const line = typedLine(...c); if (withContact(line)) { lines.push(line); contactVectors++; } }
lines.push("};", "", "static const clone_vector BIND_CONTACT_VECTORS[] = {");
for (const pk of [pkA, pkDevice]) {
  const keyHash = publicKeyHash(pk);
  const wallet = cloneAddress(V1.factory, V1.implementation, keyHash);
  const fingerprint = sha256(pk);
  lines.push(`  {${cstr(V1.factory.slice(2).toLowerCase())}, ${cstr(V1.implementation.slice(2).toLowerCase())}, `
    + `${cstr(hex(keyHash))}, ${cstr(wallet.slice(2).toLowerCase())}, ${cstr(hex(bindingDigest(wallet, keyHash)))}, `
    + `${cstr(hex(fingerprint))}, ${cstr(bindText(wallet, V1, fingerprint))}},`);
}
lines.push("};", "");
// SAVE CONTACTS (several at once): 1, 3, 4, 7 and 32 contacts, some replacing a name.
lines.push("static const contact_batch_vector CONTACT_BATCH_VECTORS[] = {");
for (const n of [1, 3, 4, 7, 32]) {
  const entries = full.slice(0, n).map((c, i) => ({ ...c, address: toChecksumAddress(c.address), replaces: i % 4 === 1 ? "Old name " + i : null }));
  const screens = contactsScreens(entries);
  lines.push(`  {${n}u, ${cstr(hex(encodeContacts(entries)))}, ${cstr(entries.map((e) => e.replaces ?? "").join("|"))}, ${screens.length}u, ${cstr(screensText(screens, { icons: true }))}},`);
}
lines.push("};", "");

// An address made to pass for a contact: the same first and last two bytes, another middle.
const SAVED = toChecksumAddress("0x1234" + "ab".repeat(16) + "5678");
const LOOKALIKE_LIST = [{ address: SAVED, name: "Cold storage" }];
setContacts(LOOKALIKE_LIST);
lines.push(`#define LOOKALIKE_LIST_HEX ${cstr(hex(encodeContacts(LOOKALIKE_LIST)))}`, "", "static const uop_vector UOP_LOOKALIKE_VECTORS[] = {");
for (const [label, to] of [
  ["send to a saved contact", SAVED],
  ["send to an address that only looks like the contact", "0x1234" + "cd".repeat(16) + "5678"],
  ["send to an address with the contact's start only", "0x1234" + "cd".repeat(16) + "5679"],
  ["send to an address with the contact's end only", "0x1235" + "cd".repeat(16) + "5678"],
]) {
  lines.push(uopLine("Lookalike: " + label, { ...sepolia, callData: batch(native(to, 10n ** 15n)) }, ok));
  contactVectors++;
}
lines.push("};", "");
setContacts([]);
[screenCount, msgScreens, typedCount] = counted;

const header = `// Generated by BVCC_Quantum_Wallet_Account/tools/gen-firmware-vectors.mjs. Do not edit.
#pragma once
#include <stddef.h>
typedef struct { size_t len; const char *keccak; } keccak_vector; /* input byte i = (7i + 3) mod 256 */
typedef struct { const char *address; const char *checksum; } checksum_vector;
typedef struct {
  const char *factory, *implementation, *key_hash, *wallet, *binding, *fingerprint, *bind_rows;
} clone_vector;
typedef struct {
  const char *label, *request, *key_hash; int blind; int status;
  const char *sender; unsigned account_version, fee_ppm, call_count; unsigned long long nonce;
  const char *max_gas_cost; unsigned long long valid_until;
  const char *user_op_hash, *digest; unsigned screen_count; const char *screens;
} uop_vector;
typedef struct { const char *label, *request; } raw_vector;
typedef struct { const char *label, *request; int status; } raw_status_vector;
typedef struct {
  const char *label, *request; int status; const char *wallet; int mode;
  const char *eip191, *digest; unsigned screen_count; const char *screens;
} msg_vector; /* key A of synthetic-v0.7.json */
typedef struct {
  const char *label, *request; int blind; int status; const char *wallet;
  const char *app_separator, *contents_hash, *app_hash, *digest; unsigned screen_count; const char *screens;
} typed_vector; /* key A of synthetic-v0.7.json; blind: BLIND TYPED DATA on */
typedef struct {
  unsigned long long chain_id; const char *address, *symbol; unsigned decimals; const char *icon; int wraps_native;
} token_vector; /* symbol NULL: not a known token on that chain */
typedef struct {
  unsigned long long chain_id; const char *name, *native, *network_icon, *native_icon;
} chain_icon_vector; /* name NULL: the device does not sign for the chain */
typedef struct { const char *value; unsigned decimals; const char *text; } units_vector;
typedef struct { const char *name; int ok; } contact_name_vector;
typedef struct { const char *label, *blob; int ok; unsigned count; } contact_blob_vector;
typedef struct { const char *address, *name, *replaces, *rows; } contact_rows_vector;
typedef struct { unsigned count; const char *list, *replaces; unsigned screen_count; const char *screens; } contact_batch_vector; /* replaces: names joined by '|', "" for none */
typedef struct { unsigned long long timestamp; const char *text; } utc_vector;

`;
await writeFile(output, header + lines.join("\n") + "\n");
console.log("wrote", cases.length, "UserOperation vectors with", screenCount, "screens,", msgCases.length,
  "message vectors with", msgScreens, "screens,", typedCases.length, "typed-data vectors with", typedCount, "screens,",
  contactVectors, "reviews with", CONTACT_LIST.length, "contacts");
