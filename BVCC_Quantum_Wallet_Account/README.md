# BVCC Quantum Wallet 1.0 — ERC-4337 account

A shared factory creates one ERC-4337 account per BVCC Quantum Wallet device. The account's owner is the device's ML-DSA-65 key (FIPS 204). The account validates UserOperations through EntryPoint v0.9, charges the BVCC protocol fee, and answers ERC-1271 / ERC-7739 checks so dApps can verify sign-in messages and permits.

Not audited. The ML-DSA library underneath (SKALE `mldsa-solidity`) is unaudited too.

## Contracts

| Contract | Role |
| --- | --- |
| `BVCCQuantumAccount` | The account logic, deployed once and used through ERC-1167 clones: OpenZeppelin `Account`, ERC-7821 batches, ERC-7913 signer `verifier ‖ keccak256(publicKey)`, mandatory expiry, the protocol fee, ERC-1271 in the ERC-7739 format, ERC-721/1155 receivers. |
| `BVCCQuantumWalletFactory` | Shared factory. The wallet address depends only on `keccak256(publicKey)`. Creation needs the device's binding signature. Its owner can only stop the creation of new wallets (`kill`). |
| `BVCCMLDSA65SignerVerifier` | Stateless ERC-7913 verifier: ML-DSA-65 with the context `BVCC-QW-v1`, precomputed path only. Shared by every account. |
| `BVCCQuantumDigests` | The 32-byte digests the device signs for bindings and UserOperations. |
| `MLDSAKeyFactory` (vendored, SKALE) | Permissionless per-key precomputation, stored in CREATE2 data contracts. |

The account is not upgradeable and has no administrator. `ACCOUNT_VERSION` is `"1.0.0"` and `walletType()` returns 2 (quantum), which the BVCC Wallet dashboard's bundler reads.

## What the device signs

Every signature is ML-DSA-65 in the pure variant, over a 32-byte digest.

```text
Wallet binding (creation), context BVCC-QW-v1:
  publicKeyHash = keccak256(publicKey)                       // also the CREATE2 salt
  wallet        = CREATE2(factory, publicKeyHash, keccak256(ERC1167(implementation)))
  digest        = keccak256(abi.encode(
                    keccak256("BVCCQuantumWalletBinding(address wallet,bytes32 publicKeyHash)"),
                    wallet, publicKeyHash))

UserOperation, context BVCC-QW-v1:
  userOpHash    = EntryPoint v0.9 getUserOpHash(userOp)      // chain id, EntryPoint, all fields
  digest        = keccak256(abi.encode(
                    keccak256("BVCCQuantumUserOperation(bytes32 userOpHash,uint48 validUntil)"),
                    userOpHash, validUntil))
  userOp.signature = abi.encode(uint48 validUntil, bytes signature)   // exactly 3,424 bytes

dApp signature (ERC-1271 / ERC-7739), account domain ("BVCC Quantum Wallet", "1", chainId, wallet):
  PersonalSign   hashTypedData(keccak256(abi.encode(keccak256("PersonalSign(bytes prefixed)"), eip191Hash)))
  TypedDataSign  the nested ERC-7739 TypedDataSign hash of the dApp's EIP-712 message
                 (the signature carries appSeparator ‖ contentsHash ‖ contentsType ‖ uint16 length
                  after the 3,309-byte ML-DSA-65 signature)
```

- The binding has no chain ID, as in V5: the same factory gives the same wallet on every chain.
- A dApp signature is valid for one wallet on one chain. A signature over a bare hash is refused. A UserOperation authorization can never pass as a dApp signature, or the other way round.
- The account accepts only the canonical signature encoding. Malformed or invalid signatures return `SIG_VALIDATION_FAILED` and never revert. If the verifier runs out of gas the account reverts, so a `verificationGasLimit` that is too low surfaces as AA23 instead of a valid signature failing as AA24.

## Protocol fee

The rate is 0.15 % (`FEE_NUMERATOR = 1500` of 1,000,000), the BVCC Agent Wallet V5 rate, paid to the V5 fee wallet `0x3e3eb089169a7315a994947465ce5f5FC3A307D4`:

- **native-coin send:** the fee comes out of the value;
- **ERC-20 `transfer`:** the fee is charged on top of the amount;
- **any other call (a swap, for example):** 0.15 % of every balance increase of the tokens that appear in the calldata.

## Build and test

Foundry 1.7.1 and solc 0.8.37 (via-IR, 200 runs, Cancun, no metadata hash: the bytecode depends only on the source and the settings, so the CREATE2 addresses are reproducible).

```bash
sha256sum -c --quiet vendor/SHA256SUMS
forge build --sizes
forge test
```

The tests place the real EntryPoint v0.9 runtime, read from Arbitrum Sepolia, at its canonical address, and the BVCC contracts at fixed test addresses (`0x…b0cc0001` onwards), so the recorded device signatures keep working. Result on 2026-12-09: 67 tests in 9 suites, all passing.

| File | Checks |
| --- | --- |
| `EntryPointFlow.t.sol` | Creation and binding, `handleOps` with the fee, foreign key (AA24), altered fields (AA24), expiry (AA22), replay (AA25), low gas (AA23), malformed signatures, fuzz. |
| `Fee.t.sol` | The three fee cases (including approve + swap), a balance too small for the fee, an end-to-end native send. |
| `ERC1271.t.sol` | Sign-in, Permit2 `PermitSingle` and EIP-2612 `Permit` signed from digests computed by `eth.js`; refusal of another key, chain, wallet, bare hash, message or tampered contents; UserOperations still working; both separation directions; ERC-7739 detection and gas. |
| `HardwarePrecompute.t.sol` | Real device signatures verify on the precomputed and the full path. |
| `HardwareReplay.t.sol`, `DeviceReplay.t.sol` | Bindings and UserOperations recorded from the physical device (and signed by synthetic key A) executed through EntryPoint v0.9, then altered, expired, replayed or moved to another wallet. |
| `Erc7562.t.sol` | Storage, code and EntryPoint access during validation; no dependence on block or transaction values. |
| `Gas.t.sol` | Validation gas, the minimum `verificationGasLimit` the EntryPoint accepts, and sizes (writes `evidence/gas-report.json`, not tracked). |

`test/fixtures` holds the pinned EntryPoint runtime, deterministic synthetic identities (`tools/gen-fixtures.mjs`) and signatures recorded from the physical device.

The tools import `../BVCC_Quantum_Wallet_Web/public/eth.js`, the reference encoder, and its lockfile-pinned dependencies: run `npm ci --ignore-scripts` in `BVCC_Quantum_Wallet_Web` first.

## Gas

| Item | Gas or size |
| --- | --- |
| ML-DSA-65 verification, precomputed path (real device signature) | 3.66 M–3.75 M |
| `validateUserOp` | 3.67 M |
| Minimum `verificationGasLimit` accepted by EntryPoint v0.9 | 3,789,062 (scripts use 3.9 M) |
| `handleOps` (sends, swaps, dApp transactions) | 3.9 M–4.2 M |
| ERC-1271 check (`isValidSignature`) | about 3.69 M; free in an `eth_call` |
| `registerA` + `registerT` (once per key and chain) / `createWallet` | about 14.0 M / 4.0 M |
| Signature in the UserOperation | 3,424 bytes |

ERC-7562 sets `MAX_VERIFICATION_GAS` to 500,000 for the canonical shared mempool, so these UserOperations cannot travel through it. They need a bundler that allows about 4.5 M verification gas (the BVCC Wallet dashboard's bundler does), or a direct `handleOps` from an EOA, which always works. A well-formed signature from another key runs the full ML-DSA computation, so it works as the dummy signature for gas estimation.

## Deployments

All contracts are deployed with CREATE2 through the standard deployer `0x4e59b44847b379578588920cA78FbF26c0B4956C`, so the addresses are the same on every chain. The factory address also depends on its admin and the logic address on the fee wallet; `Deploy` refuses any other values outside Anvil.

| Role | Address | What it can do |
| --- | --- | --- |
| Deployer | whoever broadcasts `Deploy` | Nothing once the contracts are deployed. |
| Factory admin | `0x3145Bd5e2489d8bDdAb17F23F26F07Ac5aD55A4c` | Stop the creation of new wallets for good (`kill`) and hand over this permission in two steps. It cannot touch existing wallets, their funds or the fee. |
| Fee wallet | `0x3e3eb089169a7315a994947465ce5f5FC3A307D4` | Receives the protocol fee. No permission. Fixed in the account logic, like the fee itself. |

| Contract | Address |
| --- | --- |
| `MLDSAKeyFactory` | `0xCaED55D314A5E9B52a6Bf26b11374D31a16feB1D` |
| `BVCCMLDSA65SignerVerifier` | `0x50C47499b075eaB1998FF7F0cFa1dF51940D1900` |
| `BVCCQuantumAccount` | `0x8F33388673ac70561F22981E9B981cf890bE6Ceb` |
| `BVCCQuantumWalletFactory` | `0x6c8DC03e110423a7F9e3379c693E8184a076493F` |

- **Arbitrum Sepolia (421614):** all four contracts are deployed; the 1.0 logic and factory since 2026-12-14 ([logic](https://sepolia.arbiscan.io/tx/0xbe755c4a61b137661d088b1e87dd9885eb2405d9997ea37c269322497c2c8c8e), [factory](https://sepolia.arbiscan.io/tx/0xae0a4d81467816ceca501af92e8a79073b666e4e877d2fc63f353921913696c1); 2,518,844 gas; `evidence/arbitrum-sepolia/`).
- **Arbitrum One (42161):** all four contracts are deployed since 2026-12-14 ([key factory](https://arbiscan.io/tx/0xdbb1703155fdb22f40d5c376eb51b851a0178d152df0b1c82ed1d619aa0f8e20), [verifier](https://arbiscan.io/tx/0xec5715d7dc5b156f569d0264d919337582056434a22dbe616b9da5ba4fb9c3ad), [logic](https://arbiscan.io/tx/0xa4f43c89e42970af4971cabd2412744300d8a9bddc2916d24a15e7bc2f864aec), [factory](https://arbiscan.io/tx/0x763a2205205227d8f0245dc4a7c034e66e4ef7070e2bb57f9b07f9a7602c30db); 9,834,920 gas; `evidence/arbitrum-one/`).
- **Base (8453):** all four contracts are deployed since 2026-12-23 ([key factory](https://basescan.org/tx/0xf9444608e1eefaf5cb14a85d755193b4f11c452b3d2ac1fe1c03ad31a401f4de), [verifier](https://basescan.org/tx/0x3599cccdf7fba897bd07bfffdfe41eac228801a188f7fdc33f1131baca205c32), [logic](https://basescan.org/tx/0x48e5698cc2b5fa6f9aa185cd157f9b5301279ee6182911db09ed2279cf32b761), [factory](https://basescan.org/tx/0xdf3aec1cc26701775b1055e543daafabd7280c00bc3f6c4ea2738a4601bd31da); 9,738,569 gas; `evidence/base/`).
- **Ethereum (1):** all four contracts are deployed since 2026-12-23 ([key factory](https://etherscan.io/tx/0x27af07fac79d201b295c3bbb89796ce19565737e2edb1f314bf7f86733bfcacc), [verifier](https://etherscan.io/tx/0x503a7188b187932abbb61931421ba1d3b6f2cff76f2236252d1dbbbee1dd3062), [logic](https://etherscan.io/tx/0x1e5494a4beea937fa65b4147565213c50b4fa348e5a401b19ad4803ccf8fecfc), [factory](https://etherscan.io/tx/0x5422e652383058ba2ca52fb84fa52608e3ed9a8f437344d4616e31bf6bdcd0e6); 9,738,569 gas; `evidence/ethereum/`).
- **BNB Chain (56):** all four contracts are deployed since 2026-12-23 ([key factory](https://bscscan.com/tx/0x79291addb224a4164f31cc769424e43e4f090fff56a79708c7c4ec8c625e2deb), [verifier](https://bscscan.com/tx/0x39b5e0c1cb6f97abcedb1f7ba0b531e97cac4afe6193c99f90b807417ef69f78), [logic](https://bscscan.com/tx/0x3d582855c097a3c7bc2cbb314639b99d1e0fabd7d734997bb8acca4b4627d70f), [factory](https://bscscan.com/tx/0xec7e0359d8a55c5cb22447e21ae0ac845c274408ecfe5b5313edcdf37cdf57ba); 9,738,569 gas; `evidence/bnb-chain/`).
- **Polygon (137):** all four contracts are deployed since 2026-12-23 ([key factory](https://polygonscan.com/tx/0x77a0baeb9959264a0aa71160415bcbfef4230bda59de32f38a2823f4b470d1d4), [verifier](https://polygonscan.com/tx/0x27e5870a90422de311e4ab226b06e30f9b51c794267a6f1b31c221ebd62994a7), [logic](https://polygonscan.com/tx/0x5d879c83ef658cb60c1b0daafa4cfb327fa621e587a1537e64412b440d515844), [factory](https://polygonscan.com/tx/0x8f4d58cdc729df8d603b483a977f19db286cc8cb157697c0400a604e953094bf); 9,752,009 gas; `evidence/polygon/`).

## Scripts

| Script | What it does | Inputs |
| --- | --- | --- |
| `Deploy.s.sol:Deploy` | Deploys the key factory, verifier, logic and factory with CREATE2, skipping what exists. Outside Anvil it deploys only the pair the firmware pins. A dry run writes `*.dryrun.json`. | `BVCC_ADMIN`, `BVCC_FEE_WALLET`, `BVCC_DEPLOYMENT` |
| `Wallet.s.sol:RegisterKey` | `registerA` and `registerT` for a device key (permissionless, idempotent). | `BVCC_BINDING` |
| `Wallet.s.sol:CreateWallet` | `createWallet` with the device's binding, optionally funding it. | `BVCC_BINDING`, `BVCC_FUND_WEI` |
| `Wallet.s.sol:PrepareUserOp` | Writes an unsigned native-transfer request for the device. No transaction. | `BVCC_DEPLOYMENT`, `BVCC_WALLET`, `BVCC_TO`, `BVCC_VALUE_WEI`, … |
| `CheckRejections.s.sol:CheckRejections` | Simulates the signed operation, an altered copy, an expired copy and a foreign-key copy against the live state. | `BVCC_SIGNED`, `BVCC_FOREIGN` |
| `Wallet.s.sol:SubmitUserOp` | `handleOps` from the broadcasting EOA. | `BVCC_SIGNED` |

The `Wallet` and `CheckRejections` scripts run on Anvil and Arbitrum Sepolia only. In the dashboard, wallet creation and operations do not need them.

Deploying on a network (example: Base), with the deployer key typed at the prompt:

```bash
read -s PK
forge script script/Deploy.s.sol:Deploy \
  --rpc-url https://mainnet.base.org --private-key $PK --broadcast
unset PK
```

## Tools

| Tool | Purpose |
| --- | --- |
| `tools/bvcc-eth.mjs` | Re-exports `eth.js`: request encodings, review screens, digests. |
| `tools/synthetic-device.mjs` | Stands in for the device in scripted runs, applying its review rules with a synthetic key. Never use it for funds. |
| `tools/gen-fixtures.mjs` | Regenerates the synthetic fixtures with `@noble/post-quantum`. |
| `tools/gen-firmware-vectors.mjs` | Writes `../BVCC_Quantum_Signer_HostTests/vectors.h` from `eth.js`, `test/fixtures` and `tools/fixtures-uniswap.json`. |
| `tools/compare-firmware.mjs` | Requests and expected screens for `../BVCC_Quantum_Signer_HostTests/compare.sh`, which runs the firmware's review on them: the Uniswap calls of `tools/fixtures-uniswap.json` the 147 Uniswap v4 and v3 position calls of `tools/fixtures-positions.json` (made on Arbitrum One, the owner replaced by the test wallet), the Aave calls of `tools/fixtures-aave.json` (the requests app.aave.com sent and Arbitrum One calls, each sender replaced) with Aave calls on every network, and mutations of all of them. |
| `tools/gen-token-list.mjs` | Rebuilds the listed token names (`../BVCC_Quantum_Wallet_Web/public/tokens.js` and the firmware's `src/bvcc_tokens.h`) from CoinGecko, the contracts themselves, the Uniswap token list, CoinMarketCap and recent transfers. |
| `tools/verify-words.mjs` | Reads 24 words with no echo and prints only public values (key fingerprint, key hash, wallet address). |
| `tools/verify-audit.mjs` | Checks a key-creation run of an audit-mode firmware build (commitment, dice, seed, words). |
| `tools/verify-domain-separation.mjs` | Checks that a USB message signature can never pass as an on-chain authorization. |
| `tools/wc-test-dapp` | A WalletConnect test dApp for Arbitrum Sepolia (`node tools/wc-test-dapp/server.mjs`, then http://localhost:4180). |

## Evidence

| Path | Contents |
| --- | --- |
| `evidence/arbitrum-sepolia/` | The `Deploy` simulation on Arbitrum Sepolia. |
| `evidence/arbitrum-one/` | The deployment on Arbitrum One. |
| `evidence/base/` | The deployment on Base. |
| `evidence/ethereum/`, `evidence/bnb-chain/`, `evidence/polygon/` | The deployments on Ethereum, BNB Chain and Polygon. |
