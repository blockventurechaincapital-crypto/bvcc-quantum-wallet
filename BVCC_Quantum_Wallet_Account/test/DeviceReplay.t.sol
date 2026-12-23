// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {IERC20} from "@openzeppelin/contracts/token/ERC20/IERC20.sol";
import {QuantumBase} from "./Base.t.sol";
import {MockSwapRouter02, MockToken} from "./Mocks.sol";
import {BVCCQuantumDigests} from "../src/BVCCQuantumDigests.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

/// @notice Replays a recorded device acceptance run through the real
///         EntryPoint v0.9: the device's binding creates its wallet on the test logic
///         0x…b0cc0005, and its approve + exactInputSingle batch swaps 10 USDC for WETH,
///         paying the 0.15 % protocol fee on the WETH received. Mock USDC, WETH and
///         SwapRouter02 sit at the Arbitrum Sepolia addresses the firmware names.
abstract contract DeviceReplayBase is QuantumBase {
    address internal constant TEST_IMPLEMENTATION = address(uint160(0xb0cc0005));
    address internal constant TEST_FACTORY = address(uint160(0xb0cc0006));
    address internal constant USDC = 0x75faf114eafb1BDbe2F0316DF893fd58CE46AA4d;
    address internal constant WETH = 0x980B62Da83eFf3D4576C647993b0c1D7faf17c73;
    address internal constant ROUTER = 0x101F443B4d1b059569D643917553c771E1b9663E;

    string internal dev;
    bytes internal devicePublicKey;
    address internal deviceWallet;
    BVCCQuantumWalletFactory internal testFactory;

    function _fixture() internal pure virtual returns (string memory);

    /// @dev Extra checks on the fixture's key (the physical test identity).
    function _checkIdentity() internal view virtual {}

    function setUp() public override {
        super.setUp();
        if (!vm.exists(_fixture())) return;
        dev = vm.readFile(_fixture());
        devicePublicKey = vm.parseJsonBytes(dev, ".publicKey");
        deviceWallet = vm.parseJsonAddress(dev, ".wallet");
        assertEq(sha256(devicePublicKey), vm.parseJsonBytes32(dev, ".publicKeySha256"), "fixture key");
        assertEq(vm.parseJsonAddress(dev, ".factory"), TEST_FACTORY);
        assertEq(vm.parseJsonAddress(dev, ".implementation"), TEST_IMPLEMENTATION);
        _checkIdentity();
        deployCodeTo(
            "BVCCQuantumAccount.sol:BVCCQuantumAccount", abi.encode(SIGNER_VERIFIER, FEE_WALLET), TEST_IMPLEMENTATION
        );
        deployCodeTo(
            "BVCCQuantumWalletFactory.sol:BVCCQuantumWalletFactory",
            abi.encode(TEST_IMPLEMENTATION, ADMIN),
            TEST_FACTORY
        );
        testFactory = BVCCQuantumWalletFactory(TEST_FACTORY);
        deployCodeTo("Mocks.sol:MockToken", abi.encode("USDC", uint8(6)), USDC);
        deployCodeTo("Mocks.sol:MockToken", abi.encode("WETH", uint8(18)), WETH);
        deployCodeTo("Mocks.sol:MockSwapRouter02", ROUTER);
    }

    function _skipWithoutFixture() internal {
        vm.skip(!vm.exists(_fixture()));
    }

    function _createDeviceWallet() internal returns (BVCCQuantumAccount wallet) {
        _register(devicePublicKey);
        wallet = BVCCQuantumAccount(
            payable(testFactory.createWallet(devicePublicKey, vm.parseJsonBytes(dev, ".bindingSignature")))
        );
        vm.deal(address(wallet), 1 ether);
        MockToken(USDC).mint(address(wallet), 100e6);
        MockToken(WETH).mint(ROUTER, 1 ether);
    }

    function _deviceOp() internal view returns (PackedUserOperation memory op) {
        op.sender = vm.parseJsonAddress(dev, ".userOp.sender");
        op.nonce = vm.parseUint(vm.parseJsonString(dev, ".userOp.nonce"));
        op.callData = vm.parseJsonBytes(dev, ".userOp.callData");
        op.accountGasLimits = vm.parseJsonBytes32(dev, ".userOp.accountGasLimits");
        op.preVerificationGas = vm.parseUint(vm.parseJsonString(dev, ".userOp.preVerificationGas"));
        op.gasFees = vm.parseJsonBytes32(dev, ".userOp.gasFees");
        op.signature = vm.parseJsonBytes(dev, ".userOp.userOpSignature");
    }

    function test_Device_RouterDoubleHasTheSwapRouter02Selector() public pure {
        assertEq(MockSwapRouter02.exactInputSingle.selector, bytes4(0x04e45aaf));
    }

    function test_Device_BindingCreatesTheWallet() public {
        _skipWithoutFixture();
        assertEq(testFactory.getWalletAddress(keccak256(devicePublicKey)), deviceWallet, "device-derived address");
        assertEq(
            BVCCQuantumDigests.binding(deviceWallet, keccak256(devicePublicKey)),
            vm.parseJsonBytes32(dev, ".bindingDigest"),
            "binding digest"
        );
        BVCCQuantumAccount wallet = _createDeviceWallet();
        assertEq(address(wallet), deviceWallet);
        assertEq(wallet.publicKeySha256(), sha256(devicePublicKey));
        assertEq(wallet.FEE_NUMERATOR(), 1500);
    }

    function test_Device_SwapBatchExecutesWithFee() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        PackedUserOperation memory op = _deviceOp();
        assertEq(ENTRY_POINT.getUserOpHash(op), vm.parseJsonBytes32(dev, ".userOp.userOpHash"), "device userOpHash");
        _handle(op);
        uint256 out = MockSwapRouter02(ROUTER).AMOUNT_OUT();
        uint256 fee = out * 1500 / 1_000_000;
        assertEq(IERC20(USDC).balanceOf(deviceWallet), 90e6, "10 USDC sold, no fee on the input");
        assertEq(IERC20(USDC).allowance(deviceWallet, ROUTER), 0, "approval used up");
        assertEq(IERC20(WETH).balanceOf(FEE_WALLET), fee, "0.15 % of the WETH received");
        assertEq(IERC20(WETH).balanceOf(deviceWallet), out - fee);
        assertGe(out - fee, 0.0031 ether - fee, "at least the minimum the device showed, less its fee");
        _expectFailedOp("AA25 invalid account nonce");
        _handle(op);
    }

    function test_Device_AlteredSwapRejected() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        PackedUserOperation memory op = _deviceOp();
        // Last byte of amountOutMinimum: swap data (228 bytes, padded to 256) ends the callData.
        op.callData[op.callData.length - 256 + 4 + 6 * 32 - 1] ^= 0x01;
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }

    function test_Device_ExpiredOperationRejected() public {
        _skipWithoutFixture();
        _createDeviceWallet();
        vm.warp(vm.parseJsonUint(dev, ".userOp.validUntil") + 1);
        _expectFailedOp("AA22 expired or not due");
        _handle(_deviceOp());
    }
}

/// @notice The same path answered by synthetic key A.
contract SyntheticDeviceReplayTest is DeviceReplayBase {
    function _fixture() internal pure override returns (string memory) {
        return "test/fixtures/synthetic-device-v0.8.json";
    }
}

/// @notice The physical wallet's recorded answers (test/fixtures/hardware-v0.8.json).
contract HardwareDeviceReplayTest is DeviceReplayBase {
    bytes32 internal constant TEST_IDENTITY = 0x25710f5f9fc38a8a7e8208339fe32d29fb3971a76e9e5494f9feb9f083a0a3ac;

    function _fixture() internal pure override returns (string memory) {
        return "test/fixtures/hardware-v0.8.json";
    }

    function _checkIdentity() internal view override {
        assertEq(sha256(devicePublicKey), TEST_IDENTITY, "physical test identity");
    }
}
