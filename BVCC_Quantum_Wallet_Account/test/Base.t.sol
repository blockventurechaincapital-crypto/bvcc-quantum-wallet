// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Test} from "forge-std/Test.sol";
import {IEntryPoint, PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {ML_DSA_65} from "mldsa-solidity/IMLDSAVerifier.sol";
import {MLDSAKeyFactory} from "mldsa-solidity/MLDSAKeyFactory.sol";
import {BVCCMLDSA65SignerVerifier} from "../src/BVCCMLDSA65SignerVerifier.sol";
import {BVCCQuantumAccount} from "../src/BVCCQuantumAccount.sol";
import {BVCCQuantumWalletFactory} from "../src/BVCCQuantumWalletFactory.sol";

/// @dev The EntryPoint v0.9 functions that OpenZeppelin's IEntryPoint leaves out.
interface IEntryPointV09 is IEntryPoint {
    function getUserOpHash(PackedUserOperation calldata userOp) external view returns (bytes32);
    function senderCreator() external view returns (address);
}

/// @dev Shared setup. The real EntryPoint v0.9 runtime (pinned from Arbitrum Sepolia)
///      sits at its canonical address; the BVCC contracts sit at fixed addresses, so
///      wallet addresses and UserOperation hashes stay stable when contract code
///      changes and the pre-generated ML-DSA fixtures keep working.
abstract contract QuantumBase is Test {
    IEntryPointV09 internal constant ENTRY_POINT = IEntryPointV09(0x433709009B8330FDa32311DF1C2AFA402eD8D009);
    address internal constant KEY_FACTORY = address(uint160(0xb0cc0001));
    address internal constant SIGNER_VERIFIER = address(uint160(0xb0cc0002));
    address internal constant IMPLEMENTATION = address(uint160(0xb0cc0003));
    address internal constant FACTORY = address(uint160(0xb0cc0004));
    /// @dev The BVCC Smart Wallet V5 fee wallet, which the account pays the protocol fee to.
    address internal constant FEE_WALLET = 0x3e3eb089169a7315a994947465ce5f5FC3A307D4;
    address internal constant RECIPIENT = address(0xCAFE);
    address internal constant ADMIN = address(0xAD);
    address payable internal constant BUNDLER = payable(address(0xB0B));
    uint256 internal constant START_TIME = 1_800_000_000;

    MLDSAKeyFactory internal keyFactory;
    BVCCMLDSA65SignerVerifier internal verifier;
    BVCCQuantumAccount internal logic;
    BVCCQuantumWalletFactory internal factory;

    string internal fx; // synthetic-v0.7.json
    bytes internal pkA;
    bytes internal pkB;
    address internal walletA;
    address internal walletB;

    function setUp() public virtual {
        vm.warp(START_TIME);
        vm.chainId(31337);
        _etchEntryPoint();
        deployCodeTo("MLDSAKeyFactory.sol:MLDSAKeyFactory", KEY_FACTORY);
        deployCodeTo("BVCCMLDSA65SignerVerifier.sol:BVCCMLDSA65SignerVerifier", abi.encode(KEY_FACTORY), SIGNER_VERIFIER);
        deployCodeTo(
            "BVCCQuantumAccount.sol:BVCCQuantumAccount", abi.encode(SIGNER_VERIFIER, FEE_WALLET), IMPLEMENTATION
        );
        deployCodeTo(
            "BVCCQuantumWalletFactory.sol:BVCCQuantumWalletFactory", abi.encode(IMPLEMENTATION, ADMIN), FACTORY
        );
        keyFactory = MLDSAKeyFactory(KEY_FACTORY);
        verifier = BVCCMLDSA65SignerVerifier(SIGNER_VERIFIER);
        logic = BVCCQuantumAccount(payable(IMPLEMENTATION));
        factory = BVCCQuantumWalletFactory(FACTORY);

        fx = vm.readFile("test/fixtures/synthetic-v0.7.json");
        pkA = vm.parseJsonBytes(fx, ".keyA.publicKey");
        pkB = vm.parseJsonBytes(fx, ".keyB.publicKey");
        walletA = vm.parseJsonAddress(fx, ".keyA.wallet");
        walletB = vm.parseJsonAddress(fx, ".keyB.wallet");
    }

    function _etchEntryPoint() internal {
        string memory ep = vm.readFile("test/fixtures/entrypoint-v0.9.0.json");
        bytes memory epCode = vm.parseJsonBytes(ep, ".entryPointRuntime");
        bytes memory scCode = vm.parseJsonBytes(ep, ".senderCreatorRuntime");
        assertEq(keccak256(epCode), vm.parseJsonBytes32(ep, ".entryPointCodeHash"), "pinned EntryPoint runtime");
        assertEq(keccak256(scCode), vm.parseJsonBytes32(ep, ".senderCreatorCodeHash"), "pinned SenderCreator runtime");
        vm.etch(address(ENTRY_POINT), epCode);
        vm.etch(vm.parseJsonAddress(ep, ".senderCreator"), scCode);
    }

    function _register(bytes memory pk) internal {
        keyFactory.registerA(ML_DSA_65, pk);
        keyFactory.registerT(ML_DSA_65, pk);
    }

    /// @dev Registers key A and creates its wallet with the synthetic binding signature.
    function _createWalletA() internal returns (BVCCQuantumAccount wallet) {
        _register(pkA);
        wallet = BVCCQuantumAccount(payable(factory.createWallet(pkA, vm.parseJsonBytes(fx, ".binding.signatureA"))));
        vm.deal(address(wallet), 1 ether);
    }

    /// @dev The fixture UserOperation (0.01 ETH to RECIPIENT from wallet A, 0.15 % of it to FEE_WALLET).
    function _fixtureOp() internal view returns (PackedUserOperation memory op) {
        op.sender = vm.parseJsonAddress(fx, ".userOp.sender");
        op.nonce = vm.parseJsonUint(fx, ".userOp.nonce");
        op.initCode = "";
        op.callData = vm.parseJsonBytes(fx, ".userOp.callData");
        op.accountGasLimits = vm.parseJsonBytes32(fx, ".userOp.accountGasLimits");
        op.preVerificationGas = vm.parseJsonUint(fx, ".userOp.preVerificationGas");
        op.gasFees = vm.parseJsonBytes32(fx, ".userOp.gasFees");
        op.paymasterAndData = "";
        op.signature = vm.parseJsonBytes(fx, ".userOp.userOpSignatureA");
    }

    function _handle(PackedUserOperation memory op) internal {
        PackedUserOperation[] memory ops = new PackedUserOperation[](1);
        ops[0] = op;
        vm.prank(BUNDLER, BUNDLER); // EntryPoint v0.9 requires an EOA caller: tx.origin == msg.sender
        ENTRY_POINT.handleOps(ops, BUNDLER);
    }

    function _expectFailedOp(string memory reason) internal {
        vm.expectRevert(abi.encodeWithSelector(IEntryPoint.FailedOp.selector, 0, reason));
    }

    function _packGas(uint256 high, uint256 low) internal pure returns (bytes32) {
        return bytes32((high << 128) | low);
    }

    /// @dev abi.encode(uint48 validUntil, bytes signature), as the console builds it.
    function _wrap(uint48 validUntil, bytes memory mldsaSignature) internal pure returns (bytes memory) {
        return abi.encode(validUntil, mldsaSignature);
    }
}
