// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Vm} from "forge-std/Vm.sol";
import {IEntryPoint, PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {Account as OZAccount} from "@openzeppelin/contracts/account/Account.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {Initializable} from "@openzeppelin/contracts/proxy/utils/Initializable.sol";
import {QuantumBase} from "./Base.t.sol";
import {BVCCQuantumDigests} from "../src/BVCCQuantumDigests.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

/// @notice Wallet creation and UserOperations through the real EntryPoint v0.9.
contract EntryPointFlowTest is QuantumBase {
    bytes32 internal constant USER_OPERATION_EVENT =
        keccak256("UserOperationEvent(bytes32,address,address,uint256,bool,uint256,uint256)");

    // ------------------------------------------------------------ fixture integrity

    /// @dev The off-chain encoders (tools/bvcc-eth.mjs, firmware vectors) agree with the chain.
    function test_FixtureDigestsMatchContracts() public view {
        assertEq(factory.getWalletAddress(keccak256(pkA)), walletA, "CREATE2 clone address");
        assertEq(factory.getWalletAddress(keccak256(pkB)), walletB, "CREATE2 clone address B");
        assertEq(
            BVCCQuantumDigests.binding(walletA, keccak256(pkA)), vm.parseJsonBytes32(fx, ".binding.digest"), "binding"
        );
        bytes32 opHash = ENTRY_POINT.getUserOpHash(_fixtureOp());
        assertEq(opHash, vm.parseJsonBytes32(fx, ".userOp.userOpHash"), "EntryPoint v0.9 userOpHash");
        uint48 validUntil = uint48(vm.parseJsonUint(fx, ".userOp.validUntil"));
        assertEq(
            BVCCQuantumDigests.userOperation(opHash, validUntil), vm.parseJsonBytes32(fx, ".userOp.digest"), "op digest"
        );
        bytes memory wrapped = _wrap(validUntil, vm.parseJsonBytes(fx, ".userOp.signatureA"));
        assertEq(wrapped, vm.parseJsonBytes(fx, ".userOp.userOpSignatureA"), "signature wrapper");
        assertEq(wrapped.length, logic.USER_OP_SIGNATURE_BYTES());
    }

    // ------------------------------------------------------------ creation

    function test_CreateWallet_WithBinding() public {
        _register(pkA);
        bytes memory bind = vm.parseJsonBytes(fx, ".binding.signatureA");
        vm.expectEmit(true, true, false, true, FACTORY);
        emit BVCCQuantumWalletFactory.WalletCreated(walletA, keccak256(pkA), sha256(pkA));
        address wallet = factory.createWallet(pkA, bind);
        assertEq(wallet, walletA);
        BVCCQuantumAccount account = BVCCQuantumAccount(payable(wallet));
        assertEq(account.publicKeyHash(), keccak256(pkA));
        assertEq(account.publicKeySha256(), sha256(pkA));
        assertEq(account.signer(), abi.encodePacked(SIGNER_VERIFIER, keccak256(pkA)));
        assertEq(address(account.entryPoint()), address(ENTRY_POINT));
        assertEq(account.walletType(), 2);
        // Idempotent: a second call returns the same wallet and changes nothing.
        assertEq(factory.createWallet(pkA, ""), wallet);
        // A clone initializes once.
        vm.expectRevert(Initializable.InvalidInitialization.selector);
        account.initialize(pkA, bind);
    }

    function test_CreateWallet_RejectsForeignKeyBinding() public {
        _register(pkA);
        vm.expectRevert(BVCCQuantumAccount.InvalidBindingSignature.selector);
        factory.createWallet(pkA, vm.parseJsonBytes(fx, ".binding.signatureB"));
    }

    function test_CreateWallet_RejectsBindingForAnotherWallet() public {
        _register(pkA);
        vm.expectRevert(BVCCQuantumAccount.InvalidBindingSignature.selector);
        factory.createWallet(pkA, vm.parseJsonBytes(fx, ".binding.signatureAForOtherWallet"));
    }

    function test_CreateWallet_RejectsMalformedBinding() public {
        _register(pkA);
        bytes memory bind = vm.parseJsonBytes(fx, ".binding.signatureA");
        bind[100] ^= 0x01;
        vm.expectRevert(BVCCQuantumAccount.InvalidBindingSignature.selector);
        factory.createWallet(pkA, bind);
        vm.expectRevert(BVCCQuantumAccount.InvalidBindingSignature.selector);
        factory.createWallet(pkA, "");
    }

    function test_CreateWallet_RequiresPrecomputation() public {
        bytes memory bind = vm.parseJsonBytes(fx, ".binding.signatureA");
        vm.expectRevert(abi.encodeWithSelector(BVCCQuantumWalletFactory.KeyNotPrecomputed.selector, keccak256(pkA)));
        factory.createWallet(pkA, bind);
        // Â alone is not enough: every data contract must exist.
        keyFactory.registerA(ML_DSA_65, pkA);
        vm.expectRevert(abi.encodeWithSelector(BVCCQuantumWalletFactory.KeyNotPrecomputed.selector, keccak256(pkA)));
        factory.createWallet(pkA, bind);
    }

    function test_CreateWallet_RejectsWrongKeyLength() public {
        vm.expectRevert(BVCCQuantumWalletFactory.InvalidPublicKey.selector);
        factory.createWallet(new bytes(1951), "");
    }

    function test_Factory_KillStopsCreation() public {
        _register(pkA);
        vm.prank(ADMIN);
        factory.kill();
        vm.expectRevert(BVCCQuantumWalletFactory.FactoryKilledError.selector);
        factory.createWallet(pkA, vm.parseJsonBytes(fx, ".binding.signatureA"));
    }

    function test_LogicContractCannotBeUsed() public {
        assertEq(logic.signer().length, 0);
        vm.expectRevert(Initializable.InvalidInitialization.selector);
        logic.initialize(pkA, vm.parseJsonBytes(fx, ".binding.signatureA"));
        vm.prank(address(ENTRY_POINT));
        assertEq(logic.validateUserOp(_fixtureOp(), bytes32(0), 0) & 1, 1);
    }

    // ------------------------------------------------------------ UserOperations

    function test_HandleOps_ValidOperation() public {
        _createWalletA();
        uint256 before = RECIPIENT.balance;
        vm.recordLogs();
        _handle(_fixtureOp());
        assertEq(RECIPIENT.balance - before, 0.01 ether - 0.000015 ether, "recipient paid, minus the 0.15 % fee");
        assertEq(FEE_WALLET.balance, 0.000015 ether, "protocol fee");
        assertEq(ENTRY_POINT.getNonce(walletA, 0), 1, "nonce advanced");
        Vm.Log[] memory logs = vm.getRecordedLogs();
        bool seen;
        for (uint256 i = 0; i < logs.length; i++) {
            if (logs[i].topics[0] == USER_OPERATION_EVENT && logs[i].emitter == address(ENTRY_POINT)) {
                (, bool success,,) = abi.decode(logs[i].data, (uint256, bool, uint256, uint256));
                assertTrue(success, "UserOperationEvent.success");
                seen = true;
            }
        }
        assertTrue(seen, "UserOperationEvent emitted");
    }

    function test_HandleOps_RejectsForeignKey() public {
        _createWalletA();
        PackedUserOperation memory op = _fixtureOp();
        op.signature = vm.parseJsonBytes(fx, ".userOp.userOpSignatureB");
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }

    function test_HandleOps_RejectsSignatureMovedToAnotherWallet() public {
        _createWalletA();
        _register(pkB);
        address wallet = factory.createWallet(pkB, vm.parseJsonBytes(fx, ".binding.signatureBOwn"));
        assertEq(wallet, walletB);
        vm.deal(walletB, 1 ether);
        PackedUserOperation memory op = _fixtureOp();
        op.sender = walletB; // signature of key A for wallet A
        _expectFailedOp("AA24 signature error");
        _handle(op);
    }

    function test_HandleOps_RejectsAlteredOperation() public {
        _createWalletA();
        uint48 validUntil = uint48(vm.parseJsonUint(fx, ".userOp.validUntil"));
        bytes memory sigA = vm.parseJsonBytes(fx, ".userOp.signatureA");
        for (uint256 variant = 0; variant < 8; variant++) {
            uint256 snapshot = vm.snapshotState();
            PackedUserOperation memory op = _fixtureOp();
            // callData = selector ‖ mode ‖ 0x40 ‖ len ‖ [0x20, 1, 0x20, target, value, 0x60, 0]
            if (variant == 0) op.callData[254] ^= 0x01; // value word, bytes 228..259
            if (variant == 1) op.callData[220] ^= 0x01; // target address, bytes 208..227
            if (variant == 2) op.nonce = 1 << 64; // another nonce key, sequence 0
            if (variant == 3) op.accountGasLimits = _packGas(4_500_001, 100_000);
            if (variant == 4) op.preVerificationGas += 1;
            if (variant == 5) op.gasFees = _packGas(1_000_000_000, 2_000_000_001);
            if (variant == 6) op.signature = _wrap(validUntil + 1, sigA); // extend the expiry
            if (variant == 7) {
                bytes memory s = vm.parseJsonBytes(fx, ".userOp.signatureA");
                s[1000] ^= 0x10;
                op.signature = _wrap(validUntil, s);
            }
            _expectFailedOp("AA24 signature error");
            _handle(op);
            vm.revertToState(snapshot);
        }
    }

    function test_HandleOps_RejectsExpiredOperation() public {
        _createWalletA();
        vm.warp(vm.parseJsonUint(fx, ".userOp.validUntil") + 1);
        _expectFailedOp("AA22 expired or not due");
        _handle(_fixtureOp());
    }

    function test_HandleOps_AcceptsAtLastValidSecond() public {
        _createWalletA();
        vm.warp(vm.parseJsonUint(fx, ".userOp.validUntil"));
        _handle(_fixtureOp());
        assertEq(ENTRY_POINT.getNonce(walletA, 0), 1);
    }

    function test_HandleOps_RejectsReplay() public {
        _createWalletA();
        _handle(_fixtureOp());
        _expectFailedOp("AA25 invalid account nonce");
        _handle(_fixtureOp());
    }

    function test_HandleOps_RejectsWalletThatDoesNotExist() public {
        _expectFailedOp("AA20 account not deployed");
        _handle(_fixtureOp());
    }

    /// @dev Regression: a valid signature under a verificationGasLimit too small for
    ///      ML-DSA must surface as AA23 (account reverts when the verifier runs out of
    ///      gas), not as AA24, so gas estimation cannot settle on a short limit.
    function test_HandleOps_LowVerificationGasSurfacesAsRevert() public {
        _createWalletA();
        PackedUserOperation memory op = _fixtureOp();
        op.accountGasLimits = vm.parseJsonBytes32(fx, ".userOpLowGas.accountGasLimits");
        op.signature = vm.parseJsonBytes(fx, ".userOpLowGas.userOpSignatureA");
        assertEq(ENTRY_POINT.getUserOpHash(op), vm.parseJsonBytes32(fx, ".userOpLowGas.userOpHash"));
        vm.expectRevert(
            abi.encodeWithSelector(
                IEntryPoint.FailedOpWithRevert.selector,
                0,
                "AA23 reverted",
                abi.encodeWithSelector(BVCCQuantumAccount.SignerVerifierCallFailed.selector)
            )
        );
        _handle(op);
    }

    // ------------------------------------------------------------ validation contract

    function test_ValidateUserOp_MalformedSignaturesFailWithoutRevert() public {
        BVCCQuantumAccount account = _createWalletA();
        PackedUserOperation memory op = _fixtureOp();
        bytes32 opHash = ENTRY_POINT.getUserOpHash(op);
        bytes memory good = vm.parseJsonBytes(fx, ".userOp.userOpSignatureA");
        bytes[] memory bad = new bytes[](9);
        bad[0] = "";
        bad[1] = new bytes(3424);
        bad[2] = _slice(good, 3423); // short
        bad[3] = bytes.concat(good, hex"00"); // long
        bad[4] = _withWord(good, 0, 0); // validUntil = 0
        bad[5] = _withWord(good, 0, uint256(type(uint48).max) + 1); // validUntil overflows uint48
        bad[6] = _withWord(good, 1, 0x60); // offset
        bad[7] = _withWord(good, 2, 3308); // signature length
        bad[8] = bytes.concat(_slice(good, 3423), hex"01"); // non-zero padding
        for (uint256 i = 0; i < bad.length; i++) {
            op.signature = bad[i];
            vm.prank(address(ENTRY_POINT));
            assertEq(account.validateUserOp(op, opHash, 0), 1, "malformed signature fails");
        }
        op.signature = good;
        vm.prank(address(ENTRY_POINT));
        uint256 validationData = account.validateUserOp(op, opHash, 0);
        assertEq(validationData & ((1 << 160) - 1), 0, "valid signature");
        assertEq(validationData >> 160, vm.parseJsonUint(fx, ".userOp.validUntil"), "validUntil packed");
    }

    function testFuzz_ValidateUserOp_RandomSignatureNeverValidates(bytes32 seed) public {
        BVCCQuantumAccount account = _createWalletA();
        PackedUserOperation memory op = _fixtureOp();
        bytes32 opHash = ENTRY_POINT.getUserOpHash(op);
        bytes memory s = new bytes(3309);
        for (uint256 i = 0; i < 3309; i += 32) {
            seed = keccak256(abi.encode(seed));
            for (uint256 j = 0; j < 32 && i + j < 3309; j++) {
                s[i + j] = seed[j];
            }
        }
        op.signature = _wrap(uint48(START_TIME + 60), s);
        vm.prank(address(ENTRY_POINT));
        assertEq(account.validateUserOp(op, opHash, 0) & ((1 << 160) - 1), 1);
    }

    function test_OnlyEntryPointValidatesAndExecutes() public {
        BVCCQuantumAccount account = _createWalletA();
        PackedUserOperation memory op = _fixtureOp();
        vm.expectRevert(abi.encodeWithSelector(OZAccount.AccountUnauthorized.selector, address(this)));
        account.validateUserOp(op, bytes32(0), 0);
        bytes memory callData = op.callData;
        (bool ok, bytes memory ret) = address(account).call(callData);
        assertFalse(ok);
        assertEq(bytes4(ret), OZAccount.AccountUnauthorized.selector);
    }

    // ------------------------------------------------------------ helpers

    function _slice(bytes memory b, uint256 n) internal pure returns (bytes memory out) {
        out = new bytes(n);
        for (uint256 i = 0; i < n; i++) {
            out[i] = b[i];
        }
    }

    function _withWord(bytes memory b, uint256 index, uint256 value) internal pure returns (bytes memory out) {
        out = bytes.concat(b);
        assembly ("memory-safe") {
            mstore(add(add(out, 0x20), mul(index, 0x20)), value)
        }
    }
}
