// A minimal WalletConnect test dApp for Arbitrum Sepolia (no public test dApp lists chain
// 421614). It connects to the dashboard over WalletConnect, sends the requests a dApp sends
// (Sign-In with Ethereum, personal_sign, Permit2 and EIP-2612 permits, other typed data,
// transactions) and checks every signature on chain: isValidSignature (ERC-1271), viem's
// verifier, and an eth_call of permit() on the real Permit2 and USDC contracts.
//
// It reuses the dashboard's packages (@walletconnect/sign-client browser bundle, viem); set
// BVCC_DASHBOARD_DIR if the dashboard is not at ../../../../Desktop/bvcc_wallet.
//
// Usage: node tools/wc-test-dapp/server.mjs   then open http://localhost:4180
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { fileURLToPath } from "node:url";

const PORT = 4180;
const HOSTS = new Set(["localhost:" + PORT, "127.0.0.1:" + PORT]);
const HERE = new URL("./", import.meta.url);
const DASH = process.env.BVCC_DASHBOARD_DIR ?? fileURLToPath(new URL("../../../../Desktop/bvcc_wallet/", import.meta.url));
const viem = await import(new URL("node_modules/viem/_esm/index.js", "file://" + DASH.replace(/\/?$/, "/")).href);
const { arbitrumSepolia } = await import(new URL("node_modules/viem/_esm/chains/index.js", "file://" + DASH.replace(/\/?$/, "/")).href);

const RPC = process.env.BVCC_RPC ?? "https://sepolia-rollup.arbitrum.io/rpc";
const client = viem.createPublicClient({ chain: arbitrumSepolia, transport: viem.http(RPC, { timeout: 60_000 }) });
const PERMIT2 = "0x000000000022D473030F116dDEE9F6B43aC78BA3";
const USDC = "0x75faf114eafb1BDbe2F0316DF893fd58CE46AA4d";
const ROUTER = "0x101F443B4d1b059569D643917553c771E1b9663E";
const MAGIC = "0x1626ba7e";
const ABI = viem.parseAbi([
  "function isValidSignature(bytes32 hash, bytes signature) view returns (bytes4)",
  "function allowance(address owner, address token, address spender) view returns (uint160 amount, uint48 expiration, uint48 nonce)",
  "struct PermitDetails { address token; uint160 amount; uint48 expiration; uint48 nonce; }",
  "struct PermitSingle { PermitDetails details; address spender; uint256 sigDeadline; }",
  "function permit(address owner, PermitSingle permitSingle, bytes signature)",
  "function nonces(address owner) view returns (uint256)",
  "function name() view returns (string)",
  "function version() view returns (string)",
  "function balanceOf(address owner) view returns (uint256)",
]);
const USDC_PERMIT_ABI = viem.parseAbi([
  "function permit(address owner, address spender, uint256 value, uint256 deadline, bytes signature)",
]);

const json = (response, status, body) => {
  const text = JSON.stringify(body, (_, v) => (typeof v === "bigint" ? v.toString() : v), 1);
  response.writeHead(status, { "Content-Type": "application/json; charset=utf-8" }).end(text);
};
const reason = (e) => (e?.shortMessage ?? e?.message ?? String(e)).replace(/\s*\n\s*/g, " ").slice(0, 300);

async function state(owner) {
  const [block, [, , permit2Nonce], usdcNonce, usdcName, usdcVersion, usdc, eth] = await Promise.all([
    client.getBlock(),
    client.readContract({ address: PERMIT2, abi: ABI, functionName: "allowance", args: [owner, USDC, ROUTER] }),
    client.readContract({ address: USDC, abi: ABI, functionName: "nonces", args: [owner] }),
    client.readContract({ address: USDC, abi: ABI, functionName: "name" }),
    client.readContract({ address: USDC, abi: ABI, functionName: "version" }),
    client.readContract({ address: USDC, abi: ABI, functionName: "balanceOf", args: [owner] }),
    client.getBalance({ address: owner }),
  ]);
  return {
    chainId: arbitrumSepolia.id, now: Number(block.timestamp), permit2: PERMIT2, usdc: USDC, router: ROUTER,
    permit2Nonce, usdcNonce, usdcName, usdcVersion, balances: { eth: viem.formatEther(eth), usdc: viem.formatUnits(usdc, 6) },
  };
}

async function erc1271(address, hash, signature) {
  try {
    const result = await client.readContract({ address, abi: ABI, functionName: "isValidSignature", args: [hash, signature] });
    return { result, valid: result === MAGIC };
  } catch (e) {
    return { result: null, valid: false, error: reason(e) };
  }
}

async function verify(body) {
  const { kind, address, signature } = body;
  if (!viem.isAddress(address) || !viem.isHex(signature)) throw new Error("address and signature required");
  if (kind === "message") {
    const message = { raw: body.message };
    const hash = viem.hashMessage(message);
    const viemCheck = await client.verifyMessage({ address, message, signature }).catch((e) => reason(e));
    return { kind, hash, signatureBytes: (signature.length - 2) / 2, isValidSignature: await erc1271(address, hash, signature), viemVerifyMessage: viemCheck };
  }
  if (kind === "typed") {
    const td = body.typedData;
    const hash = viem.hashTypedData(td);
    const out = {
      kind, primaryType: td.primaryType, hash, signatureBytes: (signature.length - 2) / 2,
      isValidSignature: await erc1271(address, hash, signature),
      viemVerifyTypedData: await client.verifyTypedData({ address, ...td, signature }).catch((e) => reason(e)),
    };
    // The real contracts the permits are for, called (not sent) from an unrelated account.
    const caller = "0x000000000000000000000000000000000000dEaD";
    if (td.primaryType === "PermitSingle") {
      const m = td.message;
      const permitSingle = {
        details: { token: m.details.token, amount: BigInt(m.details.amount), expiration: Number(m.details.expiration), nonce: Number(m.details.nonce) },
        spender: m.spender, sigDeadline: BigInt(m.sigDeadline),
      };
      out.permit2PermitCall = await client.simulateContract({ address: PERMIT2, abi: ABI, functionName: "permit", args: [address, permitSingle, signature], account: caller })
        .then(() => "accepted by Permit2 (eth_call)").catch((e) => "reverted: " + reason(e));
    }
    if (td.primaryType === "Permit") {
      const m = td.message;
      out.usdcPermitCall = await client.simulateContract({ address: td.domain.verifyingContract, abi: USDC_PERMIT_ABI, functionName: "permit",
        args: [m.owner, m.spender, BigInt(m.value), BigInt(m.deadline), signature], account: caller })
        .then(() => "accepted by the token (eth_call)").catch((e) => "reverted: " + reason(e));
    }
    return out;
  }
  throw new Error("unknown kind");
}

async function receipt(hash) {
  const r = await client.getTransactionReceipt({ hash });
  return { status: r.status, block: Number(r.blockNumber), gasUsed: r.gasUsed, from: r.from, to: r.to };
}

const files = new Map([
  ["/", ["index.html", "text/html; charset=utf-8"]],
  ["/app.js", ["app.js", "text/javascript; charset=utf-8"]],
]);

createServer(async (request, response) => {
  response.setHeader("Cache-Control", "no-store");
  response.setHeader("X-Content-Type-Options", "nosniff");
  if (!HOSTS.has(request.headers.host)) return response.writeHead(403).end();
  const url = new URL(request.url, "http://" + request.headers.host);
  try {
    if (request.method === "GET" && url.pathname === "/sign-client.js") {
      const body = await readFile(new URL("node_modules/@walletconnect/sign-client/dist/index.umd.js", "file://" + DASH.replace(/\/?$/, "/")));
      return response.writeHead(200, { "Content-Type": "text/javascript; charset=utf-8" }).end(body);
    }
    if (request.method === "GET" && files.has(url.pathname)) {
      const [name, type] = files.get(url.pathname);
      if (url.pathname === "/") {
        response.setHeader("Content-Security-Policy", "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
          + "connect-src 'self' https: wss:; frame-src https:; img-src 'self' data: https:; base-uri 'none'; form-action 'none'");
      }
      return response.writeHead(200, { "Content-Type": type }).end(await readFile(new URL(name, HERE)));
    }
    if (request.method === "GET" && url.pathname === "/state") return json(response, 200, await state(url.searchParams.get("owner")));
    if (request.method === "GET" && url.pathname === "/receipt") return json(response, 200, await receipt(url.searchParams.get("hash")));
    if (request.method === "POST" && url.pathname === "/verify") {
      let raw = "";
      for await (const chunk of request) {
        raw += chunk;
        if (raw.length > 200_000) throw new Error("body too large");
      }
      return json(response, 200, await verify(JSON.parse(raw)));
    }
    response.writeHead(404).end();
  } catch (e) {
    json(response, 500, { error: reason(e) });
  }
}).listen(PORT, "127.0.0.1", () => console.log("BVCC WalletConnect test dApp (Arbitrum Sepolia) at http://localhost:" + PORT));
