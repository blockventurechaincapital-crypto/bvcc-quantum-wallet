# Security policy

The BVCC Quantum Wallet is experimental: version 1.0 is deployed on Ethereum, Arbitrum One, Base, BNB Chain and Polygon, and on the Arbitrum Sepolia testnet. Neither its code nor some of the libraries it relies on (the on-chain ML-DSA-65 verifier, the ML-DSA code on the device and in the browser) have been audited by an independent third party, and the development board has no secure element. If you use it on a mainnet, use small amounts and do so at your own risk. Details: [Risks and disclaimer](README.md#risks-and-disclaimer).

## Reporting a vulnerability

Please report vulnerabilities privately through GitHub: open the repository's **Security** tab and choose **Report a vulnerability**. Do not open a public issue for a vulnerability.

Include what you can of:

- the component (firmware, contracts, console) and the file or function;
- the steps or inputs that trigger it, and what an attacker gains;
- a proposed fix, if you have one.

## Scope

In scope: everything in this repository, in particular anything that makes the device sign something other than what it shows, lets a signature be reused on another wallet, chain or purpose, moves funds without the owner's signature, bypasses the protocol fee, gets a board to install firmware over USB that is not signed by a key its firmware trusts or that the user did not approve on the board, or makes a secured board boot from its flash firmware that no BVCC release key signed, or a sealed board accept firmware over USB other than a signed update the user approved.

Known and documented limits, not vulnerabilities by themselves: the lack of a secure element; the lack of flash encryption and secure boot on boards without the secure installation (physical access to the board); on a secured board that is not sealed, what Espressif's development mode leaves open (its USB download mode: erasing the board, writing back an earlier copy of its encrypted flash, or running a program from its RAM that cannot decrypt the flash); the incompatibility with the ERC-7562 public mempool, and the fee policy described in `BVCC_Quantum_Wallet_Account/README.md`.

## Firmware signing keys

BVCC signs its firmware releases with these keys, made and used offline. A secured ESP32-S3 holds all three digests in its eFuses, a secured 2.8-inch board (ESP32, room for one) that of key 1, and each boots only firmware they signed:

| Name on the board | Key digest (SHA-256) |
| --- | --- |
| BVCC KEY 1 (main) | `a9b3aab44b26c78cfe7230a821c20566d47fabe2e043b800b3f47dd169071dd4` |
| BVCC KEY 2 (reserve) | `84bff24928060fd4d2e4a3765c0af85f00e2148236758e587a119e7a8fdda4b0` |
| BVCC KEY 3 (reserve) | `fbce4e9ae140d46ba2af43a2cef01812183bd92943f75aca64a244fa1dfa07d5` |

The test key (`c31cd8fc…df9e3e96`, shown as "BVCC TEST KEY, tests only") signs test builds only. If you find a file signed by a release key that BVCC did not publish, report it as above.
