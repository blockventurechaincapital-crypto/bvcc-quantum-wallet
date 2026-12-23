// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Ownable, Ownable2Step} from "@openzeppelin/contracts/access/Ownable2Step.sol";
import {Clones} from "@openzeppelin/contracts/proxy/Clones.sol";
import {BVCCMLDSA65SignerVerifier} from "./BVCCMLDSA65SignerVerifier.sol";
import {BVCCQuantumAccount} from "./BVCCQuantumAccount.sol";

/// @title BVCCQuantumWalletFactory (BVCC Quantum Wallet 1.0)
/// @notice Shared factory of BVCC Quantum Wallet accounts (ERC-1167 clones of one logic).
///         The wallet address derives only from keccak256 of the ML-DSA-65 public key,
///         so a key gets the same wallet on every chain where the same factory exists.
///         Creating a wallet needs the device's binding signature (see the account's
///         `initialize`) and the key's precomputation in the verifier's key factory.
/// @dev    Adapted from BVCCWalletFactoryV5. Anyone may submit `createWallet`; a copied
///         submission can only create the same wallet for the same key. The owner can only
///         stop the creation of new wallets (`kill`). Not audited.
contract BVCCQuantumWalletFactory is Ownable2Step {
    uint256 public constant PUBLIC_KEY_BYTES = 1952;

    /// @notice Wallet logic every clone delegates to.
    address public immutable implementation;

    /// @notice The logic's ERC-7913 verifier, read at construction.
    address public immutable signerVerifier;

    /// @notice One-way switch. Once set, no new wallet can be created. Existing wallets are unaffected.
    bool public killed;

    error FactoryKilledError();
    error InvalidPublicKey();
    error KeyNotPrecomputed(bytes32 publicKeyHash);
    error ZeroAddress();

    event WalletCreated(address indexed wallet, bytes32 indexed publicKeyHash, bytes32 publicKeySha256);
    event FactoryKilled(address indexed by);

    constructor(address implementation_, address initialOwner) Ownable(initialOwner) {
        if (implementation_ == address(0)) revert ZeroAddress();
        implementation = implementation_;
        signerVerifier = BVCCQuantumAccount(payable(implementation_)).SIGNER_VERIFIER();
    }

    /// @notice Counterfactual wallet address of the key with this keccak256.
    function getWalletAddress(bytes32 publicKeyHash) public view returns (address) {
        return Clones.predictDeterministicAddress(implementation, publicKeyHash);
    }

    /// @notice Deploys and initializes the wallet of a key, or returns it if it exists.
    function createWallet(bytes calldata publicKey, bytes calldata bindingSignature)
        external
        returns (address wallet)
    {
        if (killed) revert FactoryKilledError();
        if (publicKey.length != PUBLIC_KEY_BYTES) revert InvalidPublicKey();
        bytes32 publicKeyHash = keccak256(publicKey);
        wallet = getWalletAddress(publicKeyHash);
        if (wallet.code.length > 0) return wallet;
        if (!BVCCMLDSA65SignerVerifier(signerVerifier).isKeyReady(publicKeyHash)) {
            revert KeyNotPrecomputed(publicKeyHash);
        }
        wallet = Clones.cloneDeterministic(implementation, publicKeyHash);
        BVCCQuantumAccount(payable(wallet)).initialize(publicKey, bindingSignature);
        emit WalletCreated(wallet, publicKeyHash, BVCCQuantumAccount(payable(wallet)).publicKeySha256());
    }

    function isDeployed(address wallet) external view returns (bool) {
        return wallet.code.length > 0;
    }

    /// @notice Permanently stops new wallet creation. Irreversible.
    function kill() external onlyOwner {
        killed = true;
        emit FactoryKilled(msg.sender);
    }

    function renounceOwnership() public view override onlyOwner {
        revert OwnableInvalidOwner(address(0));
    }
}
