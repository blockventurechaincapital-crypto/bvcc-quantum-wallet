// BVCC WalletConnect test dApp: the requests a dApp sends, on Arbitrum Sepolia, each
// signature checked on chain by server.mjs (/verify).
const { SignClient } = window["@walletconnect/sign-client"];
const CHAIN = "eip155:421614";
const CHAIN_ID = 421614;
const WETH = "0x980B62Da83eFf3D4576C647993b0c1D7faf17c73";
const DEAD = "0x000000000000000000000000000000000000dEaD";
const METHODS = ["personal_sign", "eth_signTypedData_v4", "eth_sendTransaction"];
const $ = (id) => document.getElementById(id);
const buttons = () => [...document.querySelectorAll("button[data-test]")];

let client = null;
let session = null;
let address = null;

function log(title, data, ok) {
  const text = typeof data === "string" ? data : JSON.stringify(data, null, 1);
  const mark = ok === true ? "PASS " : ok === false ? "FAIL " : "";
  const line = `[${new Date().toLocaleTimeString()}] ${mark}${title}\n${text}\n\n`;
  $("log").textContent = line + $("log").textContent;
}

const hexOf = (text) => "0x" + [...new TextEncoder().encode(text)].map((b) => b.toString(16).padStart(2, "0")).join("");
const word = (v) => BigInt(v).toString(16).padStart(64, "0");
const post = (path, body) => fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) }).then((r) => r.json());
const state = () => fetch("/state?owner=" + address).then((r) => r.json());

function setSession(s) {
  session = s;
  address = s ? s.namespaces.eip155.accounts.find((a) => a.startsWith(CHAIN + ":"))?.split(":")[2] ?? null : null;
  const ready = !!(session && address);
  for (const b of buttons()) b.disabled = !ready;
  $("disconnect").disabled = !session;
  $("status").textContent = ready ? `Connected: ${address} on Arbitrum Sepolia (${s.peer.metadata.name})`
    : session ? "Connected, but the wallet did not approve Arbitrum Sepolia." : "Not connected.";
  if (ready) state().then((s2) => log("wallet state", s2));
}

async function init() {
  const projectId = $("project").value.trim();
  if (!projectId) throw new Error("Enter a WalletConnect project ID.");
  localStorage.setItem("bvcc-test-dapp-project", projectId);
  if (client) return client;
  client = await SignClient.init({
    projectId,
    metadata: { name: "BVCC test dApp", description: "WalletConnect test dApp for Arbitrum Sepolia", url: location.origin, icons: [] },
  });
  client.on("session_delete", () => setSession(null));
  client.on("session_expire", () => setSession(null));
  return client;
}

async function connect() {
  await init();
  const { uri, approval } = await client.connect({
    optionalNamespaces: { eip155: { chains: [CHAIN], methods: METHODS, events: ["chainChanged", "accountsChanged"] } },
  });
  $("uri").value = uri ?? "";
  $("copy").disabled = !uri;
  log("pairing URI ready", "Paste it in the dashboard's WalletConnect field.");
  const s = await approval();
  setSession(s);
  $("uri").value = "";
  $("copy").disabled = true;
}

const request = (method, params) => client.request({ topic: session.topic, chainId: CHAIN, request: { method, params } });

async function signMessage(title, text) {
  const message = hexOf(text);
  log(title + ": requested", text);
  const signature = await request("personal_sign", [message, address]);
  const v = await post("/verify", { kind: "message", address, message, signature });
  log(title + ": verified on chain", v, v.isValidSignature?.valid === true && v.viemVerifyMessage === true);
}

async function signTyped(title, typedData, expectRefusal = false) {
  log(title + ": requested", typedData);
  let signature;
  try {
    signature = await request("eth_signTypedData_v4", [address, JSON.stringify(typedData)]);
  } catch (e) {
    log(title + ": wallet answered with an error", String(e?.message ?? e), expectRefusal);
    return;
  }
  if (expectRefusal) log(title + ": the wallet signed it", signature, false);
  const v = await post("/verify", { kind: "typed", address, typedData, signature });
  const contractOk = (v.permit2PermitCall ?? v.usdcPermitCall ?? "accepted").startsWith("accepted");
  log(title + ": verified on chain", v, v.isValidSignature?.valid === true && v.viemVerifyTypedData === true && contractOk);
}

async function sendTx(title, tx) {
  log(title + ": requested", tx);
  const hash = await request("eth_sendTransaction", [{ from: address, ...tx }]);
  log(title + ": transaction hash", hash);
  for (let i = 0; i < 40; i++) {
    await new Promise((r) => setTimeout(r, 3000));
    const r = await fetch("/receipt?hash=" + hash).then((x) => x.json());
    if (!r.error) {
      log(title + ": receipt", r, r.status === "success");
      return;
    }
  }
  log(title + ": no receipt after 2 minutes", hash, false);
}

const TESTS = {
  async siwe() {
    const nonce = Math.random().toString(36).slice(2, 10);
    await signMessage("Sign-In with Ethereum", `${location.host} wants you to sign in with your Ethereum account:\n${address}\n\n`
      + `Sign in to the BVCC test dApp.\n\nURI: ${location.origin}\nVersion: 1\nChain ID: ${CHAIN_ID}\nNonce: ${nonce}\nIssued At: ${new Date().toISOString()}`);
  },
  async message() {
    await signMessage("personal_sign", "Hello BVCC");
  },
  async permit2() {
    const s = await state();
    await signTyped("Permit2 PermitSingle", {
      domain: { name: "Permit2", chainId: CHAIN_ID, verifyingContract: s.permit2 },
      types: {
        EIP712Domain: [{ name: "name", type: "string" }, { name: "chainId", type: "uint256" }, { name: "verifyingContract", type: "address" }],
        PermitSingle: [{ name: "details", type: "PermitDetails" }, { name: "spender", type: "address" }, { name: "sigDeadline", type: "uint256" }],
        PermitDetails: [{ name: "token", type: "address" }, { name: "amount", type: "uint160" }, { name: "expiration", type: "uint48" }, { name: "nonce", type: "uint48" }],
      },
      primaryType: "PermitSingle",
      message: {
        details: { token: s.usdc, amount: "1000000", expiration: String(s.now + 30 * 86400), nonce: String(s.permit2Nonce) },
        spender: s.router, sigDeadline: String(s.now + 1800),
      },
    });
  },
  async permit2612() {
    const s = await state();
    await signTyped("EIP-2612 Permit", {
      domain: { name: s.usdcName, version: s.usdcVersion, chainId: CHAIN_ID, verifyingContract: s.usdc },
      types: {
        EIP712Domain: [{ name: "name", type: "string" }, { name: "version", type: "string" }, { name: "chainId", type: "uint256" }, { name: "verifyingContract", type: "address" }],
        Permit: [{ name: "owner", type: "address" }, { name: "spender", type: "address" }, { name: "value", type: "uint256" }, { name: "nonce", type: "uint256" }, { name: "deadline", type: "uint256" }],
      },
      primaryType: "Permit",
      message: { owner: address, spender: s.router, value: "1000000", nonce: String(s.usdcNonce), deadline: String(s.now + 1800) },
    });
  },
  async mail() {
    await signTyped("Other typed data (Mail)", {
      domain: { name: "Ether Mail", version: "1", chainId: CHAIN_ID, verifyingContract: "0xCcCCccccCCCCcCCCCCCcCcCccCcCCCcCcccccccC" },
      types: {
        EIP712Domain: [{ name: "name", type: "string" }, { name: "version", type: "string" }, { name: "chainId", type: "uint256" }, { name: "verifyingContract", type: "address" }],
        Person: [{ name: "name", type: "string" }, { name: "wallet", type: "address" }],
        Mail: [{ name: "from", type: "Person" }, { name: "to", type: "Person" }, { name: "contents", type: "string" }],
      },
      primaryType: "Mail",
      message: { from: { name: "Cow", wallet: address }, to: { name: "Bob", wallet: DEAD }, contents: "Hello, Bob!" },
    }, true);
  },
  async usdcTransfer() {
    const s = await state();
    await sendTx("USDC transfer", { to: s.usdc, value: "0x0", data: "0xa9059cbb" + word(DEAD) + word(100000n) });
  },
  async wethDeposit() {
    await sendTx("WETH deposit", { to: WETH, value: "0x" + (10n ** 13n).toString(16), data: "0xd0e30db0" });
  },
};

function guard(fn) {
  return async (...args) => {
    try {
      await fn(...args);
    } catch (e) {
      log("error", String(e?.message ?? e), false);
    }
  };
}

$("project").value = localStorage.getItem("bvcc-test-dapp-project") ?? "";
$("connect").addEventListener("click", guard(connect));
$("copy").addEventListener("click", () => navigator.clipboard.writeText($("uri").value));
$("disconnect").addEventListener("click", guard(async () => {
  if (session) await client.disconnect({ topic: session.topic, reason: { code: 6000, message: "User disconnected" } });
  setSession(null);
}));
for (const b of buttons()) b.addEventListener("click", guard(() => TESTS[b.dataset.test]()));

// Reopen the last session of this page, if the relay still has it.
if ($("project").value) {
  guard(async () => {
    await init();
    const last = client.session.getAll().filter((s) => s.namespaces.eip155).at(-1);
    if (last) setSession(last);
  })();
}
