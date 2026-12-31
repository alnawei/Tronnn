#ifndef HPP_SECP256K1
#define HPP_SECP256K1

#include "CryptoSecure.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace tron {

// 256-bit unsigned integer stored as 4 little-endian 64-bit limbs (d[0] = LSB, d[3] = MSB).
struct Uint256 {
	uint64_t d[4] = {0, 0, 0, 0};

	bool isZero() const noexcept {
		return (d[0] | d[1] | d[2] | d[3]) == 0;
	}

	bool operator==(const Uint256 &o) const noexcept {
		return d[0] == o.d[0] && d[1] == o.d[1] && d[2] == o.d[2] && d[3] == o.d[3];
	}

	bool operator!=(const Uint256 &o) const noexcept {
		return !(*this == o);
	}

	bool operator<(const Uint256 &o) const noexcept {
		for (int i = 3; i >= 0; --i) {
			if (d[i] != o.d[i]) {
				return d[i] < o.d[i];
			}
		}
		return false;
	}

	bool operator>=(const Uint256 &o) const noexcept {
		return !(*this < o);
	}

	static Uint256 fromU64(uint64_t v) noexcept {
		return Uint256{{v, 0, 0, 0}};
	}

	static Uint256 fromBeBytes(const uint8_t bytes[32]) noexcept;
	static Uint256 fromBeBytes(const std::array<uint8_t, 32> &bytes) noexcept;
	std::array<uint8_t, 32> toBeBytes() const noexcept;

	// Parses hexadecimal string (optional 0x/0X prefix).
	// If strict64 is true, requires exactly 64 hex digits (32 bytes).
	static std::optional<Uint256> fromHex(const std::string &hex, bool strict64 = true) noexcept;
	std::string toHexLower() const;
};

struct SecpPoint {
	Uint256 x;
	Uint256 y;
	bool infinity = true;

	bool operator==(const SecpPoint &o) const noexcept {
		if (infinity && o.infinity) return true;
		if (infinity != o.infinity) return false;
		return x == o.x && y == o.y;
	}
	bool operator!=(const SecpPoint &o) const noexcept { return !(*this == o); }

	// 64-byte uncompressed X || Y (big-endian, no 0x04 prefix)
	std::array<uint8_t, 64> toUncompressed64() const noexcept;
	// 128 lowercase hex characters (X || Y)
	std::string toHexUncompressed() const;
};

// secp256k1 domain parameters
extern const Uint256 SECP256K1_P;
extern const Uint256 SECP256K1_N;
extern const SecpPoint SECP256K1_G;

// Field arithmetic modulo P (exposed for CPU searcher & unit tests)
Uint256 feAdd(const Uint256 &a, const Uint256 &b) noexcept;
Uint256 feSub(const Uint256 &a, const Uint256 &b) noexcept;
Uint256 feNeg(const Uint256 &a) noexcept;
Uint256 feMul(const Uint256 &a, const Uint256 &b) noexcept;
Uint256 feSqr(const Uint256 &a) noexcept;
Uint256 feInv(const Uint256 &a) noexcept;
std::optional<Uint256> feSqrt(const Uint256 &a) noexcept;

// Batch field inversion using Montgomery's trick (returns false if any element is 0).
bool feBatchInv(const Uint256 *in, Uint256 *out, size_t count);

// Scalar arithmetic modulo curve order N
bool isValidPrivateKey(const Uint256 &k) noexcept;
bool isValidPrivateKeyBytes(const std::array<uint8_t, 32> &bytes) noexcept;

// Generates a uniformly random secp256k1 private key in [1, N-1] via OS CSPRNG + rejection sampling.
SecretKey32 generatePrivateKey();

// Reduces any 256-bit integer modulo N.
Uint256 scalarReduceModN(const Uint256 &a) noexcept;

// Computes ((a mod N) + (b mod N)) mod N accurately with full carry handling.
Uint256 scalarAddModN(const Uint256 &a, const Uint256 &b) noexcept;

// Combines base private key k0 and public offset s: k = (k0 + s) mod N.
// Returns false if k0 is invalid or the resulting scalar is 0 (point at infinity).
bool combinePrivateKeyAndOffset(const SecretKey32 &baseKey, const Uint256 &offset, SecretKey32 &outKey) noexcept;

// Device offset packing constants (matching 1inch/1miner's collision-free partitioning):
// Top 16 bits of lane 3 are 0 -> offset < 2^240 < N, so seed + round + (id << 192) never overflows 256 bits.
// Bits 47..32 of lane 3 carry deviceIndex (< 65536), keeping devices disjoint.
// Bits 31..0 of lane 3 receive the GPU work-item id (< 2^32).
constexpr uint64_t OFFSET_ID_BITS = 32;
constexpr uint64_t OFFSET_MAX_ROUND_SIZE = (1ULL << OFFSET_ID_BITS);
constexpr uint64_t OFFSET_MAX_DEVICES = (1ULL << 16);

// Generates a collision-free public offset seed for a device index using OS CSPRNG for low 192 bits.
// Guarantees low 192 bits are non-zero and lane 3 = (deviceIndex << 32).
std::array<uint64_t, 4> generateDeviceOffsetSeed(uint32_t deviceIndex);

// Computes exact 256-bit scalar: seed + round + (foundId << 192).
// Sets `overflow256` to true if 256-bit wraparound occurred.
Uint256 computeOffsetScalar(const std::array<uint64_t, 4> &seed, uint64_t round, uint32_t foundId, bool *overflow256 = nullptr) noexcept;

// Elliptic curve operations on secp256k1
bool isOnCurve(const SecpPoint &p) noexcept;
SecpPoint pointDouble(const SecpPoint &p) noexcept;
SecpPoint pointAdd(const SecpPoint &a, const SecpPoint &b) noexcept;
SecpPoint scalarMul(const Uint256 &k, const SecpPoint &base) noexcept;
SecpPoint scalarMulGenerator(const Uint256 &k) noexcept;

// Derives public key from a validated private key. Returns std::nullopt if k is out of [1, N-1].
std::optional<SecpPoint> derivePublicKey(const Uint256 &k) noexcept;
std::optional<SecpPoint> derivePublicKey(const SecretKey32 &k) noexcept;

// Computes P0 + offset * G. Returns std::nullopt if P0 is invalid or result is infinity.
std::optional<SecpPoint> deriveOffsetPublicKey(const SecpPoint &basePub, const Uint256 &offset) noexcept;

// Parses a secp256k1 public key in hex:
//   - 128 hex chars (64 bytes, uncompressed X||Y)
//   - 130 hex chars (65 bytes, 04||X||Y)
//   - 66 hex chars (33 bytes, 02/03||X compressed)
// Optional 0x/0X prefix. Validates the resulting point lies on secp256k1.
std::optional<SecpPoint> parsePublicKeyHex(const std::string &hex, std::string *errorOut = nullptr);

} // namespace tron

#endif /* HPP_SECP256K1 */
