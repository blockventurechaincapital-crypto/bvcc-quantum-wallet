// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Test, console} from "forge-std/Test.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSA} from "mldsa-solidity/MLDSA.sol";
import {MLDSAKeyFactory, MLDSAKeys} from "mldsa-solidity/MLDSAKeyFactory.sol";

/// @dev External entry points, so each path is measured as a separate call.
contract PathHarness {
    function full(bytes calldata pk, bytes calldata ctx, bytes calldata message, bytes calldata sig)
        external
        view
        returns (bool)
    {
        return MLDSA.verifyWithContext(ML_DSA_65, pk, ctx, message, sig);
    }

    function fast(address factory, bytes32 pkHash, bytes calldata ctx, bytes calldata message, bytes calldata sig)
        external
        view
        returns (bool)
    {
        return MLDSAKeys.verifyWithContext(factory, ML_DSA_65, pkHash, ctx, message, sig);
    }
}

/// @notice Phase 0 gate: the precomputed (fast) path accepts the real V0.5 and V0.6
///         signatures of the physical wallet, agrees with the full path on altered
///         input, and costs far less gas.
contract HardwarePrecomputeTest is Test {
    bytes32 internal constant TEST_WALLET_FINGERPRINT =
        0x25710f5f9fc38a8a7e8208339fe32d29fb3971a76e9e5494f9feb9f083a0a3ac;
    uint256 internal constant FAST_PATH_GATE = 4_000_000;

    MLDSAKeyFactory internal keyFactory;
    PathHarness internal harness;
    string internal json;

    function setUp() public {
        keyFactory = new MLDSAKeyFactory();
        harness = new PathHarness();
        json = vm.readFile("test/fixtures/hardware-usb-records.json");
    }

    function _record(uint256 i)
        internal
        view
        returns (bytes memory pk, bytes memory ctx, bytes memory message, bytes memory sig)
    {
        string memory base = string.concat(".records[", vm.toString(i), "]");
        pk = vm.parseJsonBytes(json, string.concat(base, ".publicKeyHex"));
        ctx = vm.parseJsonBytes(json, string.concat(base, ".contextHex"));
        message = vm.parseJsonBytes(json, string.concat(base, ".messageHex"));
        sig = vm.parseJsonBytes(json, string.concat(base, ".signatureHex"));
    }

    function _register(bytes memory pk) internal returns (uint256 gasA, uint256 gasT) {
        uint256 g = gasleft();
        keyFactory.registerA(ML_DSA_65, pk);
        gasA = g - gasleft();
        g = gasleft();
        keyFactory.registerT(ML_DSA_65, pk);
        gasT = g - gasleft();
    }

    function test_HardwareRecordsVerifyOnBothPaths() public {
        (bytes memory pk,,,) = _record(0);
        assertEq(sha256(pk), TEST_WALLET_FINGERPRINT, "physical test identity");
        (uint256 gasA, uint256 gasT) = _register(pk);
        bytes32 pkHash = keccak256(pk);
        assertTrue(MLDSAKeys.isRegistered(address(keyFactory), ML_DSA_65, pkHash));
        console.log("registerA gas:", gasA);
        console.log("registerT gas:", gasT);

        for (uint256 i = 0; i < 2; i++) {
            (bytes memory key, bytes memory ctx, bytes memory message, bytes memory sig) = _record(i);
            assertEq(keccak256(key), pkHash, "same key in every record");

            uint256 g = gasleft();
            bool fullOk = harness.full(key, ctx, message, sig);
            uint256 fullGas = g - gasleft();
            g = gasleft();
            bool fastOk = harness.fast(address(keyFactory), pkHash, ctx, message, sig);
            uint256 fastGas = g - gasleft();

            assertTrue(fullOk, "full path accepts the hardware signature");
            assertTrue(fastOk, "fast path accepts the hardware signature");
            assertLt(fastGas, FAST_PATH_GATE, "fast path gate");
            console.log("record", i);
            console.log("  full path gas:", fullGas);
            console.log("  fast path gas:", fastGas);

            message[0] ^= 0x01;
            assertFalse(harness.full(key, ctx, message, sig), "full path rejects altered message");
            assertFalse(harness.fast(address(keyFactory), pkHash, ctx, message, sig), "fast path rejects altered message");
            message[0] ^= 0x01;
            ctx[ctx.length - 1] ^= 0x01;
            assertFalse(harness.fast(address(keyFactory), pkHash, ctx, message, sig), "fast path rejects other context");
        }
    }

    function test_FastPathFalseForUnregisteredKey() public view {
        (bytes memory pk, bytes memory ctx, bytes memory message, bytes memory sig) = _record(0);
        assertFalse(harness.fast(address(keyFactory), keccak256(pk), ctx, message, sig));
    }
}
