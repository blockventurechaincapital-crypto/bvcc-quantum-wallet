// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Script} from "forge-std/Script.sol";
import {VmSafe} from "forge-std/Vm.sol";
import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {MLDSAKeyFactory} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {BVCCMLDSA65SignerVerifier} from "../src/BVCCMLDSA65SignerVerifier.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

interface IEntryPointV09 {
    function getUserOpHash(PackedUserOperation calldata userOp) external view returns (bytes32);
    function getNonce(address sender, uint192 key) external view returns (uint256);
    function handleOps(PackedUserOperation[] calldata ops, address payable beneficiary) external;
    function balanceOf(address account) external view returns (uint256);
}

/// @notice Constants and helpers shared by the BVCC Quantum Wallet 1.0 scripts.
abstract contract QuantumCommon is Script {
    address internal constant CREATE2_DEPLOYER = 0x4e59b44847b379578588920cA78FbF26c0B4956C;
    IEntryPointV09 internal constant ENTRY_POINT = IEntryPointV09(0x433709009B8330FDa32311DF1C2AFA402eD8D009);
    /// @dev keccak256 of the EntryPoint v0.9 runtime read from Arbitrum Sepolia (test/fixtures).
    bytes32 internal constant ENTRY_POINT_CODEHASH = 0x66104e61203e3b9cf29303ececd9367b6329f6caa2bb063361ea75b7b92a7678;

    uint256 internal constant CHAIN_ANVIL = 31337;
    uint256 internal constant CHAIN_ARBITRUM_SEPOLIA = 421614;

    /// @dev The key factory and the verifier keep the salts (and code) they were first deployed
    ///      with, so they keep their addresses and the keys already registered in them.
    bytes32 internal constant SALT_KEY_FACTORY = bytes32(uint256(0x4256434307000001));
    bytes32 internal constant SALT_VERIFIER = bytes32(uint256(0x4256434307000002));
    bytes32 internal constant SALT_LOGIC = bytes32(uint256(0x4256434301000003));
    bytes32 internal constant SALT_FACTORY = bytes32(uint256(0x4256434301000004));
    /// @dev BVCC_FEE_WALLET of the BVCC Smart Wallet V5 logic on Arbitrum Sepolia.
    address internal constant V5_FEE_WALLET = 0x3e3eb089169a7315a994947465ce5f5FC3A307D4;

    /// @dev Owner of the BVCC V5 factories on every chain, and of this one: it can only stop the
    ///      creation of new wallets. Neither the deployer nor the fee wallet has any permission.
    address internal constant V5_ADMIN = 0x3145Bd5e2489d8bDdAb17F23F26F07Ac5aD55A4c;

    struct Deployment {
        address keyFactory;
        address signerVerifier;
        address implementation;
        address factory;
        address admin;
    }

    function _requireTestChain() internal view {
        require(
            block.chainid == CHAIN_ANVIL || block.chainid == CHAIN_ARBITRUM_SEPOLIA,
            "This script runs on Anvil (31337) or Arbitrum Sepolia (421614) only"
        );
    }

    /// @notice The chains firmware 1.0 signs for: the test chains and five mainnets.
    function _requireDeviceChain() internal view {
        uint256 c = block.chainid;
        require(
            c == CHAIN_ANVIL || c == CHAIN_ARBITRUM_SEPOLIA || c == 1 || c == 42161 || c == 8453 || c == 56 || c == 137,
            "Firmware 1.0 signs on Ethereum, Arbitrum One, Base, BNB Chain, Polygon, Arbitrum Sepolia and Anvil only"
        );
    }

    /// @notice EntryPoint v0.9's runtime differs between chains only in the EIP-712 chain ID
    ///         and domain separator it caches as immutables (35 bytes, checked 2026-12-08), so
    ///         each chain has its own codehash. Anvil forks Arbitrum Sepolia and keeps its code.
    function _entryPointCodehash() internal view returns (bytes32) {
        uint256 c = block.chainid;
        if (c == CHAIN_ANVIL || c == CHAIN_ARBITRUM_SEPOLIA) return ENTRY_POINT_CODEHASH;
        if (c == 1) return 0x14ee3fe0191de027aecf20ffd7dbd985f5023b898fa429485d2dfe2286b42750;
        if (c == 42161) return 0x366bdda453c3f5701b236ddf48347220c1ea6404a7f01861d79a30d25bb6eb74;
        if (c == 8453) return 0x826b7ec542db9f3345234a25c2a6330a61f99483dedb6e6709928cc97e4e4d5d;
        if (c == 56) return 0xdb41a2674137239678b6084d230f767d6495990f157be21fade1acd541b6efc5;
        if (c == 137) return 0x009e3f200fa6b42a792ecfb3967c1b924a4d38d7398e516107f6cd4e98948867;
        return bytes32(0);
    }

    function _requireEntryPoint() internal view {
        require(address(ENTRY_POINT).codehash == _entryPointCodehash(), "EntryPoint v0.9 missing or not the pinned runtime");
    }

    function predict(address admin, address feeWallet) public pure returns (Deployment memory d) {
        d.admin = admin;
        d.keyFactory = _create2(SALT_KEY_FACTORY, type(MLDSAKeyFactory).creationCode);
        d.signerVerifier = _create2(
            SALT_VERIFIER, abi.encodePacked(type(BVCCMLDSA65SignerVerifier).creationCode, abi.encode(d.keyFactory))
        );
        d.implementation = _create2(
            SALT_LOGIC,
            abi.encodePacked(type(BVCCQuantumAccount).creationCode, abi.encode(d.signerVerifier, feeWallet))
        );
        d.factory = _create2(
            SALT_FACTORY,
            abi.encodePacked(type(BVCCQuantumWalletFactory).creationCode, abi.encode(d.implementation, admin))
        );
    }

    function _create2(bytes32 salt, bytes memory initCode) private pure returns (address) {
        return address(
            uint160(uint256(keccak256(abi.encodePacked(bytes1(0xff), CREATE2_DEPLOYER, salt, keccak256(initCode)))))
        );
    }

    /// @dev Dry runs write `<path>.dryrun.json`, so a simulation never looks like a deployment.
    function _outputPath(string memory path) internal view returns (string memory) {
        if (vm.isContext(VmSafe.ForgeContext.ScriptBroadcast) || vm.isContext(VmSafe.ForgeContext.ScriptResume)) {
            return path;
        }
        return string.concat(path, ".dryrun.json");
    }

    function _bindingPath() internal view returns (string memory) {
        return vm.envOr("BVCC_BINDING", string("evidence/wallet-binding.json"));
    }

    function _deploymentPath() internal view returns (string memory) {
        return vm.envOr("BVCC_DEPLOYMENT", string.concat("evidence/deployment-", vm.toString(block.chainid), ".json"));
    }

    function _loadDeployment() internal view returns (Deployment memory d) {
        string memory json = vm.readFile(_deploymentPath());
        require(vm.parseJsonUint(json, ".chainId") == block.chainid, "deployment file is for another chain");
        d.keyFactory = vm.parseJsonAddress(json, ".keyFactory");
        d.signerVerifier = vm.parseJsonAddress(json, ".signerVerifier");
        d.implementation = vm.parseJsonAddress(json, ".implementation");
        d.factory = vm.parseJsonAddress(json, ".factory");
        d.admin = vm.parseJsonAddress(json, ".admin");
        require(d.factory.code.length > 0, "factory not deployed on this chain");
        require(BVCCQuantumWalletFactory(d.factory).implementation() == d.implementation, "factory mismatch");
    }
}
