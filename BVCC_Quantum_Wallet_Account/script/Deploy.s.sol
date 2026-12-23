// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {console} from "forge-std/Script.sol";
import {MLDSAKeyFactory} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {BVCCMLDSA65SignerVerifier} from "../src/BVCCMLDSA65SignerVerifier.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";
import {QuantumCommon} from "./Common.sol";

/// @notice Deploys the BVCC Quantum Wallet 1.0 contracts with CREATE2 through the standard
///         deployer: the key factory, the ML-DSA-65 verifier, the account logic and its
///         factory. Anything already deployed is skipped. Writes the deployment file with
///         "accountVersion": "1.0.0" and the fee wallet.
///
///         Runs on the chains firmware 1.0 signs for. Outside Anvil it deploys only the
///         logic and factory the firmware pins (the device derives its wallet from them), so a
///         different admin or fee wallet fails before anything is sent.
///
///         Environment: BVCC_ADMIN (default: the owner of the BVCC V5 factories),
///                      BVCC_FEE_WALLET (default: the BVCC Smart Wallet V5 fee wallet),
///                      BVCC_DEPLOYMENT (default evidence/deployment-<chainId>.json)
contract Deploy is QuantumCommon {
    /// @dev The logic and factory firmware 1.0 pins: admin = V5_ADMIN and
    ///      fee wallet = V5_FEE_WALLET. The broadcaster keeps no permission.
    address internal constant PINNED_LOGIC = 0x8F33388673ac70561F22981E9B981cf890bE6Ceb;
    address internal constant PINNED_FACTORY = 0x6c8DC03e110423a7F9e3379c693E8184a076493F;

    function run() external {
        _requireDeviceChain();
        _requireEntryPoint();
        require(CREATE2_DEPLOYER.code.length > 0, "CREATE2 deployer missing");
        address admin = vm.envOr("BVCC_ADMIN", V5_ADMIN);
        address feeWallet = vm.envOr("BVCC_FEE_WALLET", V5_FEE_WALLET);
        Deployment memory d = predict(admin, feeWallet);
        if (block.chainid != CHAIN_ANVIL) {
            require(
                d.implementation == PINNED_LOGIC && d.factory == PINNED_FACTORY,
                "Not the deployment firmware 1.0 pins: check BVCC_ADMIN and BVCC_FEE_WALLET"
            );
        }

        vm.startBroadcast();
        if (d.keyFactory.code.length == 0) {
            require(address(new MLDSAKeyFactory{salt: SALT_KEY_FACTORY}()) == d.keyFactory, "key factory address");
        }
        if (d.signerVerifier.code.length == 0) {
            require(
                address(new BVCCMLDSA65SignerVerifier{salt: SALT_VERIFIER}(d.keyFactory)) == d.signerVerifier,
                "verifier address"
            );
        }
        if (d.implementation.code.length == 0) {
            require(
                address(new BVCCQuantumAccount{salt: SALT_LOGIC}(d.signerVerifier, feeWallet)) == d.implementation,
                "logic address"
            );
        }
        if (d.factory.code.length == 0) {
            require(
                address(new BVCCQuantumWalletFactory{salt: SALT_FACTORY}(d.implementation, admin)) == d.factory,
                "factory address"
            );
        }
        vm.stopBroadcast();

        BVCCQuantumAccount logic = BVCCQuantumAccount(payable(d.implementation));
        require(logic.SIGNER_VERIFIER() == d.signerVerifier && logic.BVCC_FEE_WALLET() == feeWallet, "logic wiring");
        (, string memory name, string memory version,,,,) = logic.eip712Domain();
        require(keccak256(bytes(name)) == keccak256("BVCC Quantum Wallet") && keccak256(bytes(version)) == keccak256("1"), "EIP-712 domain");
        require(BVCCQuantumWalletFactory(d.factory).implementation() == d.implementation, "factory wiring");
        require(BVCCQuantumWalletFactory(d.factory).owner() == admin, "factory owner");

        string memory k = "deployment";
        vm.serializeUint(k, "chainId", block.chainid);
        vm.serializeString(k, "accountVersion", logic.ACCOUNT_VERSION());
        vm.serializeAddress(k, "entryPoint", address(ENTRY_POINT));
        vm.serializeAddress(k, "keyFactory", d.keyFactory);
        vm.serializeAddress(k, "signerVerifier", d.signerVerifier);
        vm.serializeAddress(k, "implementation", d.implementation);
        vm.serializeAddress(k, "factory", d.factory);
        vm.serializeAddress(k, "feeWallet", feeWallet);
        vm.serializeAddress(k, "admin", admin);
        vm.serializeBytes32(k, "implementationCodehash", d.implementation.codehash);
        string memory out = vm.serializeBytes32(k, "factoryCodehash", d.factory.codehash);
        string memory path = vm.envOr(
            "BVCC_DEPLOYMENT", string.concat("evidence/deployment-", vm.toString(block.chainid), ".json")
        );
        vm.createDir("evidence", true);
        vm.writeJson(out, _outputPath(path));

        console.log("BVCCQuantumAccount      ", d.implementation);
        console.log("BVCCQuantumWalletFactory", d.factory);
        console.log("admin (kill only)       ", admin);
        console.log("fee wallet              ", feeWallet);
    }
}
