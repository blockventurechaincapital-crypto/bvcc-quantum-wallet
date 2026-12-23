// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {console} from "forge-std/Test.sol";
import {Vm} from "forge-std/Vm.sol";
import {IEntryPoint, PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSAKeys} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {QuantumBase} from "./Base.t.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";

/// @notice Gas of validation as bundlers see it, and the size limits of ERC-7562.
///         Every measurement starts from cold accounts, as in a fresh transaction.
contract GasTest is QuantumBase {
    uint256 internal constant ERC7562_MAX_VERIFICATION_GAS = 500_000;
    uint256 internal constant ERC7562_MAX_USEROP_SIZE = 8192;
    uint256 internal constant ERC7562_VALIDATION_GAS_SLACK = 4000;
    uint256 internal constant RUNDLER_DEFAULT_MAX_VERIFICATION_GAS = 5_000_000;
    uint256 internal constant EIP7825_TX_GAS_CAP = 1 << 24;

    BVCCQuantumAccount internal account;
    address internal aData;
    address internal tData;

    function setUp() public override {
        super.setUp();
        account = _createWalletA();
        (aData, tData) = MLDSAKeys.addressesOf(KEY_FACTORY, ML_DSA_65, keccak256(pkA));
    }

    function _coolAll() internal {
        vm.cool(address(account));
        vm.cool(IMPLEMENTATION);
        vm.cool(SIGNER_VERIFIER);
        vm.cool(aData);
        vm.cool(tData);
        vm.cool(RECIPIENT);
    }

    function test_Gas_Report() public {
        PackedUserOperation memory op = _fixtureOp();
        bytes32 opHash = ENTRY_POINT.getUserOpHash(op);
        bytes32 digest = vm.parseJsonBytes32(fx, ".userOp.digest");
        bytes memory sigA = vm.parseJsonBytes(fx, ".userOp.signatureA");
        bytes memory dummy = vm.parseJsonBytes(fx, ".dummy.signatureB");

        // 1. ERC-7913 verifier alone (fast path).
        _coolAll();
        bytes4 magic = verifier.verify(abi.encodePacked(keccak256(pkA)), digest, sigA);
        uint256 verifierGas = vm.lastCallGas().gasTotalUsed;
        assertEq(magic, verifier.verify.selector);

        // 2. The estimation dummy (a well-formed signature of another key) costs as much.
        _coolAll();
        verifier.verify(abi.encodePacked(keccak256(pkA)), digest, dummy);
        uint256 dummyGas = vm.lastCallGas().gasTotalUsed;

        // 2b. Cost spread across signatures (hint count and SampleInBall vary per signature).
        (uint256 spreadMin, uint256 spreadMax) = _verifySpread();
        if (verifierGas > spreadMax) spreadMax = verifierGas;
        if (dummyGas < spreadMin) spreadMin = dummyGas;

        // 3. validateUserOp as the EntryPoint calls it.
        _coolAll();
        vm.prank(address(ENTRY_POINT));
        uint256 validationData = account.validateUserOp(op, opHash, 0);
        uint256 validateGas = vm.lastCallGas().gasTotalUsed;
        assertEq(validationData & ((1 << 160) - 1), 0);

        // 4. Smallest verificationGasLimit the EntryPoint accepts (binary search).
        uint256 minLimit = _minimumVerificationGasLimit(op);

        // 5. handleOps of the fixture operation (0.01 ETH transfer).
        _coolAll();
        PackedUserOperation[] memory ops = new PackedUserOperation[](1);
        ops[0] = op;
        vm.recordLogs();
        vm.prank(BUNDLER, BUNDLER);
        ENTRY_POINT.handleOps(ops, BUNDLER);
        uint256 handleOpsGas = vm.lastCallGas().gasTotalUsed;
        uint256 actualGasUsed = _actualGasUsed();

        uint256 userOpBytes = abi.encode(op).length;
        uint256 bundleCalldataBytes = abi.encodeCall(IEntryPoint.handleOps, (ops, BUNDLER)).length;

        console.log("verifier.verify (fast path):     ", verifierGas);
        console.log("verifier.verify (dummy sig):     ", dummyGas);
        console.log("validateUserOp:                  ", validateGas);
        console.log("minimum verificationGasLimit:    ", minLimit);
        console.log("verify spread min / max:         ", spreadMin, spreadMax);
        uint256 recommended = minLimit + (spreadMax - spreadMin) + ERC7562_VALIDATION_GAS_SLACK;
        console.log("recommended verificationGasLimit:", recommended);
        console.log("handleOps execution (no intrinsic):", handleOpsGas);
        console.log("UserOperationEvent.actualGasUsed:", actualGasUsed);
        console.log("packed UserOperation bytes:      ", userOpBytes);
        console.log("handleOps calldata bytes:        ", bundleCalldataBytes);

        assertLt(verifierGas, 4_000_000, "fast path gate");
        assertLe(spreadMax - spreadMin, 50_000, "per-signature spread stays small");
        assertGe(dummyGas, spreadMin, "dummy runs the full computation");
        assertGt(minLimit, ERC7562_MAX_VERIFICATION_GAS, "documented: over the canonical mempool limit");
        assertLt(recommended, RUNDLER_DEFAULT_MAX_VERIFICATION_GAS, "fits Rundler default");
        assertLe(userOpBytes, ERC7562_MAX_USEROP_SIZE, "ERC-7562 MAX_USEROP_SIZE");
        assertLt(handleOpsGas + 21_000 + 16 * bundleCalldataBytes, EIP7825_TX_GAS_CAP, "under the 2^24 cap");

        string memory r = "gas";
        vm.serializeString(r, "description", "BVCC Quantum Wallet V0.7 validation gas (forge test, cold accounts, EntryPoint v0.9 pinned runtime)");
        vm.serializeUint(r, "verifierFastPath", verifierGas);
        vm.serializeUint(r, "verifierDummySignature", dummyGas);
        vm.serializeUint(r, "validateUserOp", validateGas);
        vm.serializeUint(r, "minimumVerificationGasLimit", minLimit);
        vm.serializeUint(r, "verifySpreadMin", spreadMin);
        vm.serializeUint(r, "verifySpreadMax", spreadMax);
        vm.serializeUint(r, "recommendedVerificationGasLimit", recommended);
        vm.serializeUint(r, "handleOpsCalldataBytes", bundleCalldataBytes);
        vm.serializeUint(r, "handleOpsExecution", handleOpsGas);
        vm.serializeUint(r, "actualGasUsed", actualGasUsed);
        vm.serializeUint(r, "packedUserOperationBytes", userOpBytes);
        vm.serializeUint(r, "erc7562MaxVerificationGas", ERC7562_MAX_VERIFICATION_GAS);
        vm.serializeUint(r, "erc7562MaxUserOpSize", ERC7562_MAX_USEROP_SIZE);
        string memory out = vm.serializeUint(r, "rundlerDefaultMaxVerificationGas", RUNDLER_DEFAULT_MAX_VERIFICATION_GAS);
        vm.createDir("evidence", true);
        vm.writeJson(out, "evidence/gas-report.json");
    }

    /// @dev Probes use callGasLimit 100,001, so their userOpHash never equals the
    ///      fixture's and the fixture signature never matches: with enough verification
    ///      gas the EntryPoint reports AA24 (signature checked to the end, invalid);
    ///      without it the verifier runs out of gas, the account reverts and the
    ///      EntryPoint reports AA23 (or AA26). The cost of the check is the real one.
    function _minimumVerificationGasLimit(PackedUserOperation memory op) internal returns (uint256) {
        uint256 lo = 1_000_000;
        uint256 hi = 8_000_000;
        assertFalse(_enough(op, lo));
        assertTrue(_enough(op, hi));
        while (hi - lo > 1000) {
            uint256 mid = (lo + hi) / 2;
            if (_enough(op, mid)) hi = mid;
            else lo = mid;
        }
        return hi;
    }

    function _enough(PackedUserOperation memory fixtureOp, uint256 limit) internal returns (bool ok) {
        uint256 snapshot = vm.snapshotState();
        _coolAll();
        bytes32 original = fixtureOp.accountGasLimits; // ops[0] aliases fixtureOp in memory
        PackedUserOperation[] memory ops = new PackedUserOperation[](1);
        ops[0] = fixtureOp;
        ops[0].accountGasLimits = _packGas(limit, 100_001);
        vm.prank(BUNDLER, BUNDLER);
        try ENTRY_POINT.handleOps(ops, BUNDLER) {
            revert("unexpected success");
        } catch (bytes memory reason) {
            ok = keccak256(reason) == keccak256(abi.encodeWithSelector(IEntryPoint.FailedOp.selector, 0, "AA24 signature error"));
            if (!ok) assertEq(bytes4(reason), IEntryPoint.FailedOpWithRevert.selector, "shortfall surfaces as AA23");
        }
        fixtureOp.accountGasLimits = original;
        vm.revertToState(snapshot);
    }

    /// @dev Verification cost under key A for every signature in the fixtures.
    function _verifySpread() internal returns (uint256 lo, uint256 hi) {
        string[5] memory digests =
            [".userOp.digest", ".userOp.digest", ".binding.digest", ".dummy.digest", ".binding.digest"];
        string[5] memory sigs =
            [".userOp.signatureA", ".userOp.signatureB", ".binding.signatureA", ".dummy.signatureB", ".binding.signatureB"];
        lo = type(uint256).max;
        for (uint256 i = 0; i < 5; i++) {
            bytes32 d = vm.parseJsonBytes32(fx, digests[i]);
            bytes memory sig = vm.parseJsonBytes(fx, sigs[i]);
            _coolAll();
            verifier.verify(abi.encodePacked(keccak256(pkA)), d, sig);
            uint256 used = vm.lastCallGas().gasTotalUsed;
            if (used < lo) lo = used;
            if (used > hi) hi = used;
        }
    }

    function _actualGasUsed() internal returns (uint256) {
        bytes32 topic = keccak256("UserOperationEvent(bytes32,address,address,uint256,bool,uint256,uint256)");
        Vm.Log[] memory logs = vm.getRecordedLogs();
        for (uint256 i = 0; i < logs.length; i++) {
            if (logs[i].topics.length > 0 && logs[i].topics[0] == topic) {
                (,,, uint256 actualGasUsed) = abi.decode(logs[i].data, (uint256, bool, uint256, uint256));
                return actualGasUsed;
            }
        }
        revert("no UserOperationEvent");
    }
}
