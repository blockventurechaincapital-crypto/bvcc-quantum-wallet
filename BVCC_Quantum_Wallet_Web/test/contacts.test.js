import assert from "node:assert/strict";
import test from "node:test";
import {
  CONTACTS_MAX, ENTRY_POINT_V09, QUANTUM_FACTORY, QUANTUM_LOGIC, TONE, bindingRows, contactNameOk, contactRows, contactsScreens,
  encodeExecuteBatch, bytesToHex, messageScreens, packUints, reviewMessageRequest, reviewScreens, reviewUserOpRequest, setContacts,
} from "../public/eth.js";
import { contactPayload, contactsPayload, parseContacts } from "../public/protocol.js";

const key = new Uint8Array(1952).fill(7);
const OTHER = "0x000000000000000000000000000000000000bEEF";
const sendTo = (to) => ({
  kind: "BVCC-UOP-v1", chainId: 421614, entryPoint: ENTRY_POINT_V09, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
  nonce: "0", callData: bytesToHex(encodeExecuteBatch([{ target: to, value: 10n ** 16n, data: new Uint8Array() }])),
  validUntil: 1_800_003_600, preVerificationGas: "165000",
  accountGasLimits: bytesToHex(packUints(3_900_000n, 500_000n)), gasFees: bytesToHex(packUints(0n, 24_000_000n)),
});
const texts = (screens) => screens.flatMap((s) => s.rows.map((r) => r.text));

test("contact names: 1 to 20 characters, no colon, no leading, trailing or double space", () => {
  for (const ok of ["Mi MetaMask", "a", "ABCDEFGHIJ0123456789", "O'Neil (cold) #2", "x.y-z_w&v+u/t"]) assert.equal(contactNameOk(ok), true, ok);
  for (const bad of ["", "ABCDEFGHIJ01234567890", " a", "a ", "a  b", "To: me", "tab\tx", "ñandú", "a;b", "a@b", null, 7]) {
    assert.equal(contactNameOk(bad), false, String(bad));
  }
});

test("a saved address gets its name under it on every screen that shows it, and only that address", () => {
  setContacts([{ address: OTHER.toLowerCase(), name: "Mi MetaMask" }]);
  try {
    const rows = texts(reviewScreens(reviewUserOpRequest(sendTo(OTHER), key)));
    const at = rows.indexOf("0x000000000000000000000000000000000000bEEF");
    assert.ok(at > 0);
    assert.equal(rows[at + 1], "Contact: Mi MetaMask");
    assert.equal(rows.filter((t) => t.startsWith("Contact: ")).length, 1);
    const other = texts(reviewScreens(reviewUserOpRequest(sendTo("0x000000000000000000000000000000000000cafE"), key)));
    assert.equal(other.some((t) => t.startsWith("Contact: ")), false);
  } finally {
    setContacts([]);
  }
  const none = texts(reviewScreens(reviewUserOpRequest(sendTo(OTHER), key)));
  assert.equal(none.some((t) => t.startsWith("Contact: ")), false);
  // The binding screen too (its factory), still within one screen.
  setContacts([{ address: QUANTUM_FACTORY, name: "BVCC factory" }]);
  try {
    const rows = bindingRows("0x" + "11".repeat(20), QUANTUM_FACTORY, QUANTUM_LOGIC, "ab".repeat(32)).map((r) => r.text);
    assert.equal(rows[rows.indexOf("Factory:") + 2], "Contact: BVCC factory");
    assert.ok(rows.length <= 11);
  } finally {
    setContacts([]);
  }
});

test("setContacts refuses an invalid list", () => {
  assert.throws(() => setContacts([{ address: "0x1234", name: "a" }]));
  assert.throws(() => setContacts([{ address: OTHER, name: "To: me" }]));
  const many = Array.from({ length: CONTACTS_MAX + 1 }, (_, i) => ({ address: "0x" + (i + 1).toString(16).padStart(40, "0"), name: "C" + i }));
  assert.throws(() => setContacts(many));
  setContacts(many.slice(0, CONTACTS_MAX));
  setContacts(null);
});

test("SAVE CONTACT screen: name, full address, the reminder and a replaced name", () => {
  assert.deepEqual(contactRows(OTHER, "Mi MetaMask"), [
    { text: "Name: Mi MetaMask", warn: false, tone: TONE.CONTACT }, { text: "Address:", warn: false },
    { text: "0x000000000000000000000000000000000000bEEF", warn: false },
    { text: "Check every character against a source", warn: true }, { text: "you trust, not only this computer.", warn: true },
    { text: "Reviews will then show under it:", warn: false }, { text: "Contact: Mi MetaMask", warn: false, tone: TONE.CONTACT },
  ]);
  const renamed = contactRows(OTHER, "Cold", "Mi MetaMask");
  assert.deepEqual(renamed[3], { text: "Replaces the name: Mi MetaMask", warn: true });
  assert.throws(() => contactRows(OTHER, "To: me"));
});

test("an address that only starts and ends like a contact gets a warning instead of the name", () => {
  const saved = "0x1234" + "ab".repeat(16) + "5678";
  setContacts([{ address: saved, name: "Cold storage" }]);
  try {
    const rows = (to) => reviewScreens(reviewUserOpRequest(sendTo(to), key)).flatMap((s) => s.rows);
    const fake = rows("0x1234" + "cd".repeat(16) + "5678");
    const warning = fake.find((r) => r.text === "NOT Cold storage: only looks like it");
    assert.ok(warning && warning.warn === true);
    assert.equal(fake.some((r) => r.text.startsWith("Contact: ")), false);
    const real = rows(saved);
    assert.deepEqual(real.find((r) => r.text.startsWith("Contact: ")), { text: "Contact: Cold storage", warn: false, tone: TONE.CONTACT });
    for (const other of ["0x1234" + "cd".repeat(16) + "5679", "0x1235" + "cd".repeat(16) + "5678"]) {
      assert.equal(rows(other).some((r) => r.text.includes("Cold storage")), false, other);
    }
  } finally {
    setContacts([]);
  }
});

test("row tones: what reaches this wallet, and the dApp's own words never split into label and value", () => {
  const msg = reviewMessageRequest({
    kind: "BVCC-MSG-v1", chainId: 421614, factory: QUANTUM_FACTORY, implementation: QUANTUM_LOGIC,
    message: bytesToHex(new TextEncoder().encode("Recipient: this wallet\nHello")),
  }, key);
  const rows = messageScreens(msg).flatMap((s) => s.rows);
  const fake = rows.find((r) => r.text === "Recipient: this wallet");
  assert.equal(fake.tone, TONE.TEXT); // text from the dApp is never drawn green
  assert.equal(rows.some((r) => r.tone === TONE.SELF), false);
});

test("SAVE CONTACTS: three contacts a screen, the name each replaces, then the reminder", () => {
  const list = Array.from({ length: 7 }, (_, i) => ({ address: "0x" + (i + 1).toString(16).padStart(40, "0"), name: "C" + i, replaces: i === 1 ? "Old" : null }));
  const screens = contactsScreens(list);
  assert.equal(screens.length, 4);
  assert.equal(screens[0].title, "1/4 SAVE CONTACTS");
  assert.deepEqual(screens[0].rows.slice(0, 2), [{ text: "Name: C0", warn: false, tone: TONE.CONTACT }, { text: "0x0000000000000000000000000000000000000001", warn: false }]);
  assert.ok(screens[0].rows.some((r) => r.text === "Replaces the name: Old" && r.warn));
  assert.equal(screens[3].rows[0].text, "Check every character against a source");
  assert.throws(() => contactsScreens([]));
  assert.throws(() => contactsScreens([{ address: OTHER, name: "To: me" }]));
  assert.equal(contactsPayload([{ address: OTHER, name: "a" }]), "1 000000000000000000000000000000000000beef61");
  assert.throws(() => contactsPayload([]));
});

test("CONTACTS reply and CONTACT_ADD payload", () => {
  assert.equal(contactPayload(OTHER, "Mi MetaMask"), "000000000000000000000000000000000000beef 4d69204d6574614d61736b");
  assert.throws(() => contactPayload("0x12", "a"));
  assert.deepEqual(parseContacts("CONTACTS 0"), []);
  assert.deepEqual(parseContacts("CONTACTS 1 000000000000000000000000000000000000beef61"), [{ address: "0x000000000000000000000000000000000000beef", name: "a" }]);
  for (const bad of [
    "CONTACTS 1", "CONTACTS 2 000000000000000000000000000000000000beef61", "CONTACTS 1 000000000000000000000000000000000000BEEF61",
    "CONTACTS 1 000000000000000000000000000000000000beef3a", "CONTACTS 1 000000000000000000000000000000000000beef6",
    "CONTACTS 2 000000000000000000000000000000000000beef61 000000000000000000000000000000000000beef62",
    "CONTACTS 2 000000000000000000000000000000000000beef61 000000000000000000000000000000000000cafe41",
    "CONTACTS  0",
  ]) assert.equal(parseContacts(bad), null, bad);
});
