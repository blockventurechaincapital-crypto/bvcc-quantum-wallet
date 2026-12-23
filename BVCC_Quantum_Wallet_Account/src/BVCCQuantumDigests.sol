// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

/// @title BVCCQuantumDigests
/// @notice The 32-byte messages that a BVCC Quantum Wallet signs for on-chain use.
///         The device rebuilds every digest from structured fields before it signs,
///         so this library, the firmware and the web console must agree byte for byte.
///         Each signature is FIPS 204 ML-DSA-65 (pure variant) over the 32-byte digest
///         with the context string `CONTEXT`.
library BVCCQuantumDigests {
    /// @notice FIPS 204 context of every on-chain signature: ASCII "BVCC-QW-v1".
    /// @dev    Distinct from the V0.5 USB console context "BVCC-USB-v1:<request id>",
    ///         so console signatures and on-chain authorizations never substitute for
    ///         each other.
    bytes internal constant CONTEXT = "BVCC-QW-v1";

    /// @notice 0xfecf99ea648a8655ff45b874e209e5d403d7f8c8b20b958e65004786086448a4
    bytes32 internal constant BINDING_TYPEHASH =
        keccak256("BVCCQuantumWalletBinding(address wallet,bytes32 publicKeyHash)");

    /// @notice 0x116294fea628e142eec5c1398d5adb17e37bd690c87abdfc241e6b870ff916fd
    bytes32 internal constant USER_OPERATION_TYPEHASH =
        keccak256("BVCCQuantumUserOperation(bytes32 userOpHash,uint48 validUntil)");

    /// @notice Proof of possession signed at wallet creation. `wallet` is the
    ///         counterfactual clone address, which commits to the factory, the
    ///         implementation and the key hash. There is no chain id, as in V5:
    ///         the same factory address yields the same wallet on every chain.
    function binding(address wallet, bytes32 publicKeyHash) internal pure returns (bytes32) {
        return keccak256(abi.encode(BINDING_TYPEHASH, wallet, publicKeyHash));
    }

    /// @notice Authorization of one ERC-4337 UserOperation until `validUntil`.
    ///         `userOpHash` is EntryPoint v0.9 `getUserOpHash`, which commits to the
    ///         chain id, the EntryPoint and every UserOperation field but the signature.
    function userOperation(bytes32 userOpHash, uint48 validUntil) internal pure returns (bytes32) {
        return keccak256(abi.encode(USER_OPERATION_TYPEHASH, userOpHash, validUntil));
    }
}
