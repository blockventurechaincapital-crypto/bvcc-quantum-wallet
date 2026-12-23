// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {IERC1271} from "@openzeppelin/contracts/interfaces/IERC1271.sol";
import {console} from "forge-std/console.sol";
import {QuantumBase} from "./Base.t.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

/// @notice ERC-1271 signatures in the ERC-7739 format (dApp sign-in and permits). The account
///         sits at the test pair the fixtures' `.v10` section was signed for. The signatures come from
///         tools/gen-fixtures.mjs, which computes every digest with the console's eth.js and
///         signs it with synthetic key A as the device will (context "BVCC-QW-v1").
contract ERC1271Test is QuantumBase {
    address internal constant TEST_IMPLEMENTATION = address(uint160(0xb0cc0007));
    address internal constant TEST_FACTORY = address(uint160(0xb0cc0008));
    address internal constant OTHER_FACTORY = address(uint160(0xb0cc0009));
    bytes4 internal constant MAGIC = IERC1271.isValidSignature.selector; // 0x1626ba7e
    bytes4 internal constant INVALID = 0xffffffff;

    BVCCQuantumWalletFactory internal testFactory;
    BVCCQuantumAccount internal wallet;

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
            payable(testFactory.createWallet(pkA, vm.parseJsonBytes(fx, ".v10.bindingSignatureA")))
        );
        vm.deal(address(wallet), 10 ether);
    }

    function _check(BVCCQuantumAccount account, string memory hashKey, string memory sigKey)
        internal
        view
        returns (bytes4)
    {
        return account.isValidSignature(vm.parseJsonBytes32(fx, hashKey), vm.parseJsonBytes(fx, sigKey));
    }

    // ------------------------------------------------------------------ identity

    function test_ERC1271_Identity() public view {
        assertEq(address(wallet), vm.parseJsonAddress(fx, ".v10.walletA"), "device-derivable address");
        assertEq(wallet.walletType(), 2, "walletType unchanged: one bundler for every BVCC wallet");
        assertEq(wallet.BVCC_FEE_WALLET(), FEE_WALLET);
        assertEq(wallet.publicKeySha256(), sha256(pkA));
        (, string memory name, string memory version, uint256 chainId, address verifyingContract,,) =
            wallet.eip712Domain();
        assertEq(name, "BVCC Quantum Wallet");
        assertEq(version, "1");
        assertEq(chainId, 31337);
        assertEq(verifyingContract, address(wallet), "the clone's own address, not the logic's");
    }

    // ------------------------------------------------------------------ personal_sign (sign-in)

    function test_ERC1271_PersonalSign_SignIn() public view {
        assertEq(_check(wallet, ".v10.personal.hash", ".v10.personal.signatureA"), MAGIC);
    }

    function test_ERC1271_PersonalSign_OtherKeyRejected() public view {
        assertEq(_check(wallet, ".v10.personal.hash", ".v10.personal.signatureB"), INVALID);
    }

    function test_ERC1271_PersonalSign_OtherChainRejected() public {
        vm.chainId(421614);
        assertEq(_check(wallet, ".v10.personal.hash", ".v10.personal.signatureA"), INVALID);
    }

    /// The same key owns a second wallet (another factory): the signature is bound to the first.
    function test_ERC1271_PersonalSign_OtherAccountRejected() public {
        deployCodeTo(
            "BVCCQuantumWalletFactory.sol:BVCCQuantumWalletFactory",
            abi.encode(TEST_IMPLEMENTATION, ADMIN),
            OTHER_FACTORY
        );
        BVCCQuantumAccount other = BVCCQuantumAccount(
            payable(BVCCQuantumWalletFactory(OTHER_FACTORY)
                    .createWallet(pkA, vm.parseJsonBytes(fx, ".v10.bindingSignatureAOtherFactory")))
        );
        assertEq(address(other), vm.parseJsonAddress(fx, ".v10.walletAOtherFactory"));
        assertEq(_check(other, ".v10.personal.hash", ".v10.personal.signatureA"), INVALID);
        assertEq(_check(wallet, ".v10.personal.hash", ".v10.personal.signatureA"), MAGIC);
    }

    /// A signature over the bare EIP-191 hash (not nested in the account's domain) is refused.
    function test_ERC1271_RawHashSignatureRejected() public view {
        assertEq(_check(wallet, ".v10.personal.hash", ".v10.personal.rawHashSignatureA"), INVALID);
    }

    function test_ERC1271_PersonalSign_OtherMessageRejected() public view {
        assertEq(_check(wallet, ".v10.permit2.hash", ".v10.personal.signatureA"), INVALID);
    }

    // ------------------------------------------------------------------ typed data (permits)

    function test_ERC1271_Permit2Single() public view {
        assertEq(_check(wallet, ".v10.permit2.hash", ".v10.permit2.signatureA"), MAGIC);
    }

    function test_ERC1271_Permit2612() public view {
        assertEq(_check(wallet, ".v10.permit2612.hash", ".v10.permit2612.signatureA"), MAGIC);
    }

    function test_ERC1271_PermitForOtherHashRejected() public view {
        assertEq(_check(wallet, ".v10.permit2612.hash", ".v10.permit2.signatureA"), INVALID);
    }

    /// Changing the contents hash inside the signature breaks hash == hashTypedData(app, contents).
    function test_ERC1271_PermitTamperedContentsRejected() public view {
        bytes memory sig = vm.parseJsonBytes(fx, ".v10.permit2.signatureA");
        sig[3309 + 32] = bytes1(uint8(sig[3309 + 32]) ^ 1); // first byte of contentsHash
        assertEq(wallet.isValidSignature(vm.parseJsonBytes32(fx, ".v10.permit2.hash"), sig), INVALID);
    }

    /// Typed data the device signs blind (BLIND TYPED DATA): any EIP-712 type and domain, salt
    /// included, in the same ERC-7739 envelope as the permits.
    function test_ERC1271_BlindTypedData() public view {
        assertEq(_check(wallet, ".v10.blindTyped.hash", ".v10.blindTyped.signatureA"), MAGIC);
    }

    function test_ERC1271_BlindTypedDataForOtherHashRejected() public view {
        assertEq(_check(wallet, ".v10.permit2.hash", ".v10.blindTyped.signatureA"), INVALID);
    }

    function test_ERC1271_PermitOtherChainRejected() public {
        vm.chainId(421614);
        assertEq(_check(wallet, ".v10.permit2.hash", ".v10.permit2.signatureA"), INVALID);
    }

    // ------------------------------------------------------------------ separation from UserOperations

    function _op() internal view returns (PackedUserOperation memory op) {
        op = _fixtureOp();
        op.sender = address(wallet);
        op.callData = vm.parseJsonBytes(fx, ".v10.userOp.callData");
        op.signature = vm.parseJsonBytes(fx, ".v10.userOp.userOpSignatureA");
    }

    function test_ERC1271_UserOperationStillWorks() public {
        PackedUserOperation memory op = _op();
        assertEq(ENTRY_POINT.getUserOpHash(op), vm.parseJsonBytes32(fx, ".v10.userOp.userOpHash"));
        _handle(op);
        assertEq(RECIPIENT.balance, 1 ether - 0.0015 ether, "recipient gets value minus 0.15 %");
        assertEq(FEE_WALLET.balance, 0.0015 ether);
    }

    /// A UserOperation authorization never passes as an ERC-1271 signature.
    function test_ERC1271_UserOpSignatureIsNotERC1271() public view {
        bytes memory sig = vm.parseJsonBytes(fx, ".v10.userOp.mldsaSignatureA");
        assertEq(wallet.isValidSignature(vm.parseJsonBytes32(fx, ".v10.userOp.digest"), sig), INVALID);
        assertEq(wallet.isValidSignature(vm.parseJsonBytes32(fx, ".v10.userOp.userOpHash"), sig), INVALID);
    }

    /// An ERC-1271 signature never authorizes a UserOperation.
    function test_ERC1271_ERC1271SignatureIsNotUserOp() public {
        PackedUserOperation memory op = _op();
        op.signature = _wrap(uint48(vm.parseJsonUint(fx, ".userOp.validUntil")), vm.parseJsonBytes(fx, ".v10.personal.signatureA"));
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }

    // ------------------------------------------------------------------ ERC-7739 detection and gas

    function test_ERC1271_ERC7739Detection() public view {
        bytes32 probe = 0x7739773977397739773977397739773977397739773977397739773977397739;
        assertEq(wallet.isValidSignature(probe, ""), bytes4(0x77390001));
    }

    function test_ERC1271_IsValidSignatureGas() public view {
        bytes32 hash = vm.parseJsonBytes32(fx, ".v10.personal.hash");
        bytes memory sig = vm.parseJsonBytes(fx, ".v10.personal.signatureA");
        uint256 before = gasleft();
        bytes4 result = wallet.isValidSignature(hash, sig);
        uint256 used = before - gasleft();
        console.log("isValidSignature (personal_sign) gas:", used);
        assertEq(result, MAGIC);
        assertLt(used, 4_500_000, "fits the eth_call limits of public RPCs");
    }
}
