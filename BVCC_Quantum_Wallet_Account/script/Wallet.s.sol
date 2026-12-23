// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {console} from "forge-std/Script.sol";
import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSAKeyFactory, MLDSAKeys} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {BVCCQuantumDigests} from "../src/BVCCQuantumDigests.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";
import {QuantumCommon} from "./Common.sol";

/// @notice Registers the ML-DSA-65 precomputation of the key in a wallet-binding file.
///         Permissionless and idempotent: registerA (~10.5M gas) and registerT (~3.3M gas),
///         two transactions, both under the 2^24 per-transaction cap.
///         Environment: BVCC_BINDING (default evidence/wallet-binding.json)
contract RegisterKey is QuantumCommon {
    function run() external {
        _requireTestChain();
        Deployment memory d = _loadDeployment();
        bytes memory publicKey = vm.parseJsonBytes(vm.readFile(_bindingPath()), ".publicKey");
        require(publicKey.length == 1952, "ML-DSA-65 public key expected");
        bytes32 keyHash = keccak256(publicKey);
        MLDSAKeyFactory keyFactory = MLDSAKeyFactory(d.keyFactory);
        vm.startBroadcast();
        if (!MLDSAKeys.isAStored(d.keyFactory, ML_DSA_65, keyHash)) keyFactory.registerA(ML_DSA_65, publicKey);
        if (!MLDSAKeys.isRegistered(d.keyFactory, ML_DSA_65, keyHash)) keyFactory.registerT(ML_DSA_65, publicKey);
        vm.stopBroadcast();
        require(MLDSAKeys.isRegistered(d.keyFactory, ML_DSA_65, keyHash), "registration incomplete");
        console.log("key registered, publicKeyHash:");
        console.logBytes32(keyHash);
    }
}

/// @notice Creates the wallet of a wallet-binding file (device public key and binding
///         signature) and optionally funds it.
///         Environment: BVCC_BINDING, BVCC_FUND_WEI (default 0)
contract CreateWallet is QuantumCommon {
    function run() external {
        _requireTestChain();
        Deployment memory d = _loadDeployment();
        string memory json = vm.readFile(_bindingPath());
        bytes memory publicKey = vm.parseJsonBytes(json, ".publicKey");
        bytes memory bindingSignature = vm.parseJsonBytes(json, ".bindingSignature");
        require(vm.parseJsonAddress(json, ".factory") == d.factory, "binding signed for another factory");
        require(vm.parseJsonAddress(json, ".implementation") == d.implementation, "binding for another logic");
        BVCCQuantumWalletFactory factory = BVCCQuantumWalletFactory(d.factory);
        address predicted = factory.getWalletAddress(keccak256(publicKey));
        require(predicted == vm.parseJsonAddress(json, ".wallet"), "device and factory disagree on the wallet");
        require(
            BVCCQuantumDigests.binding(predicted, keccak256(publicKey)) == vm.parseJsonBytes32(json, ".bindingDigest"),
            "binding digest mismatch"
        );
        uint256 fund = vm.envOr("BVCC_FUND_WEI", uint256(0));

        vm.startBroadcast();
        address wallet = factory.createWallet(publicKey, bindingSignature);
        if (fund > 0) {
            (bool ok,) = payable(wallet).call{value: fund}("");
            require(ok, "funding failed");
        }
        vm.stopBroadcast();

        require(wallet == predicted, "wallet address");
        require(BVCCQuantumAccount(payable(wallet)).publicKeySha256() == sha256(publicKey), "owner fingerprint");
        console.log("wallet", wallet);
        console.log("owner fingerprint (SHA-256):");
        console.logBytes32(sha256(publicKey));
    }
}

/// @notice Writes an unsigned request for one native transfer from the wallet, for the
///         device to review and sign. No transaction.
///         Environment: BVCC_WALLET, BVCC_TO, BVCC_VALUE_WEI, BVCC_VALID_SECONDS (600),
///         BVCC_VERIFICATION_GAS (3,900,000), BVCC_CALL_GAS (100,000), BVCC_PVG (120,000),
///         BVCC_MAX_FEE_WEI (2 x basefee + priority), BVCC_PRIORITY_FEE_WEI (1,000,000),
///         BVCC_REQUEST (default evidence/userop-request-<chainId>-<nonce>.json)
contract PrepareUserOp is QuantumCommon {
    bytes32 internal constant BATCH_MODE = bytes32(bytes1(0x01));

    struct Request {
        address wallet;
        address to;
        uint256 value;
        uint48 validUntil;
        uint256 verificationGas;
        uint256 callGas;
        uint256 preVerificationGas;
        uint256 maxFee;
        uint256 priorityFee;
    }

    function run() external {
        _requireTestChain();
        _requireEntryPoint();
        Deployment memory d = _loadDeployment();
        Request memory r;
        r.wallet = vm.envAddress("BVCC_WALLET");
        r.to = vm.envAddress("BVCC_TO");
        r.value = vm.envUint("BVCC_VALUE_WEI");
        r.validUntil = uint48(block.timestamp + vm.envOr("BVCC_VALID_SECONDS", uint256(600)));
        r.verificationGas = vm.envOr("BVCC_VERIFICATION_GAS", uint256(3_900_000));
        r.callGas = vm.envOr("BVCC_CALL_GAS", uint256(100_000));
        r.preVerificationGas = vm.envOr("BVCC_PVG", uint256(120_000));
        r.priorityFee = vm.envOr("BVCC_PRIORITY_FEE_WEI", uint256(1_000_000));
        r.maxFee = vm.envOr("BVCC_MAX_FEE_WEI", 2 * block.basefee + r.priorityFee);
        require(r.wallet.code.length > 0, "wallet not deployed");
        require(BVCCQuantumAccount(payable(r.wallet)).SIGNER_VERIFIER() == d.signerVerifier, "not a wallet of this deployment");
        require(
            BVCCQuantumWalletFactory(d.factory).getWalletAddress(BVCCQuantumAccount(payable(r.wallet)).publicKeyHash())
                == r.wallet,
            "wallet not from this factory"
        );

        PackedUserOperation memory op;
        op.sender = r.wallet;
        op.nonce = ENTRY_POINT.getNonce(r.wallet, 0);
        op.callData = abi.encodeWithSelector(
            bytes4(0xe9ae5c53), BATCH_MODE, _singleCall(r.to, r.value)
        );
        op.accountGasLimits = bytes32((r.verificationGas << 128) | r.callGas);
        op.preVerificationGas = r.preVerificationGas;
        op.gasFees = bytes32((r.priorityFee << 128) | r.maxFee);
        bytes32 opHash = ENTRY_POINT.getUserOpHash(op);
        uint256 maxCost = (r.verificationGas + r.callGas + r.preVerificationGas) * r.maxFee;
        require(r.wallet.balance + ENTRY_POINT.balanceOf(r.wallet) >= maxCost + r.value, "wallet cannot pay");

        string memory k = "request";
        vm.serializeString(k, "kind", "BVCC-UOP-v1");
        vm.serializeUint(k, "chainId", block.chainid);
        vm.serializeAddress(k, "entryPoint", address(ENTRY_POINT));
        vm.serializeAddress(k, "factory", d.factory);
        vm.serializeAddress(k, "implementation", d.implementation);
        vm.serializeAddress(k, "sender", op.sender);
        vm.serializeString(k, "nonce", vm.toString(op.nonce));
        vm.serializeBytes(k, "callData", op.callData);
        vm.serializeBytes32(k, "accountGasLimits", op.accountGasLimits);
        vm.serializeString(k, "preVerificationGas", vm.toString(op.preVerificationGas));
        vm.serializeBytes32(k, "gasFees", op.gasFees);
        vm.serializeUint(k, "validUntil", r.validUntil);
        vm.serializeAddress(k, "to", r.to);
        vm.serializeString(k, "valueWei", vm.toString(r.value));
        vm.serializeString(k, "maxGasCostWei", vm.toString(maxCost));
        vm.serializeBytes32(k, "userOpHash", opHash);
        string memory out =
            vm.serializeBytes32(k, "digest", BVCCQuantumDigests.userOperation(opHash, r.validUntil));
        string memory path = vm.envOr(
            "BVCC_REQUEST",
            string.concat("evidence/userop-request-", vm.toString(block.chainid), "-", vm.toString(op.nonce), ".json")
        );
        vm.createDir("evidence", true);
        vm.writeJson(out, path);
        console.log("request written:", path);
        console.log("userOpHash:");
        console.logBytes32(opHash);
    }

    /// @dev abi.encode(Execution[1]) for ERC-7821 batch mode: one call without data.
    function _singleCall(address to, uint256 value) internal pure returns (bytes memory) {
        return abi.encode(uint256(0x20), uint256(1), uint256(0x20), to, value, uint256(0x60), uint256(0));
    }
}

/// @notice Submits a device-signed request through EntryPoint.handleOps from the
///         broadcasting EOA (self-bundling; EntryPoint v0.9 requires an EOA caller).
///         Environment: BVCC_SIGNED (signed request file)
contract SubmitUserOp is QuantumCommon {
    function run() external {
        _requireTestChain();
        _requireEntryPoint();
        string memory json = vm.readFile(vm.envString("BVCC_SIGNED"));
        require(vm.parseJsonUint(json, ".chainId") == block.chainid, "signed for another chain");
        require(vm.parseJsonAddress(json, ".entryPoint") == address(ENTRY_POINT), "another EntryPoint");

        PackedUserOperation memory op;
        op.sender = vm.parseJsonAddress(json, ".sender");
        op.nonce = vm.parseUint(vm.parseJsonString(json, ".nonce"));
        op.callData = vm.parseJsonBytes(json, ".callData");
        op.accountGasLimits = vm.parseJsonBytes32(json, ".accountGasLimits");
        op.preVerificationGas = vm.parseUint(vm.parseJsonString(json, ".preVerificationGas"));
        op.gasFees = vm.parseJsonBytes32(json, ".gasFees");
        uint48 validUntil = uint48(vm.parseJsonUint(json, ".validUntil"));
        bytes memory signature = vm.parseJsonBytes(json, ".signature");
        op.signature = abi.encode(validUntil, signature);

        bytes32 opHash = ENTRY_POINT.getUserOpHash(op);
        require(opHash == vm.parseJsonBytes32(json, ".userOpHash"), "userOpHash differs from the signed request");
        require(block.timestamp <= validUntil, "request expired");

        PackedUserOperation[] memory ops = new PackedUserOperation[](1);
        ops[0] = op;
        vm.startBroadcast();
        ENTRY_POINT.handleOps(ops, payable(msg.sender));
        vm.stopBroadcast();
        console.log("UserOperation submitted for", op.sender);
        console.logBytes32(opHash);
    }
}
