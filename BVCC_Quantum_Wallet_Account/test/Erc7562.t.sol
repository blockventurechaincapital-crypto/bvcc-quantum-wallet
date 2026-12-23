// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Vm, VmSafe} from "forge-std/Vm.sol";
import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSAKeys} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {QuantumBase} from "./Base.t.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";

/// @notice Local checks of the ERC-7562 validation rules for an unstaked account.
///         They complement, not replace, a bundler's tracer (Phase 6, Rundler).
///         - Storage (STO-010): only the account's own storage, plus the EntryPoint's
///           own deposit bookkeeping when it receives the prefund.
///         - Code access (OP-041, OP-054): EXTCODE* and *CALL only on addresses with
///           code; the only EntryPoint access is the prefund payment (OP-053).
///         - No CREATE, SELFDESTRUCT or BALANCE (OP-011, OP-080).
///         - Environment opcodes (OP-011): result and gas identical under a different
///           timestamp, block number, base fee, prevrandao, coinbase, gas price,
///           blob base fee and tx.origin.
contract Erc7562Test is QuantumBase {
    BVCCQuantumAccount internal account;
    PackedUserOperation internal op;
    bytes32 internal opHash;
    address internal aData;
    address internal tData;

    function setUp() public override {
        super.setUp();
        account = _createWalletA();
        op = _fixtureOp();
        opHash = ENTRY_POINT.getUserOpHash(op);
        (aData, tData) = MLDSAKeys.addressesOf(KEY_FACTORY, ML_DSA_65, keccak256(pkA));
    }

    function _coolAll() internal {
        vm.cool(address(account));
        vm.cool(IMPLEMENTATION);
        vm.cool(SIGNER_VERIFIER);
        vm.cool(aData);
        vm.cool(tData);
    }

    function test_Erc7562_ValidationTouchesOnlyAllowedState() public {
        uint256 missingFunds = 0.01 ether; // exercises the prefund payment to the EntryPoint
        _coolAll();
        vm.startStateDiffRecording();
        vm.prank(address(ENTRY_POINT));
        uint256 validationData = account.validateUserOp(op, opHash, missingFunds);
        VmSafe.AccountAccess[] memory accesses = vm.stopAndReturnStateDiff();
        assertEq(validationData & ((1 << 160) - 1), 0, "valid signature");

        bool sawVerifier;
        bool sawData;
        for (uint256 i = 0; i < accesses.length; i++) {
            VmSafe.AccountAccess memory a = accesses[i];
            if (a.kind == VmSafe.AccountAccessKind.Resume) continue;
            assertTrue(a.kind != VmSafe.AccountAccessKind.Create, "no CREATE");
            assertTrue(a.kind != VmSafe.AccountAccessKind.SelfDestruct, "no SELFDESTRUCT");
            assertTrue(a.kind != VmSafe.AccountAccessKind.Balance, "no BALANCE (OP-080)");
            assertGt(a.account.code.length, 0, "OP-041: accessed address has code");
            if (a.account == address(ENTRY_POINT) && a.accessor != address(ENTRY_POINT)) {
                // OP-053: the only call into the EntryPoint is the prefund to its fallback.
                assertEq(a.accessor, address(account), "OP-054: EntryPoint accessed by the account only");
                assertTrue(a.kind == VmSafe.AccountAccessKind.Call && a.data.length == 0, "OP-053: prefund only");
                assertEq(a.value, missingFunds);
            }
            if (a.account == SIGNER_VERIFIER) sawVerifier = true;
            if (a.account == aData || a.account == tData) {
                sawData = true;
                assertTrue(
                    a.kind == VmSafe.AccountAccessKind.Extcodesize || a.kind == VmSafe.AccountAccessKind.Extcodecopy,
                    "data contracts are read as code only"
                );
            }
            for (uint256 j = 0; j < a.storageAccesses.length; j++) {
                address owner = a.storageAccesses[j].account;
                assertTrue(owner == address(account) || owner == address(ENTRY_POINT), "STO-010: own storage only");
                if (a.storageAccesses[j].isWrite) {
                    assertEq(owner, address(ENTRY_POINT), "the account writes no storage during validation");
                }
            }
        }
        assertTrue(sawVerifier && sawData, "verifier and key data were used");
    }

    function test_Erc7562_ValidationIgnoresEnvironment() public {
        (uint256 resultA, uint256 gasA) = _validate(address(0xA11CE));

        vm.warp(block.timestamp + 12_345);
        vm.roll(block.number + 1_000);
        vm.fee(123 gwei);
        vm.prevrandao(bytes32(uint256(0xBEEF)));
        vm.coinbase(address(0xC0FFEE));
        vm.txGasPrice(77 gwei);
        vm.blobBaseFee(9);
        (uint256 resultB, uint256 gasB) = _validate(address(0xB0B0));

        assertEq(resultA, resultB, "validation data independent of the environment");
        assertEq(gasA, gasB, "gas independent of the environment");
    }

    function _validate(address origin) internal returns (uint256 result, uint256 gasUsed) {
        uint256 snapshot = vm.snapshotState();
        _coolAll();
        vm.prank(address(ENTRY_POINT), origin);
        result = account.validateUserOp(op, opHash, 0);
        gasUsed = vm.lastCallGas().gasTotalUsed; // callee only, without the caller's memory
        vm.revertToState(snapshot);
    }
}
