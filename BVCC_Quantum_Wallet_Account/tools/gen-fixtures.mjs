// Generates test/fixtures/synthetic-v0.7.json: two synthetic ML-DSA-65 identities
// (deterministic seeds, test only, never used on a device), the binding and
// UserOperation digests for the fixed test addresses, and deterministic
// signatures with the context "BVCC-QW-v1".
//
// Usage: node tools/gen-fixtures.mjs <path to @noble/post-quantum/ml-dsa.js> [output]
import { createHash } from "node:crypto";
import { writeFile } from "node:fs/promises";
import { pathToFileURL } from "node:url";
import {
  CONTEXT, ENTRY_POINT_V09, PERMIT2_ADDRESS, PERMIT2_SINGLE_TYPE, PERMIT_2612_TYPE, bindingDigest, bytesToHex,
  cloneAddress, contentsNameOf, domainSeparator, eip191Hash, encodeExecuteSingle, encodeTypedDataSignature, encodeUserOpSignature,
  hexToBytes, keccak256, packUints, permit2612Hash, permit2SingleHash, personalSignDigest, publicKeyHash,
  typedDataHash, typedDataSignDigest, userOpHash, userOperationDigest,
} from "./bvcc-eth.mjs";

const [mldsaPath, output = "test/fixtures/synthetic-v0.7.json"] = process.argv.slice(2);
if (!mldsaPath) throw new Error("Pass the path to @noble/post-quantum/ml-dsa.js.");
const { ml_dsa65 } = await import(pathToFileURL(mldsaPath).href);

const CHAIN_ID = 31337;
const ADDRESSES = {
  keyFactory: "0x00000000000000000000000000000000b0cc0001",
  signerVerifier: "0x00000000000000000000000000000000b0cc0002",
  implementation: "0x00000000000000000000000000000000b0cc0003",
  factory: "0x00000000000000000000000000000000b0cc0004",
  recipient: "0x000000000000000000000000000000000000cafe",
  implementationV08: "0x00000000000000000000000000000000b0cc0005",
  factoryV08: "0x00000000000000000000000000000000b0cc0006",
  implementationV10: "0x00000000000000000000000000000000b0cc0007",
  factoryV10: "0x00000000000000000000000000000000b0cc0008",
  factoryV10Other: "0x00000000000000000000000000000000b0cc0009",
};
const SIGN_OPTS = { context: CONTEXT, extraEntropy: false };

function identity(label) {
  const seed = createHash("sha256").update("BVCC V0.7 synthetic key " + label).digest();
  const { publicKey, secretKey } = ml_dsa65.keygen(new Uint8Array(seed));
  const keyHash = publicKeyHash(publicKey);
  return {
    label, seed: bytesToHex(seed), publicKey, secretKey, keyHash,
    wallet: cloneAddress(ADDRESSES.factory, ADDRESSES.implementation, keyHash),
  };
}

function sign(secretKey, digest) {
  const signature = ml_dsa65.sign(digest, secretKey, SIGN_OPTS);
  if (signature.length !== 3309) throw new Error("Unexpected signature length.");
  return signature;
}

function verify(publicKey, digest, signature) {
  return ml_dsa65.verify(signature, digest, publicKey, { context: CONTEXT });
}

const a = identity("A");
const b = identity("B");

const bindA = bindingDigest(a.wallet, a.keyHash);
const otherWallet = cloneAddress(ADDRESSES.factory, ADDRESSES.implementation, keccak256(new TextEncoder().encode("other")));
const bindAOther = bindingDigest(otherWallet, a.keyHash);
const binding = {
  digest: bytesToHex(bindA),
  signatureA: bytesToHex(sign(a.secretKey, bindA)),
  signatureB: bytesToHex(sign(b.secretKey, bindA)),
  otherWallet,
  otherWalletDigest: bytesToHex(bindAOther),
  signatureAForOtherWallet: bytesToHex(sign(a.secretKey, bindAOther)),
  digestB: bytesToHex(bindingDigest(b.wallet, b.keyHash)),
  signatureBOwn: bytesToHex(sign(b.secretKey, bindingDigest(b.wallet, b.keyHash))),
};

const op = {
  sender: a.wallet,
  nonce: 0n,
  initCode: "0x",
  callData: encodeExecuteSingle(ADDRESSES.recipient, 10n ** 16n),
  accountGasLimits: packUints(4_500_000n, 100_000n),
  preVerificationGas: 100_000n,
  gasFees: packUints(1_000_000_000n, 2_000_000_000n),
  paymasterAndData: "0x",
};
const validUntil = 1_800_003_600n;
const opHash = userOpHash(op, CHAIN_ID);
const opDigest = userOperationDigest(opHash, validUntil);
const opSigA = sign(a.secretKey, opDigest);
const opSigB = sign(b.secretKey, opDigest);
// Same operation with a verificationGasLimit too small for ML-DSA: must fail as AA23
// (verifier out of gas, surfaced as a revert), never as AA24.
const lowGasOp = { ...op, accountGasLimits: packUints(3_000_000n, 100_000n) };
const lowGasHash = userOpHash(lowGasOp, CHAIN_ID);
const lowGasSig = sign(a.secretKey, userOperationDigest(lowGasHash, validUntil));
// Fee tests (test pair 0x…b0cc0005 / 0x…b0cc0006): key A's wallet, its binding, and a
// 1 ETH native send whose recipient must receive 1 ETH minus 0.05 %.
const walletV08 = cloneAddress(ADDRESSES.factoryV08, ADDRESSES.implementationV08, a.keyHash);
const bindV08 = bindingDigest(walletV08, a.keyHash);
const opV08 = { ...op, sender: walletV08, callData: encodeExecuteSingle(ADDRESSES.recipient, 10n ** 18n) };
const opV08Hash = userOpHash(opV08, CHAIN_ID);
const opV08Sig = sign(a.secretKey, userOperationDigest(opV08Hash, validUntil));
// ERC-1271 tests (test pair 0x…b0cc0007 / 0x…b0cc0008): key A's and key B's wallets, key A's
// wallet under a second factory (cross-account replay), a sign-in message, a Permit2
// PermitSingle and an EIP-2612 Permit, each signed as the device will sign it.
const walletV10A = cloneAddress(ADDRESSES.factoryV10, ADDRESSES.implementationV10, a.keyHash);
const walletV10B = cloneAddress(ADDRESSES.factoryV10, ADDRESSES.implementationV10, b.keyHash);
const walletV10AOther = cloneAddress(ADDRESSES.factoryV10Other, ADDRESSES.implementationV10, a.keyHash);
const siwe = new TextEncoder().encode(
  "app.example wants you to sign in with your Ethereum account:\n" + walletV10A + "\n\nSign in to the test dApp.\n\n"
  + "URI: https://app.example\nVersion: 1\nChain ID: " + CHAIN_ID + "\nNonce: 32891756\nIssued At: 2027-01-15T08:00:00Z");
const personalDigest = personalSignDigest(CHAIN_ID, walletV10A, siwe);
const p2 = { token: "0x00000000000000000000000000000000000c0de1", amount: 25_000_000n, expiration: 1_800_086_400n,
  nonce: 0n, spender: "0x101f443b4d1b059569d643917553c771e1b9663e", sigDeadline: 1_800_003_600n };
const p2Separator = domainSeparator({ name: "Permit2", chainId: CHAIN_ID, verifyingContract: PERMIT2_ADDRESS });
const p2Contents = permit2SingleHash(p2);
const p2Digest = typedDataSignDigest({ chainId: CHAIN_ID, wallet: walletV10A, appSeparator: p2Separator,
  contentsName: "PermitSingle", contentsType: PERMIT2_SINGLE_TYPE, contentsHash: p2Contents });
const p2612 = { owner: walletV10A, spender: "0x101f443b4d1b059569d643917553c771e1b9663e", value: 10_000_000n,
  nonce: 0n, deadline: 1_800_003_600n };
const p2612Domain = { name: "USD Coin", version: "2", chainId: CHAIN_ID, verifyingContract: "0x00000000000000000000000000000000000c0de1" };
const p2612Separator = domainSeparator(p2612Domain);
const p2612Contents = permit2612Hash(p2612);
const p2612Digest = typedDataSignDigest({ chainId: CHAIN_ID, wallet: walletV10A, appSeparator: p2612Separator,
  contentsName: "Permit", contentsType: PERMIT_2612_TYPE, contentsHash: p2612Contents });
// Typed data the device does not decode, signed blind (BLIND TYPED DATA, kind 4): a nested type and
// a domain with every field, salt included. The account checks only the ERC-7739 envelope.
const blindDomain = { name: "Test Exchange", version: "3", chainId: CHAIN_ID, verifyingContract: "0x00000000000000000000000000000000000c0de2",
  salt: keccak256(new TextEncoder().encode("BVCC blind typed salt")) };
const blindType = "Order(Item[] items,address owner,uint256 deadline)Item(address token,uint256 amount)";
const blindSeparator = domainSeparator(blindDomain);
const blindContents = keccak256(new TextEncoder().encode("BVCC blind typed contents"));
const blindDigest = typedDataSignDigest({ chainId: CHAIN_ID, wallet: walletV10A, appSeparator: blindSeparator,
  contentsName: contentsNameOf(blindType), contentsType: blindType, contentsHash: blindContents });
const opV10 = { ...op, sender: walletV10A, callData: encodeExecuteSingle(ADDRESSES.recipient, 10n ** 18n) };
const opV10Hash = userOpHash(opV10, CHAIN_ID);
const opV10Digest = userOperationDigest(opV10Hash, validUntil);
const opV10Sig = sign(a.secretKey, opV10Digest);
const dummyDigest = keccak256(new TextEncoder().encode("BVCC-QW gas estimation dummy"));
const dummy = sign(b.secretKey, dummyDigest);

for (const [label, ok] of [
  ["A binding", verify(a.publicKey, bindA, hexToBytes(binding.signatureA))],
  ["A user operation", verify(a.publicKey, opDigest, opSigA)],
  ["B signature under A", !verify(a.publicKey, opDigest, opSigB)],
]) if (!ok) throw new Error("Self-check failed: " + label);

const fixture = {
  description: "Synthetic ML-DSA-65 identities for BVCC Quantum Wallet V0.7 tests. Deterministic test seeds; never load them on a device.",
  generator: "tools/gen-fixtures.mjs with @noble/post-quantum 0.7.1 (deterministic signing)",
  context: bytesToHex(CONTEXT),
  chainId: CHAIN_ID,
  entryPoint: ENTRY_POINT_V09,
  ...ADDRESSES,
  keyA: { seed: a.seed, publicKey: bytesToHex(a.publicKey), publicKeyHash: bytesToHex(a.keyHash), wallet: a.wallet },
  keyB: { seed: b.seed, publicKey: bytesToHex(b.publicKey), publicKeyHash: bytesToHex(b.keyHash), wallet: b.wallet },
  binding,
  userOp: {
    sender: op.sender,
    nonce: 0,
    callData: bytesToHex(op.callData),
    accountGasLimits: bytesToHex(op.accountGasLimits),
    preVerificationGas: 100000,
    gasFees: bytesToHex(op.gasFees),
    validUntil: Number(validUntil),
    userOpHash: bytesToHex(opHash),
    digest: bytesToHex(opDigest),
    signatureA: bytesToHex(opSigA),
    signatureB: bytesToHex(opSigB),
    userOpSignatureA: bytesToHex(encodeUserOpSignature(validUntil, opSigA)),
    userOpSignatureB: bytesToHex(encodeUserOpSignature(validUntil, opSigB)),
  },
  userOpLowGas: {
    accountGasLimits: bytesToHex(lowGasOp.accountGasLimits),
    userOpHash: bytesToHex(lowGasHash),
    userOpSignatureA: bytesToHex(encodeUserOpSignature(validUntil, lowGasSig)),
  },
  dummy: { digest: bytesToHex(dummyDigest), signatureB: bytesToHex(dummy) },
  v10: {
    walletA: walletV10A,
    walletB: walletV10B,
    walletAOtherFactory: walletV10AOther,
    bindingSignatureA: bytesToHex(sign(a.secretKey, bindingDigest(walletV10A, a.keyHash))),
    bindingSignatureB: bytesToHex(sign(b.secretKey, bindingDigest(walletV10B, b.keyHash))),
    bindingSignatureAOtherFactory: bytesToHex(sign(a.secretKey, bindingDigest(walletV10AOther, a.keyHash))),
    personal: {
      message: new TextDecoder().decode(siwe),
      hash: bytesToHex(eip191Hash(siwe)),
      digestA: bytesToHex(personalDigest),
      signatureA: bytesToHex(sign(a.secretKey, personalDigest)),
      signatureB: bytesToHex(sign(b.secretKey, personalDigest)),
      rawHashSignatureA: bytesToHex(sign(a.secretKey, eip191Hash(siwe))),
    },
    permit2: {
      ...Object.fromEntries(Object.entries(p2).map(([k, v]) => [k, typeof v === "bigint" ? v.toString() : v])),
      verifyingContract: PERMIT2_ADDRESS,
      appSeparator: bytesToHex(p2Separator),
      contentsHash: bytesToHex(p2Contents),
      hash: bytesToHex(typedDataHash(p2Separator, p2Contents)),
      digestA: bytesToHex(p2Digest),
      signatureA: bytesToHex(encodeTypedDataSignature(sign(a.secretKey, p2Digest), p2Separator, p2Contents, PERMIT2_SINGLE_TYPE)),
    },
    permit2612: {
      ...Object.fromEntries(Object.entries(p2612).map(([k, v]) => [k, typeof v === "bigint" ? v.toString() : v])),
      ...p2612Domain,
      appSeparator: bytesToHex(p2612Separator),
      contentsHash: bytesToHex(p2612Contents),
      hash: bytesToHex(typedDataHash(p2612Separator, p2612Contents)),
      digestA: bytesToHex(p2612Digest),
      signatureA: bytesToHex(encodeTypedDataSignature(sign(a.secretKey, p2612Digest), p2612Separator, p2612Contents, PERMIT_2612_TYPE)),
    },
    blindTyped: {
      ...blindDomain, salt: bytesToHex(blindDomain.salt), contentsType: blindType,
      appSeparator: bytesToHex(blindSeparator),
      contentsHash: bytesToHex(blindContents),
      hash: bytesToHex(typedDataHash(blindSeparator, blindContents)),
      digestA: bytesToHex(blindDigest),
      signatureA: bytesToHex(encodeTypedDataSignature(sign(a.secretKey, blindDigest), blindSeparator, blindContents, blindType)),
    },
    userOp: {
      callData: bytesToHex(opV10.callData),
      userOpHash: bytesToHex(opV10Hash),
      digest: bytesToHex(opV10Digest),
      userOpSignatureA: bytesToHex(encodeUserOpSignature(validUntil, opV10Sig)),
      mldsaSignatureA: bytesToHex(opV10Sig),
    },
  },
  v08: {
    walletA: walletV08,
    bindingDigestA: bytesToHex(bindV08),
    bindingSignatureA: bytesToHex(sign(a.secretKey, bindV08)),
    userOp: {
      callData: bytesToHex(opV08.callData),
      userOpHash: bytesToHex(opV08Hash),
      userOpSignatureA: bytesToHex(encodeUserOpSignature(validUntil, opV08Sig)),
    },
  },
};
await writeFile(output, JSON.stringify(fixture, null, 1) + "\n");
console.log("wallet A", a.wallet, "userOpHash", bytesToHex(opHash));
