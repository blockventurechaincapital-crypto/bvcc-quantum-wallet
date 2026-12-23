// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {IERC7913SignatureVerifier} from "@openzeppelin/contracts/interfaces/IERC7913.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSA} from "mldsa-solidity/MLDSA.sol";
import {MLDSAKeys} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {BVCCQuantumDigests} from "./BVCCQuantumDigests.sol";

/// @title BVCCMLDSA65SignerVerifier
/// @notice ERC-7913 verifier for BVCC Quantum Wallet keys. One stateless instance
///         serves every account. The ERC-7913 key is the 32-byte keccak256 of an
///         ML-DSA-65 public key whose per-key precomputation (tr, Â and NTT(t1·2^d))
///         is registered in `KEY_FACTORY`. A signature is valid when it is a FIPS 204
///         ML-DSA-65 signature of the 32-byte `hash` with the context
///         `BVCCQuantumDigests.CONTEXT`.
/// @dev    Only the precomputed path exists. A key without a complete registration
///         never verifies, so validation never falls back to the ~9.2M gas computation
///         from the raw key. During ERC-4337 validation the verifier reads no storage:
///         it only reads the code of the factory's data contracts (EXTCODESIZE and
///         EXTCODECOPY), whose CREATE2 addresses only `KEY_FACTORY` can occupy, with
///         data it computed from the key itself. Malformed input never reverts.
///         Experimental: the underlying SKALE library is unaudited.
contract BVCCMLDSA65SignerVerifier is IERC7913SignatureVerifier {
    bytes4 private constant INVALID = 0xffffffff;

    /// @notice SKALE `MLDSAKeyFactory` that holds the per-key precomputation.
    address public immutable KEY_FACTORY;

    error InvalidKeyFactory();

    constructor(address keyFactory) {
        if (keyFactory.code.length == 0) revert InvalidKeyFactory();
        KEY_FACTORY = keyFactory;
    }

    /// @inheritdoc IERC7913SignatureVerifier
    function verify(bytes calldata key, bytes32 hash, bytes calldata signature) external view returns (bytes4) {
        if (key.length != 32 || signature.length != MLDSA.SIG_BYTES_65) return INVALID;
        // Empty unless every data contract of the key exists (checked by code size).
        // casting to 'bytes32' is safe because the key is exactly 32 bytes long
        // forge-lint: disable-next-line(unsafe-typecast)
        bytes memory blob = MLDSAKeys.load(KEY_FACTORY, ML_DSA_65, bytes32(key));
        if (blob.length == 0) return INVALID;
        bool valid = MLDSA.verifyPrecomputedWithContext(
            ML_DSA_65, blob, BVCCQuantumDigests.CONTEXT, abi.encodePacked(hash), signature
        );
        return valid ? IERC7913SignatureVerifier.verify.selector : INVALID;
    }

    /// @notice Whether `publicKeyHash` has the complete precomputation this verifier needs.
    function isKeyReady(bytes32 publicKeyHash) external view returns (bool) {
        return MLDSAKeys.isRegistered(KEY_FACTORY, ML_DSA_65, publicKeyHash);
    }
}
