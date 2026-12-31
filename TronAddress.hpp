#ifndef HPP_TRON_ADDRESS
#define HPP_TRON_ADDRESS

#include "Secp256k1.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tron {

constexpr uint8_t TRON_MAINNET_PREFIX = 0x41;
constexpr size_t TRON_ADDRESS_LENGTH = 34;

// Standard Bitcoin/TRON Base58 alphabet
extern const char BASE58_ALPHABET[59];

// Returns true iff c is in the Base58 alphabet (excludes 0, O, I, l).
bool isValidBase58Char(char c) noexcept;

// Returns digit index [0..57], or -1 if invalid.
int base58CharValue(char c) noexcept;

// Keccak-256 (original Keccak padding 0x01, used by Ethereum and TRON — NOT NIST SHA3-256 0x06).
std::array<uint8_t, 32> keccak256(const uint8_t *data, size_t len) noexcept;

// SHA-256 (FIPS 180-4) and Double SHA-256.
std::array<uint8_t, 32> sha256(const uint8_t *data, size_t len) noexcept;
std::array<uint8_t, 32> doubleSha256(const uint8_t *data, size_t len) noexcept;

// Base58 encode / decode
std::string base58Encode(const uint8_t *data, size_t len);
bool base58Decode(const std::string &str, std::vector<uint8_t> &out);

// Base58Check encode / decode (4-byte double-SHA256 checksum)
std::string base58CheckEncode(const uint8_t *payload, size_t payloadLen);
bool base58CheckDecode(const std::string &str, std::vector<uint8_t> &payloadOut);

// TRON address derivation steps:
// 1. Public key (64 bytes X||Y) -> Keccak-256 -> last 20 bytes
std::array<uint8_t, 20> publicKeyToHash20(const SecpPoint &pub) noexcept;
// 2. 20-byte hash -> prepend 0x41 -> 25-byte Base58Check binary -> 34-char TRON address
std::string hash20ToTronAddress(const std::array<uint8_t, 20> &hash20);
std::string hash20ToTronAddress(const uint8_t hash20[20]);
// 3. Public key -> TRON address
std::string publicKeyToTronAddress(const SecpPoint &pub);
// 4. Private key -> secp256k1 pubkey -> TRON address
std::optional<std::string> privateKeyToTronAddress(const Uint256 &privKey);
std::optional<std::string> privateKeyToTronAddress(const SecretKey32 &privKey);

// Validation result for a 34-char TRON address
struct AddressValidationResult {
	bool formatValid = false;   // Length == 34, starts with 'T', valid Base58 chars
	bool checksumValid = false; // Version byte == 0x41 and 4-byte double-SHA256 matches
	std::string error;
	std::array<uint8_t, 20> hash20{};
};

AddressValidationResult validateTronAddress(const std::string &address);

// Computes exact inclusive bounds [minTop64, maxTop64] on the top 64 bits
// (0x41 || hash20[0..6]) of any 34-char TRON mainnet address starting with `prefix`.
// Returns false if `prefix` is invalid Base58 or mathematically unreachable on TRON mainnet
// (e.g., outside [T9yD14Nj..., TYsbWxNn...]).
bool computePrefixTop64Bounds(const std::string &prefix, uint64_t &minTop64, uint64_t &maxTop64);

// Hex utilities
std::string bytesToHexLower(const uint8_t *data, size_t len);
bool hexToBytes(const std::string &hex, std::vector<uint8_t> &out);

} // namespace tron

#endif /* HPP_TRON_ADDRESS */
