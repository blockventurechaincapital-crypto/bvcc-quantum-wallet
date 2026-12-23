// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {console} from "forge-std/Script.sol";
import {IEntryPoint, PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {QuantumCommon} from "./Common.sol";

/// @notice Read-only acceptance checks of a device-signed request, simulated against the
///         live chain state (nothing is broadcast, no gas is spent):
///           valid     the signed operation succeeds (once executed: replay -> AA25)
///           altered   value + 1 wei in callData           -> AA24
///           foreign   the same digest signed by another key -> AA24
///           expired   block time past validUntil           -> AA22
///         Environment: BVCC_SIGNED (device-signed file), BVCC_FOREIGN (same request
///         signed by a foreign key), BVCC_REJECTIONS (output, default evidence/rejections-<chainId>-<nonce>.json)
contract CheckRejections is QuantumCommon {
    address payable internal constant SIMULATED_BUNDLER = payable(address(0xB0B));

    function run() external {
        _requireTestChain();
        _requireEntryPoint();
        string memory json = vm.readFile(vm.envString("BVCC_SIGNED"));
        PackedUserOperation memory op = _op(json, vm.parseJsonBytes(json, ".signature"));
        uint48 validUntil = uint48(vm.parseJsonUint(json, ".validUntil"));
        require(ENTRY_POINT.getUserOpHash(op) == vm.parseJsonBytes32(json, ".userOpHash"), "userOpHash mismatch");

        string memory valid = _simulate(op);
        if (ENTRY_POINT.getNonce(op.sender, uint192(op.nonce >> 64)) > op.nonce) {
            // Already executed: the only meaningful check left is the replay.
            console.log("replay: ", valid);
            require(_eq(valid, "AA25 invalid account nonce"), "replay not rejected");
            return;
        }
        require(_eq(valid, "success"), "the signed operation does not validate");
        bytes memory altered = bytes.concat(op.callData); // a copy: op stays unaltered
        altered[259] = bytes1(uint8(altered[259]) ^ 0x01); // lowest byte of the call value
        PackedUserOperation memory alteredOp = _op(json, vm.parseJsonBytes(json, ".signature"));
        alteredOp.callData = altered;
        string memory alteredResult = _simulate(alteredOp);
        string memory foreign = "not run";
        if (vm.envExists("BVCC_FOREIGN")) {
            string memory f = vm.readFile(vm.envString("BVCC_FOREIGN"));
            require(vm.parseJsonBytes32(f, ".userOpHash") == vm.parseJsonBytes32(json, ".userOpHash"), "different request");
            foreign = _simulate(_op(json, vm.parseJsonBytes(f, ".signature")));
        }
        uint256 snapshot = vm.snapshotState();
        vm.warp(uint256(validUntil) + 1);
        string memory expired = _simulate(op);
        vm.revertToState(snapshot);

        console.log("valid:  ", valid);
        console.log("altered:", alteredResult);
        console.log("foreign:", foreign);
        console.log("expired:", expired);
        require(_eq(alteredResult, "AA24 signature error"), "altered operation not rejected");
        require(_eq(expired, "AA22 expired or not due"), "expired operation not rejected");
        if (vm.envExists("BVCC_FOREIGN")) require(_eq(foreign, "AA24 signature error"), "foreign key not rejected");

        string memory k = "rejections";
        vm.serializeUint(k, "chainId", block.chainid);
        vm.serializeUint(k, "block", block.number);
        vm.serializeBytes32(k, "userOpHash", vm.parseJsonBytes32(json, ".userOpHash"));
        vm.serializeString(k, "valid", valid);
        vm.serializeString(k, "altered", alteredResult);
        vm.serializeString(k, "foreign", foreign);
        string memory out = vm.serializeString(k, "expired", expired);
        string memory path = vm.envOr(
            "BVCC_REJECTIONS",
            string.concat("evidence/rejections-", vm.toString(block.chainid), "-", vm.parseJsonString(json, ".nonce"), ".json")
        );
        vm.createDir("evidence", true);
        vm.writeJson(out, path);
    }

    function _op(string memory json, bytes memory signature) internal view returns (PackedUserOperation memory op) {
        op.sender = vm.parseJsonAddress(json, ".sender");
        op.nonce = vm.parseUint(vm.parseJsonString(json, ".nonce"));
        op.callData = vm.parseJsonBytes(json, ".callData");
        op.accountGasLimits = vm.parseJsonBytes32(json, ".accountGasLimits");
        op.preVerificationGas = vm.parseUint(vm.parseJsonString(json, ".preVerificationGas"));
        op.gasFees = vm.parseJsonBytes32(json, ".gasFees");
        op.signature = abi.encode(uint48(vm.parseJsonUint(json, ".validUntil")), signature);
    }

    /// @dev Simulated handleOps from an EOA; returns "success" or the EntryPoint reason.
    function _simulate(PackedUserOperation memory op) internal returns (string memory) {
        uint256 snapshot = vm.snapshotState();
        PackedUserOperation[] memory ops = new PackedUserOperation[](1);
        ops[0] = op;
        string memory result = "success";
        vm.prank(SIMULATED_BUNDLER, SIMULATED_BUNDLER);
        try ENTRY_POINT.handleOps(ops, SIMULATED_BUNDLER) {}
        catch (bytes memory reason) {
            result = _reason(reason);
        }
        vm.revertToState(snapshot);
        return result;
    }

    function _reason(bytes memory data) internal pure returns (string memory) {
        if (data.length < 4) return "revert";
        bytes4 selector = bytes4(data);
        bytes memory args = new bytes(data.length - 4);
        for (uint256 i = 0; i < args.length; i++) {
            args[i] = data[i + 4];
        }
        if (selector == IEntryPoint.FailedOp.selector) {
            (, string memory reason) = abi.decode(args, (uint256, string));
            return reason;
        }
        if (selector == IEntryPoint.FailedOpWithRevert.selector) {
            (, string memory reason,) = abi.decode(args, (uint256, string, bytes));
            return reason;
        }
        return "unknown revert";
    }

    function _eq(string memory a, string memory b) internal pure returns (bool) {
        return keccak256(bytes(a)) == keccak256(bytes(b));
    }
}
