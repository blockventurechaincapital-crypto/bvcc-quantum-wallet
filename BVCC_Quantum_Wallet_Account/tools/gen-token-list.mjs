// Builds the token list the device names besides the pinned table of eth.js:
//   node tools/gen-token-list.mjs [--from <dir with m1..m4.json, list.json, uniswap.json>]
// writes ../BVCC_Quantum_Wallet_Web/public/tokens.js and
// ../BVCC_Quantum_Signer/src/bvcc_tokens.h.
//
// Candidates: CoinGecko's 1,000 largest coins by market capitalization, plus the wrapped and
// bridged ones of EXTRA_COINS (that ranking leaves them out), at their addresses on Ethereum,
// Arbitrum One, Base, BNB Chain and Polygon. A list like this is not a guarantee that
// a token is worth anything: it only says which contract a name belongs to. So:
//   - symbol(), decimals() and totalSupply() are read from each contract, and what the contract
//     answers is what the device shows; no supply, no entry;
//   - the name has to be printable ASCII with a letter, at most 11 characters;
//   - when several contracts of one chain use a name (here, in the Uniswap default list or on
//     CoinMarketCap), their
//     recent transfers decide: the most used one keeps it if the others are idle, idle ones are
//     left out, and those still in use are shown with the first hex digits of the address,
//     "AERO(9401)", unless CoinGecko's own symbol for one is a name nobody else uses;
//   - a contract that claims the name of a pinned token or of the native coin is left out.
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { NATIVE_SYMBOLS, PINNED_TOKENS, bytesToHex, hexToBytes } from "./bvcc-eth.mjs";

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, "../..");
const from = process.argv.includes("--from") ? process.argv[process.argv.indexOf("--from") + 1] : null;

const CHAINS = new Map([
  [1, { platform: "ethereum", rpc: ["https://ethereum-rpc.publicnode.com", "https://eth.drpc.org"] }],
  [56, { platform: "binance-smart-chain", rpc: ["https://bsc-dataseed.bnbchain.org", "https://bsc-rpc.publicnode.com"] }],
  [137, { platform: "polygon-pos", rpc: ["https://polygon-bor-rpc.publicnode.com", "https://polygon.drpc.org"] }],
  [8453, { platform: "base", rpc: ["https://mainnet.base.org", "https://base-rpc.publicnode.com"] }],
  [42161, { platform: "arbitrum-one", rpc: ["https://arb1.arbitrum.io/rpc", "https://arbitrum-one-rpc.publicnode.com"] }],
]);
// Wrapped and bridged coins, and coins BVCC asked for, by CoinGecko id, with the name to show where the contract's own one
// is taken ("USDC" for Arbitrum's bridged USDC.e) or says less.
const EXTRA_COINS = new Map([
  ["wrapped-steth", null], ["wrapped-eeth", null], ["coinbase-wrapped-btc", null], ["tbtc", null],
  ["coinbase-wrapped-staked-eth", null], ["rocket-pool-eth", null], ["binance-bitcoin", null],
  ["usd-coin-ethereum-bridged", "USDC.e"], ["bridged-usdc-polygon-pos-bridge", "USDC.e"],
  ["purefi", null], // UFI, at BVCC's request (2026-12-15)
]);
// CoinGecko lists wstETH on Ethereum only. Lido's own deployments (docs.lido.fi), read on chain like the rest.
const EXTRA_ADDRESSES = [
  { id: "wrapped-steth", chain: 42161, address: "0x5979d7b546e38e414f7e9822514be443a4800529" },
  { id: "wrapped-steth", chain: 8453, address: "0xc1cba3fcea344f92d9239c08c0568f6f2f0ee452" },
  { id: "wrapped-steth", chain: 137, address: "0x03b54a6e9a984069379fae1a4fc4dbae93b3bccd" },
  { id: "wrapped-steth", chain: 56, address: "0x26c5e01524d2e6280a48f2c50ff6de7e52e9611c" },
  { id: "wrapped-eeth", chain: 42161, address: "0x35751007a407ca6feffe80b3cb397736d2cf4dbe" },
];
// Other contracts with the name of a candidate, from CoinMarketCap (all 1,302 mainnet entries were
// compared with its contract data on 2026-12-14): they compete for the name like the Uniswap list's.
const COINMARKETCAP_RIVALS = [
  [1, "AID", "0x37e8789bb9996cac9156cd5f5fd32599e6b91289"], // AidCoin
  [1, "TON", "0x3361a73262199873b74d6835760a59b8817fa592"], // AT&T Tokenized Stock (Ondo)
  [1, "TON", "0x6a6c2ada3ce053561c2fbc3ee211f23d9b8c520a"], // TON Token
  [1, "EURE", "0x39b8b6385416f4ca36a20319f70d28621895279d"], // Monerium EURe
  [1, "0G", "0x4c1dab3be86347977f3dfc4b9688224ef2272939"], // 0G
  [1, "STAC", "0x9a005c9a89bd72a4bd27721e7a09a3c11d2b03c4"], // StarterCoin
  [1, "TAC", "0xc20d9413bb7c03cb147a5590960ddaf389afaaa4"], // TAC Protocol
  [1, "TREE", "0x77146784315ba81904d654466968e3a7c196d1f3"], // Treehouse
  [1, "MUSD", "0xaca92e438df0b2401ff60da7e4337b687a2435da"], // MetaMask USD
  [1, "MUSD", "0xe2f2a5c287993345a840db3b0845fbc70f5935a5"], // mStable USD
  [56, "PEPE", "0xef00278d7eadf3b2c05267a2f185e468ad7eab7d"], // PepePAD
  [56, "USDF", "0xb3b02e4a9fb2bd28cc2ff97b0ab3f6b3ec1ee9d2"], // Falcon USD
  [56, "USDF", "0x3ab170fb62680b27783fe8090ffea2c15c53e280"], // FolgoryUSD
  [56, "COW", "0x7aaaa5b10f97321345acd76945083141be1c5631"], // COW
  [56, "BRZ", "0x0295afd3d7e86068050d64509e515f2db71b4914"], // Brazilian Digital Token
  [137, "EURE", "0xe0aea583266584dafbb3f9c3211d5588c73fea8d"], // Monerium EURe
  [8453, "AERO", "0x3f5bf3edac59d650d8fdf9657a71f2f904a3a4ee"], // Aero
  [8453, "EUSD", "0x14913815bcfde78baead2111f463d038ac9c2949"], // eUSD
  [8453, "AI", "0x2598c30330d5771ae9f983979209486ae26de875"], // Any Inu
  [42161, "PEPE", "0xef00278d7eadf3b2c05267a2f185e468ad7eab7d"], // PepePAD
  [42161, "PEPE", "0xb85c6fbf780eb913dc34aa0b6f74d1e6a15c356f"], // Arbi Pepe
  [42161, "USDS", "0xd74f5255d557944cf7dd0e45ff521520002d5748"], // Sperax USD
  [42161, "USDS", "0x2ea0be86990e8dac0d09e4316bb92086f304622d"], // TheStandard USD
];
// Recent transfers: blocks per query and queries, within what the public nodes answer.
const ACTIVITY = new Map([
  [1, { span: 5_000, queries: 1, rpc: "https://ethereum-rpc.publicnode.com" }],
  [56, { span: 10_000, queries: 24, rpc: "https://bsc-rpc.publicnode.com" }],
  [137, { span: 10_000, queries: 13, rpc: "https://polygon-bor-rpc.publicnode.com" }],
  [8453, { span: 40_000, queries: 3, rpc: "https://base-rpc.publicnode.com" }],
  [42161, { span: 345_600, queries: 4, rpc: "https://arb1.arbitrum.io/rpc" }],
]);
const IN_USE = 5; // transfers a day
// Logos the firmware has (../BVCC_Logos), by CoinGecko id: every contract of that coin gets it.
const LOGOS = new Map(Object.entries({"chainlink": "link", "uniswap": "uni", "aave": "aave", "pepe": "pepe", "wrapped-steth": "wsteth", "wrapped-eeth": "weeth", "coinbase-wrapped-btc": "cbbtc", "ethena-usde": "usde", "ethena": "ena", "lido-dao": "ldo", "curve-dao-token": "crv", "gmx": "gmx", "pendle": "pendle", "pancakeswap-token": "cake", "morpho": "morpho", "euro-coin": "eurc", "binance-bitcoin": "btcb", "coinbase-wrapped-staked-eth": "cbeth", "rocket-pool-eth": "reth", "tbtc": "tbtc", "usd-coin-ethereum-bridged": "usdc", "bridged-usdc-polygon-pos-bridge": "usdc", "usds": "usds", "tether-gold": "xaut", "ripple-usd": "rlusd", "global-dollar": "usdg", "paypal-usd": "pyusd", "the-open-network": "ton", "usd1-wlfi": "usd1", "shiba-inu": "shib", "crypto-com-chain": "cro", "quant-network": "qnt", "okb": "okb", "leo-token": "leo", "pax-gold": "paxg", "usdd": "usdd", "ondo-finance": "ondo", "sky": "sky", "worldcoin-wld": "wld", "mantle": "mnt", "internet-computer": "icp", "gho": "gho", "render-token": "render", "usual-usd": "usd0", "cosmos": "atom", "true-usd": "tusd", "nexo": "nexo", "injective-protocol": "inj", "layerzero": "zro", "ether-fi": "ethfi", "starknet": "strk", "first-digital-usd": "fdusd", "aero": "aero", "aerodrome-finance": "aerodrome", "olympus": "ohm", "spx6900": "spx", "fetch-ai": "fet", "pudgy-penguins": "pengu", "gnosis": "gno", "world-liberty-financial": "wlfi", "virtual-protocol": "virtual", "bonk": "bonk", "the-graph": "grt", "floki": "floki", "crvusd": "crvusd", "jasmycoin": "jasmy", "ethereum-name-service": "ens", "compound-governance-token": "comp", "trust-wallet-token": "twt", "decentraland": "mana", "axie-infinity": "axs", "frax-usd": "frxusd", "basic-attention-token": "bat", "the-sandbox": "sand", "convex-finance": "cvx", "instadapp": "fluid", "syrup": "syrup", "golem": "glm", "chiliz": "chz", "eigenlayer": "eigen", "1inch": "1inch", "zksync": "zk", "havven": "snx", "immutable-x": "imx", "reserve-rights-token": "rsr", "dola-usd": "dola", "0x": "zrx", "aethir": "ath", "gala": "gala", "agora-dollar": "ausd", "binancecoin": "bnb", "polygon-ecosystem-token": "pol", "purefi": "ufi"}));
const MULTICALL3 = "0xcA11bde05977b3631167028862bE2a173976CA11";
const MAX_NAME = 11; // "1/4 APPROVE " and the name fill the 23 characters of the device's title
// Polygon's native coin also answers as an ERC-20 at this address, but its transfer() wants the
// same amount as msg.value: an ERC-20 send to it never works.
const NOT_ERC20 = new Set(["137:0x0000000000000000000000000000000000001010"]);

const pause = (ms) => new Promise((r) => setTimeout(r, ms));
async function json(url) {
  for (let attempt = 0; ; attempt++) {
    const res = await fetch(url, { signal: AbortSignal.timeout(60_000) }).catch(() => null);
    if (res?.ok) return res.json();
    if (attempt === 6) throw new Error("No answer from " + url);
    await pause(20_000);
  }
}
const read = (name, url) => (from ? JSON.parse(readFileSync(join(from, name), "utf8")) : json(url));

// ── aggregate3 ((address target, bool allowFailure, bytes callData)[]) with 4-byte callData ──
const w = (n) => BigInt(n).toString(16).padStart(64, "0");
function encodeCalls(calls) {
  const tuples = calls.map((c) => w(c.target) + w(1) + w(0x60) + w(4) + c.selector.padEnd(64, "0"));
  const offsets = calls.map((_, i) => w(32 * calls.length + 160 * i));
  return "0x82ad56cb" + w(0x20) + w(calls.length) + offsets.join("") + tuples.join("");
}
function decodeResults(data, count) {
  const b = data.slice(2);
  const at = (byte) => Number(BigInt("0x" + b.slice(byte * 2, byte * 2 + 64)));
  const array = at(0) + 32;
  if (at(array - 32) !== count) throw new Error("Unexpected multicall answer.");
  return Array.from({ length: count }, (_, i) => {
    const t = array + at(array + 32 * i);
    const length = at(t + 64);
    return at(t) === 1 ? b.slice((t + 96) * 2, (t + 96 + length) * 2) : "";
  });
}
async function multicall(chain, calls) {
  for (let attempt = 0; attempt < 8; attempt++) {
    const { rpc } = CHAINS.get(chain);
    try {
      const post = async (method, params) => {
        const res = await fetch(rpc[attempt % rpc.length], { method: "POST", headers: { "content-type": "application/json" },
          body: JSON.stringify({ jsonrpc: "2.0", id: 1, method, params }), signal: AbortSignal.timeout(40_000) });
        const body = await res.json();
        if (typeof body.result !== "string") throw new Error("RPC error");
        return body.result;
      };
      if (Number(await post("eth_chainId", [])) !== chain) throw new Error("Wrong chain");
      return decodeResults(await post("eth_call", [{ to: MULTICALL3, data: encodeCalls(calls) }, "latest"]), calls.length);
    } catch { await pause(1_500); }
  }
  throw new Error("No answer from chain " + chain);
}
const TRANSFER = "0xddf252ad1be2c89b69c2b068fc378daa952ba7f163c4a11628f55a4df523b3ef";
const measured = new Map();
/** Transfers a day of `address`, over the last hours or days its chain's node serves. */
async function transfersPerDay(chain, address) {
  const key = chain + ":" + address;
  if (measured.has(key)) return measured.get(key);
  const { span, queries, rpc } = ACTIVITY.get(chain);
  const call = async (method, params) => {
    for (let attempt = 0; attempt < 8; attempt++) {
      try {
        const res = await fetch(rpc, { method: "POST", headers: { "content-type": "application/json" },
          body: JSON.stringify({ jsonrpc: "2.0", id: 1, method, params }), signal: AbortSignal.timeout(30_000) });
        const body = await res.json();
        if (body.result) return body.result;
        if (/max results|more than \d+ results|too many results|response size/i.test(body.error?.message ?? "")) return null;
      } catch { /* try again */ }
      await pause(1_200);
    }
    throw new Error(`No activity answer for ${key}`);
  };
  const hex = (n) => "0x" + n.toString(16);
  const head = Number((await call("eth_blockNumber", [])));
  const at = async (n) => Number((await call("eth_getBlockByNumber", [hex(n), false])).timestamp);
  let count = 0, done = 0;
  for (; done < queries && count < 2_000; done++) {
    const to = head - done * span;
    const logs = await call("eth_getLogs", [{ address, fromBlock: hex(to - span + 1), toBlock: hex(to), topics: [TRANSFER] }]);
    count += logs ? logs.length : 10_000;
  }
  const perDay = Math.round((count * 86_400) / ((await at(head)) - (await at(head - done * span + 1))));
  measured.set(key, perDay);
  return perDay;
}
function text(h) {
  if (h.length === 64) return new TextDecoder().decode(hexToBytes("0x" + h)).replace(/\0+$/, ""); // bytes32
  if (h.length < 128) return "";
  const length = Number(BigInt("0x" + h.slice(64, 128)));
  return length > 64 ? "" : new TextDecoder().decode(hexToBytes("0x" + h.slice(128, 128 + 2 * length)));
}

// ── Candidates, and what each contract answers ───────────────────────────────
const markets = [];
for (const page of [1, 2, 3, 4]) {
  markets.push(...await read(`m${page}.json`,
    `https://api.coingecko.com/api/v3/coins/markets?vs_currency=usd&order=market_cap_desc&per_page=250&page=${page}`));
  if (!from) await pause(8_000);
}
const platforms = new Map((await read("list.json", "https://api.coingecko.com/api/v3/coins/list?include_platform=true"))
  .map((c) => [c.id, c.platforms ?? {}]));
const uniswap = await read("uniswap.json", "https://tokens.uniswap.org");
if (markets.length !== 1000) throw new Error("Expected 1,000 coins, got " + markets.length);

const pinned = new Set(PINNED_TOKENS.flatMap((t) => t.chains.map((c) => c + ":" + t.address)));
const reserved = new Set(PINNED_TOKENS.flatMap((t) => t.chains.map((c) => c + ":" + t.symbol.toUpperCase()))
  .concat([...CHAINS.keys()].flatMap((c) => ["ETH", "USDC", "USDT", "DAI", "WETH", "WBTC", NATIVE_SYMBOLS.get(c)].map((s) => c + ":" + s))));
const rows = [];
const seen = new Set(pinned);
const candidate = (chain, address, listed, as = null, id = null) => {
  if (!/^0x[0-9a-f]{40}$/.test(address) || seen.has(chain + ":" + address)) return;
  seen.add(chain + ":" + address);
  rows.push({ chain, address, listed, as, logo: LOGOS.get(id) ?? null });
};
for (const coin of markets) {
  for (const [chain, { platform }] of CHAINS) {
    candidate(chain, (platforms.get(coin.id)?.[platform] ?? "").toLowerCase(), String(coin.symbol).toUpperCase(), null, coin.id);
  }
}
for (const [id, as] of EXTRA_COINS) {
  if (!platforms.has(id)) throw new Error("CoinGecko has no " + id);
  for (const [chain, { platform }] of CHAINS) candidate(chain, (platforms.get(id)[platform] ?? "").toLowerCase(), "", as, id);
}
for (const { id, chain, address } of EXTRA_ADDRESSES) candidate(chain, address, "", EXTRA_COINS.get(id), id);
for (const chain of CHAINS.keys()) {
  const mine = rows.filter((r) => r.chain === chain);
  for (let i = 0; i < mine.length; i += 60) {
    const part = mine.slice(i, i + 60);
    const out = await multicall(chain, part.flatMap((r) => ["95d89b41", "313ce567", "18160ddd"].map((selector) => ({ target: r.address, selector }))));
    part.forEach((r, k) => {
      r.symbol = text(out[3 * k]);
      r.decimals = out[3 * k + 1].length >= 64 ? Number(BigInt("0x" + out[3 * k + 1].slice(0, 64))) : -1;
      r.supply = out[3 * k + 2].length >= 64 ? BigInt("0x" + out[3 * k + 2].slice(0, 64)) : 0n;
    });
  }
}

// ── Names ────────────────────────────────────────────────────────────────────
const dropped = [];
const drop = (r, why) => { dropped.push(`${r.chain} ${r.address} ${JSON.stringify(r.symbol)}: ${why}`); return false; };
const printable = (s) => /^[!-'*-~]+$/.test(s) && /[A-Za-z]/.test(s); // no spaces or parentheses
let kept = rows.filter((r) => {
  if (NOT_ERC20.has(r.chain + ":" + r.address)) return drop(r, "not a working ERC-20");
  if (r.supply === 0n) return drop(r, "no supply");
  if (!(r.decimals >= 0 && r.decimals <= 30)) return drop(r, "decimals");
  if (!printable(r.symbol)) return drop(r, "not a printable ASCII name");
  return true;
});
const others = new Map(); // chain:NAME -> addresses in the Uniswap list
for (const t of uniswap.tokens) {
  const key = t.chainId + ":" + t.symbol.toUpperCase();
  others.set(key, (others.get(key) ?? new Set()).add(t.address.toLowerCase()));
}
for (const [chain, name, address] of COINMARKETCAP_RIVALS) {
  const key = chain + ":" + name;
  others.set(key, (others.get(key) ?? new Set()).add(address));
}
const nameKey = (r) => r.chain + ":" + r.name.toUpperCase();
const claims = () => {
  const m = new Map();
  for (const r of kept) m.set(nameKey(r), (m.get(nameKey(r)) ?? 0) + 1);
  return m;
};
for (const r of kept) r.name = r.as ?? r.symbol;
// A contract with another token's name: CoinGecko's own symbol for it, if nobody else uses that.
let count = claims();
const rivals = (r) => [...(others.get(nameKey(r)) ?? [])].filter((a) => a !== r.address);
for (const r of kept.filter((x) => count.get(nameKey(x)) > 1 && x.listed && x.listed !== x.symbol.toUpperCase() && printable(x.listed))) {
  const key = r.chain + ":" + r.listed;
  if (!count.has(key) && !reserved.has(key) && !others.has(key)) r.name = r.listed;
}
kept = kept.filter((r) => !reserved.has(nameKey(r)) || drop(r, "claims the name of a pinned token or of the native coin"));
count = claims();
const report = [];
for (const key of new Set(kept.filter((r) => count.get(nameKey(r)) > 1 || rivals(r).length).map(nameKey))) {
  const mine = kept.filter((r) => nameKey(r) === key);
  const addresses = new Set(mine.flatMap((r) => [r.address, ...rivals(r)]));
  const uses = [];
  for (const address of addresses) uses.push({ address, perDay: await transfersPerDay(mine[0].chain, address) });
  uses.sort((x, y) => y.perDay - x.perDay);
  // A rival that is not a candidate itself counts if it has a twentieth of the first one's use.
  const active = uses.filter((u) => u.perDay >= IN_USE
    && (mine.some((r) => r.address === u.address) || u.perDay >= uses[0].perDay / 20));
  for (const r of mine) {
    const own = uses.find((u) => u.address === r.address);
    if (own.perDay === 0 || (own !== uses[0] && own.perDay < IN_USE)) r.idle = true;
    else if (active.length > 1) r.suffix = true;
  }
  report.push(`${key}: ` + uses.map((u) => {
    const r = mine.find((x) => x.address === u.address);
    return `${u.address.slice(0, 8)} ${u.perDay}/day ${!r ? "(not a candidate)" : r.idle ? "left out" : r.suffix ? "with its address" : "keeps the name"}`;
  }).join(", "));
}
kept = kept.filter((r) => !r.idle || drop(r, "old contract of that name, no longer used"));
for (const r of kept.filter((x) => x.suffix)) {
  const digits = Math.min(4, MAX_NAME - 2 - r.name.length); // "MORPHO(40b)"
  r.name += "(" + r.address.slice(2, 2 + Math.max(2, digits)) + ")";
}
kept = kept.filter((r) => r.name.length <= MAX_NAME || drop(r, "name too long"));
const final = new Set();
for (const r of kept) {
  if (final.has(nameKey(r))) throw new Error("Two tokens named " + nameKey(r));
  final.add(nameKey(r));
}
kept.sort((a, b) => a.chain - b.chain || (a.address < b.address ? -1 : 1));

// ── Output ───────────────────────────────────────────────────────────────────
const date = new Date().toISOString().slice(0, 10);
const head = `Generated by tools/gen-token-list.mjs on ${date}: do not edit. ${kept.length} tokens.`;
const js = [`// ${head}`,
  "// CoinGecko's 1,000 largest coins and the main wrapped ones, on the device's five mainnets; names and",
  "// decimals as each contract answers them. A name in this list says which contract it is, not",
  "// that the token is worth anything. \"NAME(1a2b)\": several contracts in use share the name.",
  "/** [address, name, decimals, logo?] by chain, sorted by address: the firmware's src/bvcc_tokens.h. */",
  "export const LISTED_TOKENS = Object.freeze({"];
const c = ["#pragma once", `// ${head}`,
  "// The same entries as LISTED_TOKENS in the console's public/tokens.js (the host tests compare",
  "// them one by one), sorted by chain and address for the binary search in bvcc_eth.c.",
  "typedef struct {", "    uint32_t chain;", "    uint8_t address[20];", "    uint8_t decimals;", "    uint8_t icon; /* BVCC_ICON_*, 0 for none */", `    char symbol[${MAX_NAME + 1}];`,
  "} listed_token;", "", "static const listed_token LISTED_TOKENS[] = {"];
for (const chain of CHAINS.keys()) {
  js.push(`  ${chain}: [`);
  for (const r of kept.filter((x) => x.chain === chain)) {
    js.push(`    [${JSON.stringify(r.address)}, ${JSON.stringify(r.name)}, ${r.decimals}${r.logo ? ", " + JSON.stringify(r.logo) : ""}],`);
    c.push(`    {${chain}u, {${[...hexToBytes(r.address)].map((b) => "0x" + bytesToHex(Uint8Array.of(b)).slice(2)).join(", ")}}, ${r.decimals}, ${r.logo ? "BVCC_ICON_" + r.logo.toUpperCase() : "0"}, ${JSON.stringify(r.name)}},`);
  }
  js.push("  ],");
}
js.push("});", "");
c.push("};", "");
writeFileSync(join(root, "BVCC_Quantum_Wallet_Web/public/tokens.js"), js.join("\n"));
writeFileSync(join(root, "BVCC_Quantum_Signer/src/bvcc_tokens.h"), c.join("\n"));
console.log(`${rows.length} candidates, ${kept.length} kept, ${kept.filter((r) => r.suffix).length} shown with part of their address`);
console.log("Same name, by recent transfers:\n  " + report.join("\n  "));
console.log("Dropped:\n  " + dropped.join("\n  "));
console.log("Renamed:\n  " + kept.filter((r) => r.name !== r.symbol).map((r) => `${r.chain} ${r.address} ${r.symbol} -> ${r.name}`).join("\n  "));
