// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {Account as OZAccount} from "@openzeppelin/contracts/account/Account.sol";
import {Execution} from "@openzeppelin/contracts/interfaces/draft-IERC7579.sol";
import {IERC20} from "@openzeppelin/contracts/token/ERC20/IERC20.sol";
import {QuantumBase} from "./Base.t.sol";
import {MockRouter, MockToken} from "./Mocks.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

/// @notice The V5 protocol fee (0.15 %, Agent Wallet rate). The account sits at the test pair
///         0x…b0cc0005 / 0x…b0cc0006, the one the fixtures' `.v08` section was signed for.
contract FeeTest is QuantumBase {
    address internal constant TEST_IMPLEMENTATION = address(uint160(0xb0cc0005));
    address internal constant TEST_FACTORY = address(uint160(0xb0cc0006));
    bytes32 internal constant BATCH_MODE = bytes32(bytes1(0x01));

    BVCCQuantumWalletFactory internal testFactory;
    BVCCQuantumAccount internal wallet;
    MockToken internal usdc;
    MockToken internal weth;
    MockRouter internal router;

    function setUp() public override {
        super.setUp();
        deployCodeTo(
            "BVCCQuantumAccount.sol:BVCCQuantumAccount", abi.encode(SIGNER_VERIFIER, FEE_WALLET), TEST_IMPLEMENTATION
        );
        deployCodeTo(
            "BVCCQuantumWalletFactory.sol:BVCCQuantumWalletFactory",
            abi.encode(TEST_IMPLEMENTATION, ADMIN),
            TEST_FACTORY
        );
        testFactory = BVCCQuantumWalletFactory(TEST_FACTORY);
        _register(pkA);
        wallet = BVCCQuantumAccount(
            payable(testFactory.createWallet(pkA, vm.parseJsonBytes(fx, ".v08.bindingSignatureA")))
        );
        vm.deal(address(wallet), 10 ether);
        usdc = new MockToken("USDC", 6);
        weth = new MockToken("WETH", 18);
        router = new MockRouter();
    }

    function _execute(Execution[] memory calls) internal {
        vm.prank(address(ENTRY_POINT));
        wallet.execute(BATCH_MODE, abi.encode(calls));
    }

    function _one(address target, uint256 value, bytes memory data) internal pure returns (Execution[] memory calls) {
        calls = new Execution[](1);
        calls[0] = Execution(target, value, data);
    }

    function test_Fee_Identity() public view {
        assertEq(address(wallet), vm.parseJsonAddress(fx, ".v08.walletA"), "device-derivable address");
        assertEq(wallet.BVCC_FEE_WALLET(), FEE_WALLET);
        assertEq(wallet.FEE_NUMERATOR(), 1500);
        assertEq(wallet.ACCOUNT_VERSION(), "1.0.0");
        assertEq(wallet.walletType(), 2);
        assertEq(wallet.publicKeySha256(), sha256(pkA));
        assertEq(testFactory.implementation(), TEST_IMPLEMENTATION);
        assertEq(testFactory.signerVerifier(), SIGNER_VERIFIER);
    }

    function test_Fee_HandleOps_NativeSendChargesFee() public {
        PackedUserOperation memory op = _fixtureOp();
        op.sender = address(wallet);
        op.callData = vm.parseJsonBytes(fx, ".v08.userOp.callData");
        op.signature = vm.parseJsonBytes(fx, ".v08.userOp.userOpSignatureA");
        assertEq(ENTRY_POINT.getUserOpHash(op), vm.parseJsonBytes32(fx, ".v08.userOp.userOpHash"));
        _handle(op);
        assertEq(RECIPIENT.balance, 1 ether - 0.0015 ether, "recipient gets value minus 0.15 %");
        assertEq(FEE_WALLET.balance, 0.0015 ether, "fee wallet");
    }

    function test_Fee_NativeSendFeeOutOfValue() public {
        _execute(_one(RECIPIENT, 2 ether, ""));
        assertEq(RECIPIENT.balance, 2 ether - 0.003 ether);
        assertEq(FEE_WALLET.balance, 0.003 ether);
    }

    function test_Fee_Erc20TransferFeeOnTop() public {
        usdc.mint(address(wallet), 1_000e6);
        _execute(_one(address(usdc), 0, abi.encodeCall(IERC20.transfer, (RECIPIENT, 100e6))));
        assertEq(usdc.balanceOf(RECIPIENT), 100e6, "recipient gets the full amount");
        assertEq(usdc.balanceOf(FEE_WALLET), 0.15e6, "fee 0.15 % on top");
        assertEq(usdc.balanceOf(address(wallet)), 1_000e6 - 100e6 - 0.15e6);
    }

    function test_Fee_Erc20TransferNeedsBalanceForFee() public {
        usdc.mint(address(wallet), 100e6);
        vm.prank(address(ENTRY_POINT));
        vm.expectRevert(BVCCQuantumAccount.InsufficientBalanceForFee.selector);
        wallet.execute(BATCH_MODE, abi.encode(_one(address(usdc), 0, abi.encodeCall(IERC20.transfer, (RECIPIENT, 100e6)))));
    }

    function test_Fee_SwapBatchFeeOnOutputToken() public {
        usdc.mint(address(wallet), 500e6);
        weth.mint(address(router), 100e18);
        Execution[] memory calls = new Execution[](2);
        calls[0] = Execution(address(usdc), 0, abi.encodeCall(IERC20.approve, (address(router), 100e6)));
        calls[1] = Execution(
            address(router),
            0,
            abi.encodeCall(MockRouter.swap, (address(usdc), address(weth), 100e6, address(wallet), 40e18))
        );
        _execute(calls);
        assertEq(usdc.balanceOf(address(wallet)), 400e6, "input debited, no fee on the input");
        assertEq(weth.balanceOf(FEE_WALLET), 0.06e18, "fee 0.15 % of the output");
        assertEq(weth.balanceOf(address(wallet)), 40e18 - 0.06e18);
    }

    function test_Fee_OnlyEntryPointOrSelfExecutes() public {
        vm.expectRevert(abi.encodeWithSelector(OZAccount.AccountUnauthorized.selector, address(this)));
        wallet.execute(BATCH_MODE, abi.encode(_one(RECIPIENT, 1 ether, "")));
    }

    function test_Fee_RejectsZeroFeeWallet() public {
        vm.expectRevert(BVCCQuantumAccount.InvalidFeeWallet.selector);
        new BVCCQuantumAccount(SIGNER_VERIFIER, address(0));
    }

    function test_Fee_ForeignKeyRejected() public {
        PackedUserOperation memory op = _fixtureOp();
        op.sender = address(wallet);
        op.callData = vm.parseJsonBytes(fx, ".v08.userOp.callData");
        op.signature = vm.parseJsonBytes(fx, ".userOp.userOpSignatureB"); // foreign key
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }
}
