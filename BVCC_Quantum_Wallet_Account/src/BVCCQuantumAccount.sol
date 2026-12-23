// SPDX-License-Identifier: MIT
pragma solidity 0.8.37;

import {Account} from "@openzeppelin/contracts/account/Account.sol";
import {ERC7821} from "@openzeppelin/contracts/account/extensions/draft-ERC7821.sol";
import {ERC4337Utils} from "@openzeppelin/contracts/account/utils/draft-ERC4337Utils.sol";
import {ERC7579Utils} from "@openzeppelin/contracts/account/utils/draft-ERC7579Utils.sol";
import {Execution} from "@openzeppelin/contracts/interfaces/draft-IERC7579.sol";
import {PackedUserOperation} from "@openzeppelin/contracts/interfaces/draft-IERC4337.sol";
import {IERC7913SignatureVerifier} from "@openzeppelin/contracts/interfaces/IERC7913.sol";
import {Initializable} from "@openzeppelin/contracts/proxy/utils/Initializable.sol";
import {IERC20} from "@openzeppelin/contracts/token/ERC20/IERC20.sol";
import {SafeERC20} from "@openzeppelin/contracts/token/ERC20/utils/SafeERC20.sol";
import {ERC1155Holder} from "@openzeppelin/contracts/token/ERC1155/utils/ERC1155Holder.sol";
import {ERC721Holder} from "@openzeppelin/contracts/token/ERC721/utils/ERC721Holder.sol";
import {EIP712} from "@openzeppelin/contracts/utils/cryptography/EIP712.sol";
import {AbstractSigner} from "@openzeppelin/contracts/utils/cryptography/signers/AbstractSigner.sol";
import {ERC7739} from "@openzeppelin/contracts/utils/cryptography/signers/draft-ERC7739.sol";
import {SignerERC7913} from "@openzeppelin/contracts/utils/cryptography/signers/SignerERC7913.sol";
import {BVCCQuantumDigests} from "./BVCCQuantumDigests.sol";

/// @title BVCCQuantumAccount (BVCC Quantum Wallet 1.0)
/// @notice ERC-4337 account owned by one BVCC Quantum Wallet ML-DSA-65 key (FIPS 204).
///         Deployed once per chain as the logic of ERC-1167 clones created by
///         `BVCCQuantumWalletFactory`. Not upgradeable, no administrator. Not audited.
/// @dev    Structure taken from BVCCSmartWalletV5 (OpenZeppelin Account, ERC-7821 batches,
///         mandatory UserOperation expiry, proof of possession at initialization, the V5
///         protocol fee and ERC-1271 in the ERC-7739 format), with the passkey replaced by an
///         ERC-7913 signer: `signer() = SIGNER_VERIFIER ‖ keccak256(publicKey)`.
///
///         Signatures. Every signature is a 3,309-byte ML-DSA-65 signature with the FIPS 204
///         context "BVCC-QW-v1", checked by SIGNER_VERIFIER, over one of:
///           - the wallet binding, BVCCQuantumDigests.binding (creation);
///           - a UserOperation, BVCCQuantumDigests.userOperation(userOpHash, validUntil);
///           - an ERC-7739 nested hash for `isValidSignature` (OpenZeppelin ERC7739, unchanged),
///             bound to this account's EIP-712 domain ("BVCC Quantum Wallet", "1", chain id,
///             this clone): PersonalSign for personal_sign and Sign-In with Ethereum, and
///             TypedDataSign for EIP-712 messages such as token permits.
///         These come from different preimages, so a UserOperation authorization can never pass
///         as an ERC-1271 signature, nor the reverse, and an ERC-1271 signature cannot be
///         replayed on another account or chain.
///
///         Protocol fee (BVCCSmartWalletV5.execute and its helpers, at the BVCC Agent Wallet V5
///         rate, 1,500 / 1,000,000 = 0.15 %):
///           1. Native send (value > 0, no calldata): the fee comes out of the value.
///           2. ERC-20 transfer(to, amount): the fee is charged on top; the recipient gets `amount`.
///           3. Anything else: the fee is charged on every balance increase of tokens found
///              in the calldata (for example the output token of a swap).
contract BVCCQuantumAccount is
    Account,
    SignerERC7913,
    ERC7739,
    ERC7821,
    ERC721Holder,
    ERC1155Holder,
    Initializable
{
    using SafeERC20 for IERC20;

    /// @notice Version of the BVCC Quantum Wallet account.
    string public constant ACCOUNT_VERSION = "1.0.0";

    /// @notice EIP-712 domain name of every BVCC Quantum Wallet account.
    string public constant EIP712_NAME = "BVCC Quantum Wallet";
    /// @notice EIP-712 domain version.
    string public constant EIP712_VERSION = "1";

    /// @notice ML-DSA-65 public key length (FIPS 204).
    uint256 public constant PUBLIC_KEY_BYTES = 1952;

    /// @notice ML-DSA-65 signature length (FIPS 204).
    uint256 public constant SIGNATURE_BYTES = 3309;

    /// @notice Exact length of `userOp.signature`: abi.encode(uint48 validUntil, bytes signature),
    ///         three head words plus the signature padded to 3,328 bytes (104 words).
    uint256 public constant USER_OP_SIGNATURE_BYTES = 0x60 + 3328;

    /// @notice Protocol fee: FEE_NUMERATOR / 1,000,000 = 0.15 %, the BVCC Agent Wallet V5 rate.
    uint256 public constant FEE_NUMERATOR = 1500;
    uint256 internal constant FEE_DENOMINATOR = 1_000_000;

    bytes4 internal constant TRANSFER_SELECTOR = 0xa9059cbb; // transfer(address,uint256)

    /// @dev Upper bound on tokens found in case-3 calldata for the fee scan.
    uint256 internal constant MAX_SCAN_TOKENS = 10;

    /// @dev Gas forwarded to every balanceOf probe. Enough for any real token, low
    ///      enough to bound a candidate that burns all forwarded gas.
    uint256 internal constant PROBE_GAS_CAP = 100_000;

    /// @notice ERC-7913 verifier shared by every clone of this logic.
    address public immutable SIGNER_VERIFIER;

    /// @notice Treasury that receives the protocol fee (the BVCC Smart Wallet V5 fee wallet).
    address public immutable BVCC_FEE_WALLET;

    bytes32 private _publicKeySha256;

    error ETHFeeFailed();
    error InsufficientBalanceForFee();
    error InvalidBindingSignature();
    error InvalidFeeWallet();
    error InvalidPublicKey();
    error InvalidSignerVerifier();
    error SignerVerifierCallFailed();
    error TokenCallFailed();

    /// @notice The owner key. `publicKeySha256` is the fingerprint shown by the device.
    event OwnerKeySet(bytes32 indexed publicKeyHash, bytes32 indexed publicKeySha256);

    /// @dev The logic contract keeps an empty signer, so it can never validate anything.
    constructor(address signerVerifier, address feeWallet)
        SignerERC7913("")
        EIP712(EIP712_NAME, EIP712_VERSION)
    {
        if (signerVerifier.code.length == 0) revert InvalidSignerVerifier();
        if (feeWallet == address(0)) revert InvalidFeeWallet();
        SIGNER_VERIFIER = signerVerifier;
        BVCC_FEE_WALLET = feeWallet;
        _disableInitializers();
    }

    /// @notice Sets the owner key of a fresh clone. The factory calls it in the
    ///         transaction that creates the clone.
    /// @param publicKey The 1,952-byte ML-DSA-65 public key of the device.
    /// @param bindingSignature The device's ML-DSA-65 signature, context
    ///        "BVCC-QW-v1", of `BVCCQuantumDigests.binding(address(this), keccak256(publicKey))`.
    ///        Without it nobody can initialize this wallet, so whoever deploys it
    ///        cannot choose its owner.
    function initialize(bytes calldata publicKey, bytes calldata bindingSignature) external initializer {
        if (publicKey.length != PUBLIC_KEY_BYTES) revert InvalidPublicKey();
        bytes32 keyHash = keccak256(publicKey);
        _setSigner(abi.encodePacked(SIGNER_VERIFIER, keyHash));
        if (!_rawSignatureValidation(BVCCQuantumDigests.binding(address(this), keyHash), bindingSignature)) {
            revert InvalidBindingSignature();
        }
        bytes32 fingerprint = sha256(publicKey);
        _publicKeySha256 = fingerprint;
        emit OwnerKeySet(keyHash, fingerprint);
    }

    // -------------------------------------------------------------------------
    // ERC-4337: signatures carry a mandatory expiry (as in V5)
    // -------------------------------------------------------------------------

    /// @dev `userOp.signature` = abi.encode(uint48 validUntil, bytes mldsaSignature),
    ///      exactly USER_OP_SIGNATURE_BYTES long. The device signs
    ///      `BVCCQuantumDigests.userOperation(userOpHash, validUntil)`; the EntryPoint
    ///      rejects the operation once `validUntil` has passed. Every malformed or
    ///      invalid signature yields SIG_VALIDATION_FAILED, never a revert.
    function _validateUserOp(PackedUserOperation calldata, bytes32 userOpHash, bytes calldata signature)
        internal
        virtual
        override
        returns (uint256)
    {
        (bool wellFormed, uint48 validUntil, bytes calldata mldsaSignature) = _decodeUserOpSignature(signature);
        if (!wellFormed) return ERC4337Utils.SIG_VALIDATION_FAILED;
        bool valid =
            _rawSignatureValidation(BVCCQuantumDigests.userOperation(userOpHash, validUntil), mldsaSignature);
        return ERC4337Utils.packValidationData(valid, 0, validUntil);
    }

    /// @dev Canonical encoding only: offset 0x40, a 3,309-byte signature and zero padding.
    function _decodeUserOpSignature(bytes calldata s)
        private
        pure
        returns (bool ok, uint48 validUntil, bytes calldata mldsaSignature)
    {
        mldsaSignature = s[0:0];
        if (s.length != USER_OP_SIGNATURE_BYTES) return (false, 0, mldsaSignature);
        uint256 until = uint256(bytes32(s[0x00:0x20]));
        uint256 offset = uint256(bytes32(s[0x20:0x40]));
        uint256 length = uint256(bytes32(s[0x40:0x60]));
        if (until == 0 || until > type(uint48).max || offset != 0x40 || length != SIGNATURE_BYTES) {
            return (false, 0, mldsaSignature);
        }
        if (bytes32(s[0x60 + SIGNATURE_BYTES:]) != bytes32(0)) return (false, 0, mldsaSignature);
        // casting to 'uint48' is safe because `until` was checked against type(uint48).max
        // forge-lint: disable-next-line(unsafe-typecast)
        return (true, uint48(until), s[0x60:0x60 + SIGNATURE_BYTES]);
    }

    /// @dev ERC-7913 check of `signer()`, as SignerERC7913 does, with one change: a
    ///      verifier call that fails reverts instead of reading as an invalid signature.
    ///      The verifier never reverts on malformed input, so a failed call means it ran
    ///      out of gas. OpenZeppelin's SignatureChecker would turn that into `false`, so
    ///      a valid signature under a low verificationGasLimit would fail as AA24 and gas
    ///      estimation could settle on a limit that is too small. Reverting makes the
    ///      shortfall visible (AA23), as ERC-7562 OP-020 expects. ERC7739's
    ///      `isValidSignature` uses the same check.
    function _rawSignatureValidation(bytes32 hash, bytes calldata signature)
        internal
        view
        virtual
        override(AbstractSigner, SignerERC7913)
        returns (bool)
    {
        bytes memory s = signer();
        if (s.length != 52) return false;
        address verifier;
        bytes32 keyHash;
        assembly ("memory-safe") {
            verifier := shr(96, mload(add(s, 32)))
            keyHash := mload(add(s, 52))
        }
        (bool success, bytes memory result) = verifier.staticcall(
            abi.encodeCall(IERC7913SignatureVerifier.verify, (abi.encodePacked(keyHash), hash, signature))
        );
        if (!success) revert SignerVerifierCallFailed();
        return result.length == 32
            && abi.decode(result, (bytes32)) == bytes32(IERC7913SignatureVerifier.verify.selector);
    }

    // -------------------------------------------------------------------------
    // Execute (ERC-7821 batches) with protocol fee — BVCCSmartWalletV5.execute
    // -------------------------------------------------------------------------

    function _erc7821AuthorizedExecutor(address caller, bytes32 mode, bytes calldata executionData)
        internal
        view
        virtual
        override
        returns (bool)
    {
        return caller == address(entryPoint()) || super._erc7821AuthorizedExecutor(caller, mode, executionData);
    }

    function execute(bytes32 mode, bytes calldata executionData) public payable virtual override {
        if (!_erc7821AuthorizedExecutor(msg.sender, mode, executionData)) revert AccountUnauthorized(msg.sender);
        if (!supportsExecutionMode(mode)) revert UnsupportedExecutionMode();

        Execution[] calldata batch = ERC7579Utils.decodeBatch(executionData);
        for (uint256 i = 0; i < batch.length; i++) {
            Execution calldata exec = batch[i];
            if (exec.value > 0 && exec.callData.length == 0) {
                uint256 fee = (exec.value * FEE_NUMERATOR) / FEE_DENOMINATOR;
                if (fee > 0) {
                    (bool feeSent,) = BVCC_FEE_WALLET.call{value: fee}("");
                    if (!feeSent) revert ETHFeeFailed();
                }
                _call(exec.target, exec.value - fee, exec.callData);
            } else if (_isTokenCall(exec.callData, TRANSFER_SELECTOR)) {
                (, uint256 amount) = _decodeAddressAmount(exec.callData);
                uint256 fee = (amount * FEE_NUMERATOR) / FEE_DENOMINATOR;
                if (fee > 0) {
                    (bool probed, uint256 bal) = _tryBalanceOf(exec.target);
                    if (!probed || bal < amount + fee) revert InsufficientBalanceForFee();
                }
                _tokenCall(exec.target, exec.value, exec.callData);
                if (fee > 0) IERC20(exec.target).safeTransfer(BVCC_FEE_WALLET, fee);
            } else {
                (address[] memory tokens, uint256[] memory before) = _snapshotFromCalldata(exec.target, exec.callData);
                _call(exec.target, exec.value, exec.callData);
                _collectFeesOnIncrease(tokens, before);
            }
        }
    }

    function _call(address target, uint256 value, bytes calldata data) internal returns (bytes memory ret) {
        bool ok;
        (ok, ret) = target.call{value: value}(data);
        if (!ok) {
            assembly ("memory-safe") {
                revert(add(ret, 0x20), mload(ret))
            }
        }
    }

    /// @dev Token call with SafeERC20 semantics: empty return data (from a contract)
    ///      or an ABI-encoded `true` succeed; `false` or malformed data revert.
    function _tokenCall(address token, uint256 value, bytes calldata data) internal {
        bytes memory ret = _call(token, value, data);
        if (ret.length == 0) {
            if (token.code.length == 0) revert TokenCallFailed();
        } else if (ret.length < 32 || abi.decode(ret, (uint256)) != 1) {
            revert TokenCallFailed();
        }
    }

    function _isTokenCall(bytes calldata data, bytes4 selector) internal pure returns (bool) {
        return data.length >= 68 && bytes4(data[0:4]) == selector;
    }

    function _decodeAddressAmount(bytes calldata data) internal pure returns (address account, uint256 amount) {
        assembly ("memory-safe") {
            account := calldataload(add(data.offset, 4))
            amount := calldataload(add(data.offset, 36))
        }
    }

    /// @dev Finds the target and every address-shaped calldata word that answers
    ///      balanceOf, up to MAX_SCAN_TOKENS, with their current balances.
    function _snapshotFromCalldata(address target, bytes calldata data)
        internal
        view
        returns (address[] memory tokens, uint256[] memory balances)
    {
        tokens = new address[](MAX_SCAN_TOKENS);
        balances = new uint256[](MAX_SCAN_TOKENS);
        uint256 found;
        (bool isToken, uint256 bal) = _tryBalanceOf(target);
        if (isToken) {
            tokens[0] = target;
            balances[0] = bal;
            found = 1;
        }
        uint256 words = data.length < 4 ? 0 : (data.length - 4) / 32;
        for (uint256 i = 0; i < words && found < MAX_SCAN_TOKENS; i++) {
            bytes32 word = bytes32(data[4 + i * 32:36 + i * 32]);
            // forge-lint: disable-next-line(unsafe-typecast)
            if (bytes12(word) != bytes12(0)) continue; // top 12 bytes only: an address-shaped word
            address candidate = address(uint160(uint256(word)));
            if (
                candidate == address(0) || candidate == address(this) || candidate == BVCC_FEE_WALLET
                    || _contains(tokens, found, candidate)
            ) continue;
            (isToken, bal) = _tryBalanceOf(candidate);
            if (isToken) {
                tokens[found] = candidate;
                balances[found] = bal;
                found++;
            }
        }
        assembly ("memory-safe") {
            mstore(tokens, found)
            mstore(balances, found)
        }
    }

    function _collectFeesOnIncrease(address[] memory tokens, uint256[] memory before) internal {
        for (uint256 i = 0; i < tokens.length; i++) {
            (bool ok, uint256 bal) = _tryBalanceOf(tokens[i]);
            if (!ok || bal <= before[i]) continue;
            uint256 fee = ((bal - before[i]) * FEE_NUMERATOR) / FEE_DENOMINATOR;
            if (fee > 0) IERC20(tokens[i]).safeTransfer(BVCC_FEE_WALLET, fee);
        }
    }

    /// @dev Gas-capped balanceOf that copies at most 32 bytes of return data.
    function _tryBalanceOf(address token) internal view returns (bool ok, uint256 bal) {
        if (token.code.length == 0) return (false, 0);
        uint256 cap = PROBE_GAS_CAP;
        assembly ("memory-safe") {
            let ptr := mload(0x40)
            mstore(ptr, shl(224, 0x70a08231))
            mstore(add(ptr, 4), address())
            let success := staticcall(cap, token, ptr, 0x24, ptr, 0x20)
            ok := and(success, gt(returndatasize(), 0x1f))
            bal := mul(mload(ptr), ok)
        }
    }

    function _contains(address[] memory list, uint256 len, address a) internal pure returns (bool) {
        for (uint256 i = 0; i < len; i++) {
            if (list[i] == a) return true;
        }
        return false;
    }

    // -------------------------------------------------------------------------
    // Views
    // -------------------------------------------------------------------------

    /// @notice keccak256 of the owner public key (the CREATE2 salt of this wallet).
    function publicKeyHash() external view returns (bytes32 hash) {
        bytes memory s = signer();
        if (s.length != 52) return bytes32(0);
        assembly ("memory-safe") {
            hash := mload(add(s, 52))
        }
    }

    /// @notice SHA-256 of the owner public key: the fingerprint the device displays.
    function publicKeySha256() external view returns (bytes32) {
        return _publicKeySha256;
    }

    /// @notice 0 = V5 standard wallet, 1 = V5 agent wallet, 2 = BVCC Quantum Wallet account.
    function walletType() external pure returns (uint8) {
        return 2;
    }
}
