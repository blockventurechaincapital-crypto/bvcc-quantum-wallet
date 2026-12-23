// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {QuantumBase} from "./Base.t.sol";
import {BVCCQuantumDigests} from "../src/BVCCQuantumDigests.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";

/// @notice Replays signatures recorded from the physical wallet (test addresses 0x…b0cc0003/4) through the
///         real EntryPoint v0.9: wallet creation with the device's binding, the device's
///         UserOperation, and its rejection when altered, expired or replayed.
///         The recorded signatures are in test/fixtures/hardware-v0.7.json.
contract HardwareReplayTest is QuantumBase {
    string internal constant FIXTURE = "test/fixtures/hardware-v0.7.json";
    bytes32 internal constant TEST_IDENTITY = 0x25710f5f9fc38a8a7e8208339fe32d29fb3971a76e9e5494f9feb9f083a0a3ac;

    string internal hw;
    bytes internal devicePublicKey;
    address internal deviceWallet;

    function setUp() public override {
        super.setUp();
        if (!vm.exists(FIXTURE)) return;
        hw = vm.readFile(FIXTURE);
        devicePublicKey = vm.parseJsonBytes(hw, ".publicKey");
        deviceWallet = vm.parseJsonAddress(hw, ".wallet");
        assertEq(sha256(devicePublicKey), TEST_IDENTITY, "physical test identity");
        assertEq(vm.parseJsonAddress(hw, ".factory"), FACTORY);
        assertEq(vm.parseJsonAddress(hw, ".implementation"), IMPLEMENTATION);
    }

    function _skipWithoutFixture() internal {
        vm.skip(!vm.exists(FIXTURE));
    }

    function _createDeviceWallet() internal returns (BVCCQuantumAccount wallet) {
        _register(devicePublicKey);
        wallet = BVCCQuantumAccount(
            payable(factory.createWallet(devicePublicKey, vm.parseJsonBytes(hw, ".bindingSignature")))
        );
        vm.deal(address(wallet), 1 ether);
    }

    function _deviceOp() internal view returns (PackedUserOperation memory op) {
        op.sender = vm.parseJsonAddress(hw, ".userOp.sender");
        op.nonce = vm.parseUint(vm.parseJsonString(hw, ".userOp.nonce"));
        op.callData = vm.parseJsonBytes(hw, ".userOp.callData");
        op.accountGasLimits = vm.parseJsonBytes32(hw, ".userOp.accountGasLimits");
        op.preVerificationGas = vm.parseUint(vm.parseJsonString(hw, ".userOp.preVerificationGas"));
        op.gasFees = vm.parseJsonBytes32(hw, ".userOp.gasFees");
        op.signature = vm.parseJsonBytes(hw, ".userOp.userOpSignature");
    }

    function test_Hardware_BindingCreatesTheDeviceWallet() public {
        _skipWithoutFixture();
        assertEq(factory.getWalletAddress(keccak256(devicePublicKey)), deviceWallet, "device-derived address");
        assertEq(
            BVCCQuantumDigests.binding(deviceWallet, keccak256(devicePublicKey)),
            vm.parseJsonBytes32(hw, ".bindingDigest"),
            "binding digest"
        );
        BVCCQuantumAccount wallet = _createDeviceWallet();
        assertEq(address(wallet), deviceWallet);
        assertEq(wallet.publicKeySha256(), TEST_IDENTITY);
    }

    function test_Hardware_SignedOperationExecutes() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        PackedUserOperation memory op = _deviceOp();
        assertEq(ENTRY_POINT.getUserOpHash(op), vm.parseJsonBytes32(hw, ".userOp.userOpHash"), "device userOpHash");
        uint256 before = RECIPIENT.balance;
        _handle(op);
        assertEq(RECIPIENT.balance - before, 0.01 ether - 0.000015 ether, "physically approved transfer, minus the fee");
        _expectFailedOp("AA25 invalid account nonce");
        _handle(op);
    }

    function test_Hardware_AlteredOperationRejected() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        PackedUserOperation memory op = _deviceOp();
        op.callData[254] ^= 0x01; // value
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }

    function test_Hardware_ExpiredOperationRejected() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        vm.warp(vm.parseJsonUint(hw, ".userOp.validUntil") + 1);
        _expectFailedOp("AA22 expired or not due");
        _handle(_deviceOp());
    }

    function test_Hardware_SignatureUselessForAnotherKey() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        _register(pkB);
        assertEq(factory.createWallet(pkB, vm.parseJsonBytes(fx, ".binding.signatureBOwn")), walletB);
        vm.deal(walletB, 1 ether);
        PackedUserOperation memory op = _deviceOp();
        op.sender = walletB; // the device signed for its own wallet only
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }
}
