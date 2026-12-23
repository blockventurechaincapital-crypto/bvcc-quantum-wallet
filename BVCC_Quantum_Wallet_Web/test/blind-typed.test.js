import assert from "node:assert/strict";
import test from "node:test";
import {
  QUANTUM_FACTORY, QUANTUM_LOGIC, TYPED_KIND, UOP_STATUS, bytesToHex, contentsNameOf, encodeEip712Type, packTypedRequest,
  reviewTypedRequest, typedScreens,
} from "../public/eth.js";

const key = new Uint8Array(1952).fill(7);
// What app.aave.com asked a BVCC wallet to sign for a CoW adapter order (2026-12-18).
const ORDER = "AdapterOrderSig(address instance,address sellToken,address buyToken,uint256 sellAmount,uint256 buyAmount,bytes32 kind,uint32 validTo,bytes32 appData)";
const aave = {
  kind: "BVCC-TYPED-v1", typedKind: TYPED_KIND.BLIND, chainId: 42161, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
  domain: { name: "AaveV3AdapterV3Factory", version: "1", chainId: 42161, verifyingContract: "0xd2cc30cb0e77b80a34b879ccb6da67799e4ecd83" },
  contentsType: ORDER, contentsHash: "0x17fb469cf5411df1af5547b25df64a1cfd5dabae20f2690b7be9d9b508b38f91",
};
const text = (s) => s.rows.map((r) => (r.warn ? "! " : "") + r.text).join("\n");

test("blind typed data needs BLIND TYPED DATA on", () => {
  assert.throws(() => reviewTypedRequest(aave, key), (e) => e.status === UOP_STATUS.BLIND_TYPED);
  const r = reviewTypedRequest(aave, key, { blindTyped: true });
  // viem hashTypedData of the dApp's own data, which the dashboard compares before it asks the device
  assert.equal(bytesToHex(r.appHash), "0xa834aff02507214709115adb714da383253353f6609e2a0f7946462aed054549");
  const [first, summary] = typedScreens(r);
  assert.equal(first.title, "1/2 BLIND TYPED DATA");
  assert.equal(text(first), "! NOT DECODED: blind typed data is on\nApp: AaveV3AdapterV3Factory\nVersion: 1\nContract:\n"
    + "0xD2CC30cB0e77B80a34b879ccB6da67799e4ecD83\nDomain network: 42161\nType: AdapterOrderSig\nData hash (keccak256):\n"
    + "17fb469cf5411df1af5547b25df64a1c\nfd5dabae20f2690b7be9d9b508b38f91");
  assert.match(text(summary), /Typed data hash:\na834aff02507214709115adb714da383\n253353f6609e2a0f7946462aed054549/);
});

test("the screen flags a domain for another network and one without a name", () => {
  const other = reviewTypedRequest({ ...aave, domain: { chainId: 1, verifyingContract: aave.domain.verifyingContract } }, key, { blindTyped: true });
  const rows = typedScreens(other)[0].rows;
  assert.ok(rows.some((r) => r.warn && r.text === "App: no name"));
  assert.ok(rows.some((r) => r.warn && r.text === "Domain network: 1 (NOT this network)"));
});

test("the type string is read as an ERC-7739 account reads it", () => {
  assert.equal(contentsNameOf(ORDER), "AdapterOrderSig");
  assert.equal(contentsNameOf("Order X(uint256 a)"), null);
  assert.equal(contentsNameOf("Order,X(uint256 a)"), null);
  assert.equal(contentsNameOf("(uint256 a)"), null);
  assert.equal(contentsNameOf("Order(uint256 a)X"), null);
  for (const contentsType of ["Order X(uint256 a)", "T".repeat(41) + "(uint256 a)", "Big(" + "uint256 a,".repeat(88) + "uint256 abcdefgh)"]) {
    assert.throws(() => reviewTypedRequest({ ...aave, contentsType }, key, { blindTyped: true }), (e) => e.status === UOP_STATUS.FORMAT);
  }
});

test("EIP-712 encodeType: the primary type, then the types it uses in name order", () => {
  const types = {
    Order: [{ name: "items", type: "Item[]" }, { name: "owner", type: "Person" }, { name: "deadline", type: "uint256" }],
    Item: [{ name: "token", type: "address" }, { name: "amount", type: "uint256" }],
    Person: [{ name: "wallet", type: "address" }, { name: "tags", type: "Tag[2]" }],
    Tag: [{ name: "label", type: "string" }],
    Unused: [{ name: "x", type: "uint8" }],
  };
  assert.equal(encodeEip712Type("Order", types),
    "Order(Item[] items,Person owner,uint256 deadline)Item(address token,uint256 amount)Person(address wallet,Tag[2] tags)Tag(string label)");
});

test("the request packs every domain field the dApp gave, and only those", () => {
  const full = packTypedRequest({ ...aave, domain: { ...aave.domain, salt: "0x" + "ab".repeat(32) } });
  const bare = packTypedRequest({ ...aave, domain: {} });
  assert.equal(full[49], 0x1f);
  assert.equal(bare[49], 0);
  assert.equal(full.length - bare.length, (1 + 22) + (1 + 1) + 32 + 20 + 32);
});
