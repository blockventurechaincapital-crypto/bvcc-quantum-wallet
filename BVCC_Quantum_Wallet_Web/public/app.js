import { FIRMWARE_VERSION, WIRE_PREFIX, firmwareCompatible, toHex } from "./protocol.js";
import { DEVICE_PORT_FILTERS, WalletError, WalletSerial, isDevicePort } from "./serial.js";
import { publicKeyFingerprint, verifyOnchainSignature } from "./verify.js";
import {
  QUANTUM_FACTORY, QUANTUM_LOGIC, MAX_SIGN_MESSAGE_BYTES, bytesToHex, messageScreens, packMessageRequest,
  reviewMessageRequest, screensText, setContacts,
} from "./eth.js";
import {
  MAX_FILE_BYTES, bindingPreview, bindingRecord, parseDeployment, parseUserOpRequest, signedUserOpFileName,
  signedUserOpRecord, userOpPreview,
} from "./onchain.js";

const element = (id) => document.getElementById(id);
const ui = {
  connect: element("connect-wallet"),
  disconnect: element("disconnect-wallet"),
  connection: element("connection-state"),
  device: element("device-state"),
  firmware: element("firmware-version"),
  deviceGuidance: element("device-guidance"),
  identity: element("identity-status"),
  fingerprint: element("fingerprint"),
  key: element("public-key"),
  keyHex: element("public-key-hex"),
  copyKey: element("copy-key"),
  form: element("sign-form"),
  message: element("message"),
  count: element("byte-count"),
  messageError: element("message-error"),
  sign: element("sign-request"),
  signGuidance: element("sign-guidance"),
  notice: element("notice"),
  title: element("notice-title"),
  detail: element("notice-detail"),
  record: element("signed-record"),
  recordJson: element("record-json"),
  copyRecord: element("copy-record"),
  copyFeedback: element("copy-feedback"),
  log: element("serial-log"),
  logEntries: element("log-entries"),
  emptyLog: element("empty-log"),
  clearLog: element("clear-log"),
  deploymentJson: element("deployment-json"),
  deploymentFile: element("deployment-file"),
  loadDeployment: element("load-deployment"),
  deploymentError: element("deployment-error"),
  bindFacts: element("bind-facts"),
  bindNetwork: element("bind-network"),
  bindFactory: element("bind-factory"),
  bindImplementation: element("bind-implementation"),
  bindAccount: element("bind-account"),
  bindWallet: element("bind-wallet"),
  bindRequest: element("bind-request"),
  bindGuidance: element("bind-guidance"),
  bindingRecord: element("binding-record"),
  bindingJson: element("binding-json"),
  copyBinding: element("copy-binding"),
  saveBinding: element("save-binding"),
  requestJson: element("request-json"),
  requestFile: element("request-file"),
  loadRequest: element("load-request"),
  requestError: element("request-error"),
  uopScreens: element("uop-screens"),
  uopWarning: element("uop-warning"),
  uopRequest: element("uop-request"),
  uopGuidance: element("uop-guidance"),
  useropRecord: element("userop-record"),
  useropJson: element("userop-json"),
  copyUserop: element("copy-userop"),
  saveUserop: element("save-userop"),
  onchainNotice: element("onchain-notice"),
  onchainTitle: element("onchain-title"),
  onchainDetail: element("onchain-detail"),
};
const SUPPORTED = window.isSecureContext && "serial" in navigator && Boolean(crypto.subtle);
const ENCODER = new TextEncoder();
const LOG_LIMIT = 100;
const clock = new Intl.DateTimeFormat("en-GB", { timeStyle: "medium", hour12: false });
const STATES = {
  STARTING: ["Starting", "Wait for the wallet to finish starting."],
  READY: ["Ready", "Review signing requests on the touchscreen."],
  PENDING: ["Approval pending", "Review the full message on the wallet."],
  RESULT: ["Result on wallet", "Tap DONE on the wallet to enable another request."],
  LOCKED: ["Locked", "Follow the touchscreen instructions to unlock the wallet."],
  FAILED: ["Device error", "Check the error shown on the wallet touchscreen."],
  PIN_REQUIRED: ["PIN required", "Enter your PIN on the wallet touchscreen."],
  PIN_EXHAUSTED: ["Vault locked", "The wallet reports that all PIN attempts are exhausted."],
  PIN_SETUP: ["PIN setup", "Follow the PIN setup screen on the wallet."],
  SETUP: ["Wallet setup", "Follow the setup screen on the wallet."],
  MENU: ["Menu open", "Close the menu on the wallet to sign requests."],
  CHECKING: ["Checking state", "Waiting for a fresh device status."],
};
const KEY_STATES = new Set(["READY", "PENDING", "RESULT", "MENU"]);
const SIGN_FAILURES = {
  REJECTED: "Request rejected",
  TIMEOUT: "Approval expired",
  NO_RESPONSE: "Wallet response timed out",
  PROTOCOL: "Serial response discarded",
  VERIFY_FAILED: "Signature verification failed",
};
const REQUEST_TYPES = new Set(["sign", "bind", "uop"]);

let connection = null;
let operation = null;
let device = null;
let identity = null;
let notice = null;
let verifiedRecord = "";
let onchainNotice = null;
let bindingText = "";
let userOpText = "";
let userOpFile = "";

function setText(target, text) {
  if (target.textContent !== text) target.textContent = text;
}

// The wallet's review screens, rebuilt only when they change. Text nodes only.
let shownScreens = null;
function renderScreens(container, screens) {
  const key = screens ? JSON.stringify(screens) : "";
  if (key === shownScreens) return;
  shownScreens = key;
  container.replaceChildren();
  container.hidden = !screens;
  for (const screen of screens ?? []) {
    const figure = document.createElement("figure");
    figure.className = "device-screen";
    const title = document.createElement("figcaption");
    title.textContent = screen.title;
    const body = document.createElement("div");
    body.className = "device-rows";
    for (const row of screen.rows) {
      const line = document.createElement("span");
      line.textContent = row.text;
      if (row.warn) line.className = "warn";
      else if (row.text.endsWith(":")) line.className = "label";
      body.append(line);
    }
    figure.append(title, body);
    container.append(figure);
  }
}

function log(direction, text) {
  const follow = ui.log.scrollHeight - ui.log.scrollTop - ui.log.clientHeight < 16;
  const entry = document.createElement("li");
  const now = new Date();
  const time = document.createElement("time");
  time.dateTime = now.toISOString();
  time.textContent = clock.format(now);
  const marker = document.createElement("span");
  marker.className = "log-direction";
  marker.textContent = direction;
  const detail = document.createElement("span");
  detail.textContent = text;
  entry.append(time, marker, detail);
  ui.logEntries.append(entry);
  if (ui.logEntries.childElementCount > LOG_LIMIT) ui.logEntries.firstElementChild.remove();
  ui.clearLog.disabled = false;
  ui.emptyLog.hidden = true;
  if (follow) ui.log.scrollTop = ui.log.scrollHeight;
}

function firmwareSupported(info) {
  return info && !info.legacy && firmwareCompatible(info.version);
}

function signGuidance() {
  if (!connection) return "Connect your wallet to begin.";
  if (!device) return "Detecting wallet firmware.";
  if (!firmwareSupported(device)) return "Signing requires V" + FIRMWARE_VERSION + " firmware.";
  if (device.state !== "READY") return STATES[device.state][1];
  if (!identity) return "Waiting for the wallet public key.";
  return "Physical approval required.";
}

function readyToSign() {
  return !operation && firmwareSupported(device) && device.state === "READY" && identity != null;
}

function deploymentState() {
  const text = ui.deploymentJson.value;
  if (!text.trim()) return {};
  try {
    const deployment = parseDeployment(text);
    return {
      deployment, preview: identity ? bindingPreview(deployment, identity.key, identity.fingerprint) : null,
    };
  } catch (error) {
    return { error: error.message };
  }
}

function userOpState() {
  const text = ui.requestJson.value;
  if (!text.trim()) return {};
  try {
    const request = parseUserOpRequest(text);
    if (!identity) return { request };
    return { request, preview: userOpPreview(request, identity.key, Math.floor(Date.now() / 1000), { blind: device?.blind === true }) };
  } catch (error) {
    return { error: error.message };
  }
}

function onchainGuidance(state, missing, ready) {
  if (!readyToSign()) return operation && REQUEST_TYPES.has(operation.type) ? "Waiting for the wallet." : signGuidance();
  if (state.error || (!state.deployment && !state.request)) return missing;
  if (state.preview?.blocked) return state.preview.blocked;
  return ready;
}

function renderOnchain() {
  const dep = deploymentState();
  ui.deploymentJson.readOnly = operation?.type === "bind";
  ui.deploymentError.hidden = !dep.error;
  setText(ui.deploymentError, dep.error ?? "");
  ui.bindFacts.hidden = !dep.deployment;
  if (dep.deployment) {
    setText(ui.bindNetwork, dep.deployment.chainName + " (" + dep.deployment.chainId + ")");
    setText(ui.bindFactory, dep.deployment.factory);
    setText(ui.bindImplementation, dep.deployment.implementation);
    setText(ui.bindAccount, dep.deployment.account);
    setText(ui.bindWallet, dep.preview?.wallet ?? "Computed once the wallet key is read");
  }
  ui.bindRequest.disabled = !readyToSign() || !dep.preview;
  setText(ui.bindGuidance, onchainGuidance(dep, "Load the deployment file.",
    "The wallet shows this address. Approve only if it matches."));
  ui.bindingRecord.hidden = !bindingText;
  setText(ui.bindingJson, bindingText);

  const op = userOpState();
  ui.requestJson.readOnly = operation?.type === "uop";
  ui.requestError.hidden = !op.error;
  setText(ui.requestError, op.error ?? "");
  renderScreens(ui.uopScreens, op.preview?.screens);
  const warning = op.preview?.blocked || op.preview?.warning || "";
  ui.uopWarning.hidden = !warning;
  setText(ui.uopWarning, warning);
  ui.uopRequest.disabled = !readyToSign() || !op.preview || Boolean(op.preview.blocked);
  setText(ui.uopGuidance, onchainGuidance(op, "Load a request file.",
    "Compare every wallet screen with the preview, tap NEXT through them, then hold APPROVE."));
  ui.useropRecord.hidden = !userOpText;
  setText(ui.useropJson, userOpText);

  ui.onchainNotice.hidden = !onchainNotice;
  if (onchainNotice) {
    ui.onchainNotice.dataset.kind = onchainNotice.kind;
    setText(ui.onchainTitle, onchainNotice.title);
    setText(ui.onchainDetail, onchainNotice.detail);
  }
}

function render() {
  const opening = operation?.type === "connect";
  const closing = operation?.type === "disconnect";
  const connected = Boolean(connection) && !opening;
  ui.connect.hidden = connected;
  ui.connect.disabled = !SUPPORTED || Boolean(connection) || opening || closing;
  setText(ui.connect, opening ? "Connecting…" : "Connect wallet");
  ui.disconnect.hidden = !connected;
  ui.connection.dataset.state = opening || closing ? "busy" : connected ? "active" : "offline";
  setText(ui.connection, opening ? "Connecting" : closing ? "Disconnecting" : connected ? "Connected" : "Disconnected");

  const [label, guidance] = device ? STATES[device.state] : [
    opening ? "Detecting" : "Disconnected",
    SUPPORTED ? "Select the CH340 serial port in the browser picker."
      : "Open this loopback address in desktop Chrome or Edge to use Web Serial.",
  ];
  setText(ui.device, label);
  setText(ui.firmware, device ? "v" + device.version : "—");
  setText(ui.deviceGuidance, device && !firmwareSupported(device)
    ? "Firmware detected. This console requires V" + FIRMWARE_VERSION + "." : guidance);
  ui.identity.dataset.state = identity ? "match" : "waiting";
  setText(ui.identity, identity ? "Read" : "Waiting");
  setText(ui.fingerprint, identity?.fingerprint ?? "—");
  ui.key.hidden = !identity;
  setText(ui.keyHex, identity?.hex ?? "");

  const invalid = messageError(ui.message.value);
  const showError = Boolean(ui.message.value && invalid);
  ui.message.setAttribute("aria-invalid", String(showError));
  ui.messageError.hidden = !showError;
  setText(ui.messageError, showError ? invalid : "");
  setText(ui.count, ENCODER.encode(ui.message.value).length + " / " + MAX_SIGN_MESSAGE_BYTES + " bytes");
  ui.message.readOnly = operation?.type === "sign";
  ui.sign.disabled = !readyToSign() || Boolean(invalid);
  setText(ui.signGuidance, signGuidance());

  ui.notice.hidden = !notice;
  if (notice) {
    ui.notice.dataset.kind = notice.kind;
    setText(ui.title, notice.title);
    setText(ui.detail, notice.detail);
  }
  ui.record.hidden = !verifiedRecord;
  setText(ui.recordJson, verifiedRecord);
  renderOnchain();
}

function showOnchainNotice(kind, title, detail) {
  onchainNotice = { kind, title, detail };
  render();
}

function showNotice(kind, title, detail) {
  notice = { kind, title, detail };
  render();
}

function begin(type) {
  const job = { type };
  operation = job;
  render();
  return job;
}

function finish(job) {
  if (operation === job) operation = null;
  render();
}

function clearSessionData() {
  setContacts([]);
  device = null;
  identity = null;
  verifiedRecord = "";
  bindingText = "";
  userOpText = "";
  ui.key.open = false;
  ui.record.open = false;
}

function linkLost(wallet) {
  if (connection !== wallet) return;
  connection = null;
  operation = null;
  clearSessionData();
  showNotice("error", "Wallet disconnected", "Reconnect the USB cable and select the serial port again.");
}

async function applyInfo(wallet, next) {
  if (connection !== wallet) return;
  if (device?.state !== next.state) log("SYS", "Wallet state: " + STATES[next.state][0] + ".");
  device = next;
  if (!firmwareSupported(next) || !KEY_STATES.has(next.state)) identity = null;
  render();
  if (identity || !firmwareSupported(next) || !KEY_STATES.has(next.state)) return;

  try {
    const key = await wallet.publicKey();
    const fingerprint = await publicKeyFingerprint(key);
    if (connection !== wallet) return;
    identity = { key, fingerprint, hex: toHex(key) };
    log("SYS", "Public key read. Compare its fingerprint with SETTINGS > INFO on the wallet.");
    // The wallet's contacts (1.3.3), so the previews show "Contact: <name>" where the wallet will.
    try {
      setContacts(await wallet.contacts());
    } catch {
      setContacts([]);
    }
  } catch (error) {
    if (connection !== wallet) return;
    log("SYS", "Public key retrieval failed.");
    if (error.code !== "NO_KEY") {
      showNotice("error", "Public key unavailable", "Check the wallet screen and USB connection.");
    }
  }
}

async function connect() {
  if (!SUPPORTED || connection || operation) return;
  notice = null;
  const job = begin("connect");
  let wallet;
  try {
    const port = await navigator.serial.requestPort({ filters: [...DEVICE_PORT_FILTERS] });
    if (!isDevicePort(port.getInfo())) {
      throw new WalletError("PORT", "Select the wallet's USB serial port (WCH CH340, or USB JTAG/serial on the ESP32-S3).");
    }
    wallet = new WalletSerial(port, { log, onLost: linkLost });
    connection = wallet;
    await wallet.open();
    await applyInfo(wallet, await wallet.detect());
  } catch (error) {
    if (wallet && connection !== wallet) return;
    if (wallet) {
      connection = null;
      await wallet.close().catch(() => {});
    }
    clearSessionData();
    if (error.name === "NotFoundError") {
      log("SYS", "Serial port selection cancelled.");
    } else {
      const detail = error instanceof WalletError ? error.message
        : "Check the USB cable and close any application using the port, including Arduino Serial Monitor.";
      showNotice("error", "Could not connect", detail);
    }
  } finally {
    finish(job);
  }
}

async function disconnect() {
  const wallet = connection;
  if (!wallet || operation?.type === "disconnect" || operation?.type === "connect") return;
  const pending = REQUEST_TYPES.has(operation?.type) || device?.state === "PENDING";
  connection = null;
  clearSessionData();
  const job = begin("disconnect");
  try {
    await wallet.close();
    log("SYS", "USB serial closed.");
    const detail = pending
      ? "If a request is still visible on the wallet, reject it on the touchscreen or let it expire."
      : "Connect again to start a new session.";
    showNotice("info", "Wallet disconnected", detail);
  } catch {
    showNotice("error", "USB port close failed", "Reconnect the cable before starting a new session.");
  } finally {
    finish(job);
  }
}

async function refresh() {
  const wallet = connection;
  if (!wallet || operation) return;
  const job = begin("refresh");
  try {
    await applyInfo(wallet, await wallet.info({ legacy: device?.legacy, quiet: true }));
  } catch {
    if (connection === wallet && device) {
      device = { ...device, state: "CHECKING" };
      identity = null;
    }
  } finally {
    finish(job);
  }
}

/** personal_sign messages: 1 to 1,024 bytes of any text. */
function messageError(message) {
  const length = ENCODER.encode(message).length;
  if (!length) return "Enter a message.";
  return length > MAX_SIGN_MESSAGE_BYTES ? "At most 1,024 bytes." : "";
}

/**
 * Signs a personal_sign message for this key's wallet on Arbitrum Sepolia (ERC-1271 /
 * ERC-7739, the same request the dashboard sends for a dApp sign-in). The wallet shows the
 * text; the console checks the signature against the digest it computed itself.
 */
async function sign(event) {
  event.preventDefault();
  const message = ui.message.value;
  if (!readyToSign() || messageError(message)) return;
  const wallet = connection;
  const { key, hex, fingerprint } = identity;
  const version = device.version;
  verifiedRecord = "";
  ui.record.open = false;
  const request = {
    kind: "BVCC-MSG-v1", chainId: 421614, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
    message: bytesToHex(ENCODER.encode(message)),
  };
  const review = reviewMessageRequest(request, key);
  const job = begin("sign");
  log("SYS", "The wallet will show:\n" + screensText(messageScreens(review)));
  showNotice("info", "Sending signature request", "Wait for the request to appear on the wallet.");
  try {
    const { requestId, signature } = await wallet.signMessage(packMessageRequest(request), {
      wallet: review.wallet, digest: bytesToHex(review.digest),
    }, (progress) => {
      if (connection !== wallet) return;
      device = { ...device, state: "PENDING" };
      const detail = progress === "HOLD_REQUIRED"
        ? "Hold APPROVE for at least 0.3 seconds and release."
        : "Review the message, then hold APPROVE for 0.3 seconds or tap REJECT.";
      showNotice("info", "Confirm on the wallet", detail);
    });
    if (connection !== wallet) return;
    if (!verifyOnchainSignature(key, review.digest, signature)) {
      throw new WalletError("VERIFY_FAILED", "The signature could not be verified against this message and test key.");
    }
    verifiedRecord = JSON.stringify({
      algorithm: "ML-DSA-65",
      protocol: WIRE_PREFIX.trimEnd(),
      firmware: version,
      requestId,
      kind: "personal_sign (ERC-1271 / ERC-7739, v1.0 account)",
      chainId: request.chainId,
      wallet: review.wallet,
      message,
      messageHex: request.message,
      eip191Hash: bytesToHex(review.eip191),
      signedDigest: bytesToHex(review.digest),
      publicKeySha256: fingerprint,
      publicKeyHex: hex,
      erc1271Signature: "0x" + toHex(signature),
      check: "wallet.isValidSignature(eip191Hash, erc1271Signature) == 0x1626ba7e",
    }, null, 2);
    log("SYS", "ML-DSA-65 signature verified in the browser.");
    showNotice("success", "Signature verified", "The signature matches the message and this key's wallet.");
  } catch (error) {
    if (connection !== wallet) return;
    const title = SIGN_FAILURES[error.code] ?? "Signature request failed";
    const detail = error instanceof WalletError ? error.message : "The browser could not verify the signature.";
    log("SYS", title + ".");
    showNotice(error.code === "REJECTED" || error.code === "TIMEOUT" ? "info" : "error", title, detail);
  } finally {
    if (connection === wallet) {
      device = { ...device, state: "CHECKING" };
      finish(job);
      void refresh();
    }
  }
}

function approvalProgress(wallet, detail) {
  return (progress) => {
    if (connection !== wallet) return;
    device = { ...device, state: "PENDING" };
    showOnchainNotice("info", "Confirm on the wallet", progress === "HOLD_REQUIRED"
      ? "Hold APPROVE for at least 0.3 seconds and release." : detail);
  };
}

function onchainFailure(error) {
  const title = SIGN_FAILURES[error.code] ?? "Request failed";
  const detail = error instanceof WalletError ? error.message : "The browser could not verify the signature.";
  log("SYS", title + ".");
  showOnchainNotice(error.code === "REJECTED" || error.code === "TIMEOUT" ? "info" : "error", title, detail);
}

function afterRequest(wallet, job) {
  if (connection !== wallet) return;
  device = { ...device, state: "CHECKING" };
  finish(job);
  void refresh();
}

async function bindWallet() {
  const { deployment, preview } = deploymentState();
  if (!readyToSign() || !preview) return;
  const wallet = connection;
  const { key, fingerprint } = identity;
  const firmware = device.version;
  bindingText = "";
  const job = begin("bind");
  showOnchainNotice("info", "Sending wallet binding", "Wait for CREATE WALLET on the wallet.");
  try {
    const { signature } = await wallet.bind(deployment.factory, deployment.implementation,
      { wallet: preview.wallet, publicKeyHash: preview.publicKeyHash },
      approvalProgress(wallet, "Check wallet, factory, account and key, then hold APPROVE or tap REJECT."));
    if (connection !== wallet) return;
    if (!verifyOnchainSignature(key, preview.digest, signature)) {
      throw new WalletError("VERIFY_FAILED", "The binding signature does not verify for this wallet and test key.");
    }
    bindingText = JSON.stringify(bindingRecord({ deployment, preview, publicKey: key, fingerprint, firmware, signature }), null, 1);
    log("SYS", "Wallet binding verified in the browser.");
    showOnchainNotice("success", "Wallet binding verified",
      "Save wallet-binding.json for the RegisterKey and CreateWallet scripts.");
  } catch (error) {
    if (connection !== wallet) return;
    onchainFailure(error);
  } finally {
    afterRequest(wallet, job);
  }
}

async function signUserOperation() {
  const { request, preview } = userOpState();
  if (!readyToSign() || !preview || preview.blocked) return;
  const wallet = connection;
  const { key } = identity;
  const firmware = device.version;
  userOpText = "";
  const job = begin("uop");
  const pages = preview.screens.length;
  showOnchainNotice("info", "Sending UserOperation", "Wait for " + preview.screens[0].title + " on the wallet.");
  try {
    const { signature } = await wallet.signUserOp(preview.packed, preview.expected,
      approvalProgress(wallet, "Compare each of the " + pages + " screens with the preview and tap NEXT; on "
        + pages + "/" + pages + " SUMMARY hold APPROVE, or tap REJECT."));
    if (connection !== wallet) return;
    if (!verifyOnchainSignature(key, preview.review.digest, signature)) {
      throw new WalletError("VERIFY_FAILED", "The UserOperation signature does not verify for this request and test key.");
    }
    userOpText = JSON.stringify(signedUserOpRecord(request, preview, signature, firmware), null, 1);
    userOpFile = signedUserOpFileName(request);
    log("SYS", "UserOperation signature verified in the browser.");
    showOnchainNotice("success", "UserOperation signature verified",
      "Save " + userOpFile + " for the CheckRejections and SubmitUserOp scripts.");
  } catch (error) {
    if (connection !== wallet) return;
    onchainFailure(error);
  } finally {
    afterRequest(wallet, job);
  }
}

async function loadFile(input, target, clear) {
  const file = input.files?.[0];
  input.value = "";
  if (!file) return;
  if (file.size > MAX_FILE_BYTES) {
    showOnchainNotice("error", "File too large", "Load the JSON file written by the script.");
    return;
  }
  target.value = await file.text();
  clear();
  render();
}

function save(name, text) {
  if (!text) return;
  const url = URL.createObjectURL(new Blob([text + "\n"], { type: "application/json" }));
  const link = document.createElement("a");
  link.href = url;
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
  log("SYS", name + " saved.");
}

async function copy(text, label) {
  if (!text) return;
  try {
    await navigator.clipboard.writeText(text);
    setText(ui.copyFeedback, label + " copied.");
    log("SYS", label + " copied.");
  } catch {
    setText(ui.copyFeedback, "Clipboard unavailable. Select and copy the displayed text.");
    log("SYS", "Clipboard unavailable. Select and copy the displayed text.");
  }
}

ui.connect.addEventListener("click", connect);
ui.disconnect.addEventListener("click", disconnect);
ui.form.addEventListener("submit", sign);
ui.message.addEventListener("input", render);
ui.copyKey.addEventListener("click", () => void copy(identity?.hex, "Public key"));
ui.copyRecord.addEventListener("click", () => void copy(verifiedRecord, "Verified record"));
const clearBinding = () => { bindingText = ""; };
const clearUserOp = () => { userOpText = ""; };
ui.deploymentJson.addEventListener("input", () => { clearBinding(); render(); });
ui.requestJson.addEventListener("input", () => { clearUserOp(); render(); });
ui.loadDeployment.addEventListener("click", () => ui.deploymentFile.click());
ui.loadRequest.addEventListener("click", () => ui.requestFile.click());
ui.deploymentFile.addEventListener("change", () => void loadFile(ui.deploymentFile, ui.deploymentJson, clearBinding));
ui.requestFile.addEventListener("change", () => void loadFile(ui.requestFile, ui.requestJson, clearUserOp));
ui.bindRequest.addEventListener("click", () => void bindWallet());
ui.uopRequest.addEventListener("click", () => void signUserOperation());
ui.copyBinding.addEventListener("click", () => void copy(bindingText, "Wallet binding"));
ui.copyUserop.addEventListener("click", () => void copy(userOpText, "Signed UserOperation"));
ui.saveBinding.addEventListener("click", () => save("wallet-binding.json", bindingText));
ui.saveUserop.addEventListener("click", () => save(userOpFile, userOpText));
ui.clearLog.addEventListener("click", () => {
  ui.logEntries.replaceChildren();
  ui.clearLog.disabled = true;
  ui.emptyLog.hidden = false;
  setText(ui.emptyLog, "Serial activity cleared.");
});
setInterval(() => void refresh(), 2500);
render();
