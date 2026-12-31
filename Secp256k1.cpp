#include "Secp256k1.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <vector>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

namespace tron {

// p = 2^256 - 2^32 - 977
const Uint256 SECP256K1_P = {{
	0xFFFFFFFEFFFFFC2FULL,
	0xFFFFFFFFFFFFFFFFULL,
	0xFFFFFFFFFFFFFFFFULL,
	0xFFFFFFFFFFFFFFFFULL
}};

// n = FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141
const Uint256 SECP256K1_N = {{
	0xBFD25E8CD0364141ULL,
	0xBAAEDCE6AF48A03BULL,
	0xFFFFFFFFFFFFFFFEULL,
	0xFFFFFFFFFFFFFFFFULL
}};

const SecpPoint SECP256K1_G = {
	{{
		0x59F2815B16F81798ULL,
		0x029BFCDB2DCE28D9ULL,
		0x55A06295CE870B07ULL,
		0x79BE667EF9DCBBACULL
	}},
	{{
		0x9C47D08FFB10D4B8ULL,
		0xFD17B448A6855419ULL,
		0x5DA4FBFC0E1108A8ULL,
		0x483ADA7726A3C465ULL
	}},
	false
};

namespace {

constexpr uint64_t SECP256K1_C = 0x1000003D1ULL; // 2^32 + 977

inline void mul64x64(uint64_t a, uint64_t b, uint64_t &lo, uint64_t &hi) noexcept {
#if defined(__SIZEOF_INT128__)
	const unsigned __int128 prod = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
	lo = static_cast<uint64_t>(prod);
	hi = static_cast<uint64_t>(prod >> 64);
#elif defined(_MSC_VER) && defined(_M_X64)
	lo = _umul128(a, b, &hi);
#else
	const uint64_t a0 = a & 0xFFFFFFFFULL;
	const uint64_t a1 = a >> 32;
	const uint64_t b0 = b & 0xFFFFFFFFULL;
	const uint64_t b1 = b >> 32;

	const uint64_t p00 = a0 * b0;
	const uint64_t p01 = a0 * b1;
	const uint64_t p10 = a1 * b0;
	const uint64_t p11 = a1 * b1;

	const uint64_t mid1 = (p00 >> 32) + (p01 & 0xFFFFFFFFULL) + (p10 & 0xFFFFFFFFULL);
	lo = (p00 & 0xFFFFFFFFULL) | (mid1 << 32);
	hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid1 >> 32);
#endif
}

inline uint64_t addRaw(const Uint256 &a, const Uint256 &b, Uint256 &out) noexcept {
	uint64_t carry = 0;
	for (int i = 0; i < 4; ++i) {
		const uint64_t s1 = a.d[i] + b.d[i];
		const uint64_t c1 = (s1 < a.d[i]) ? 1ULL : 0ULL;
		const uint64_t s2 = s1 + carry;
		const uint64_t c2 = (s2 < s1) ? 1ULL : 0ULL;
		out.d[i] = s2;
		carry = c1 + c2;
	}
	return carry;
}

inline uint64_t subRaw(const Uint256 &a, const Uint256 &b, Uint256 &out) noexcept {
	uint64_t borrow = 0;
	for (int i = 0; i < 4; ++i) {
		const uint64_t d1 = a.d[i] - b.d[i];
		const uint64_t b1 = (a.d[i] < b.d[i]) ? 1ULL : 0ULL;
		const uint64_t d2 = d1 - borrow;
		const uint64_t b2 = (d1 < borrow) ? 1ULL : 0ULL;
		out.d[i] = d2;
		borrow = b1 + b2;
	}
	return borrow;
}

inline Uint256 addMod(const Uint256 &a, const Uint256 &b, const Uint256 &mod) noexcept {
	Uint256 sum;
	const uint64_t carry = addRaw(a, b, sum);
	if (carry || sum >= mod) {
		Uint256 reduced;
		subRaw(sum, mod, reduced);
		return reduced;
	}
	return sum;
}

inline Uint256 subMod(const Uint256 &a, const Uint256 &b, const Uint256 &mod) noexcept {
	Uint256 diff;
	const uint64_t borrow = subRaw(a, b, diff);
	if (borrow) {
		Uint256 fixed;
		addRaw(diff, mod, fixed);
		return fixed;
	}
	return diff;
}

inline Uint256 reduceWideModP(const uint64_t wide[8]) noexcept {
	Uint256 lo = {{wide[0], wide[1], wide[2], wide[3]}};
	Uint256 hi = {{wide[4], wide[5], wide[6], wide[7]}};

	while (!hi.isZero()) {
		uint64_t prod[5] = {0, 0, 0, 0, 0};
		uint64_t carry = 0;
		for (int i = 0; i < 4; ++i) {
			uint64_t mLo = 0, mHi = 0;
			mul64x64(hi.d[i], SECP256K1_C, mLo, mHi);
			const uint64_t s = mLo + carry;
			const uint64_t c = (s < mLo) ? 1ULL : 0ULL;
			prod[i] = s;
			carry = mHi + c;
		}
		prod[4] = carry;

		const Uint256 prodLo = {{prod[0], prod[1], prod[2], prod[3]}};
		Uint256 sum;
		const uint64_t addCarry = addRaw(lo, prodLo, sum);
		lo = sum;
		hi = {{prod[4] + addCarry, 0, 0, 0}};
	}

	while (lo >= SECP256K1_P) {
		Uint256 tmp;
		subRaw(lo, SECP256K1_P, tmp);
		lo = tmp;
	}
	return lo;
}

// Jacobian coordinates (X, Y, Z) representing affine (X / Z^2, Y / Z^3)
struct JPoint {
	Uint256 x;
	Uint256 y;
	Uint256 z;
	bool infinity = true;
};

JPoint jDouble(const JPoint &p) noexcept {
	if (p.infinity || p.y.isZero()) {
		return JPoint{};
	}
	// secp256k1 has a = 0:
	// S = 4 * X * Y^2
	// M = 3 * X^2
	// X' = M^2 - 2 * S
	// Y' = M * (S - X') - 8 * Y^4
	// Z' = 2 * Y * Z
	const Uint256 y2 = feSqr(p.y);
	const Uint256 xy2 = feMul(p.x, y2);
	const Uint256 twoXY2 = feAdd(xy2, xy2);
	const Uint256 s = feAdd(twoXY2, twoXY2); // 4*X*Y^2

	const Uint256 x2 = feSqr(p.x);
	const Uint256 m = feAdd(feAdd(x2, x2), x2); // 3*X^2

	const Uint256 m2 = feSqr(m);
	const Uint256 twoS = feAdd(s, s);
	const Uint256 x3 = feSub(m2, twoS);

	const Uint256 y4 = feSqr(y2);
	const Uint256 twoY4 = feAdd(y4, y4);
	const Uint256 fourY4 = feAdd(twoY4, twoY4);
	const Uint256 eightY4 = feAdd(fourY4, fourY4);
	const Uint256 y3 = feSub(feMul(m, feSub(s, x3)), eightY4);

	const Uint256 yz = feMul(p.y, p.z);
	const Uint256 z3 = feAdd(yz, yz);

	return JPoint{x3, y3, z3, false};
}

JPoint jAddAffine(const JPoint &p, const SecpPoint &q) noexcept {
	if (q.infinity) return p;
	if (p.infinity) return JPoint{q.x, q.y, Uint256::fromU64(1), false};

	const Uint256 z1z1 = feSqr(p.z);
	const Uint256 u2 = feMul(q.x, z1z1);
	const Uint256 s2 = feMul(q.y, feMul(p.z, z1z1));

	if (p.x == u2) {
		if (p.y == s2) {
			return jDouble(p);
		}
		return JPoint{};
	}

	const Uint256 h = feSub(u2, p.x);
	const Uint256 hh = feSqr(h);
	const Uint256 hhh = feMul(h, hh);
	const Uint256 r = feSub(s2, p.y);
	const Uint256 v = feMul(p.x, hh);

	const Uint256 x3 = feSub(feSub(feSqr(r), hhh), feAdd(v, v));
	const Uint256 y3 = feSub(feMul(r, feSub(v, x3)), feMul(p.y, hhh));
	const Uint256 z3 = feMul(p.z, h);

	return JPoint{x3, y3, z3, false};
}

SecpPoint jToAffine(const JPoint &p) noexcept {
	if (p.infinity || p.z.isZero()) {
		return SecpPoint{};
	}
	const Uint256 zInv = feInv(p.z);
	const Uint256 zInv2 = feSqr(zInv);
	const Uint256 zInv3 = feMul(zInv2, zInv);
	return SecpPoint{feMul(p.x, zInv2), feMul(p.y, zInv3), false};
}

int hexNibble(char c) noexcept {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

} // namespace

Uint256 Uint256::fromBeBytes(const uint8_t bytes[32]) noexcept {
	Uint256 out;
	for (int i = 0; i < 4; ++i) {
		const size_t base = static_cast<size_t>(24 - i * 8);
		uint64_t v = 0;
		for (size_t j = 0; j < 8; ++j) {
			v = (v << 8) | static_cast<uint64_t>(bytes[base + j]);
		}
		out.d[i] = v;
	}
	return out;
}

Uint256 Uint256::fromBeBytes(const std::array<uint8_t, 32> &bytes) noexcept {
	return fromBeBytes(bytes.data());
}

std::array<uint8_t, 32> Uint256::toBeBytes() const noexcept {
	std::array<uint8_t, 32> out{};
	for (int i = 0; i < 4; ++i) {
		const size_t base = static_cast<size_t>(24 - i * 8);
		uint64_t v = d[i];
		for (int j = 7; j >= 0; --j) {
			out[base + static_cast<size_t>(j)] = static_cast<uint8_t>(v & 0xFFU);
			v >>= 8;
		}
	}
	return out;
}

std::optional<Uint256> Uint256::fromHex(const std::string &hex, bool strict64) noexcept {
	size_t start = 0;
	if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
		start = 2;
	}
	const size_t len = hex.size() - start;
	if (len == 0 || len > 64) {
		return std::nullopt;
	}
	if (strict64 && len != 64) {
		return std::nullopt;
	}

	std::string padded(64 - len, '0');
	padded.append(hex, start, len);

	std::array<uint8_t, 32> bytes{};
	for (size_t i = 0; i < 32; ++i) {
		const int hi = hexNibble(padded[i * 2]);
		const int lo = hexNibble(padded[i * 2 + 1]);
		if (hi < 0 || lo < 0) {
			secureZero(padded.data(), padded.size());
			secureZero(bytes.data(), bytes.size());
			return std::nullopt;
		}
		bytes[i] = static_cast<uint8_t>((hi << 4) | lo);
	}
	const Uint256 result = fromBeBytes(bytes);
	secureZero(padded.data(), padded.size());
	secureZero(bytes.data(), bytes.size());
	return result;
}

std::string Uint256::toHexLower() const {
	static constexpr char kHex[] = "0123456789abcdef";
	const auto bytes = toBeBytes();
	std::string out(64, '0');
	for (size_t i = 0; i < 32; ++i) {
		out[i * 2] = kHex[bytes[i] >> 4];
		out[i * 2 + 1] = kHex[bytes[i] & 0x0F];
	}
	return out;
}

std::array<uint8_t, 64> SecpPoint::toUncompressed64() const noexcept {
	std::array<uint8_t, 64> out{};
	const auto xb = x.toBeBytes();
	const auto yb = y.toBeBytes();
	std::copy(xb.begin(), xb.end(), out.begin());
	std::copy(yb.begin(), yb.end(), out.begin() + 32);
	return out;
}

std::string SecpPoint::toHexUncompressed() const {
	return x.toHexLower() + y.toHexLower();
}

Uint256 feAdd(const Uint256 &a, const Uint256 &b) noexcept {
	return addMod(a, b, SECP256K1_P);
}

Uint256 feSub(const Uint256 &a, const Uint256 &b) noexcept {
	return subMod(a, b, SECP256K1_P);
}

Uint256 feNeg(const Uint256 &a) noexcept {
	if (a.isZero()) return a;
	Uint256 out;
	subRaw(SECP256K1_P, a, out);
	return out;
}

Uint256 feMul(const Uint256 &a, const Uint256 &b) noexcept {
	uint64_t wide[8] = {0, 0, 0, 0, 0, 0, 0, 0};
	for (int i = 0; i < 4; ++i) {
		uint64_t carry = 0;
		for (int j = 0; j < 4; ++j) {
			uint64_t mLo = 0, mHi = 0;
			mul64x64(a.d[i], b.d[j], mLo, mHi);

			const uint64_t s1 = wide[i + j] + mLo;
			const uint64_t c1 = (s1 < wide[i + j]) ? 1ULL : 0ULL;
			const uint64_t s2 = s1 + carry;
			const uint64_t c2 = (s2 < s1) ? 1ULL : 0ULL;
			wide[i + j] = s2;
			carry = mHi + c1 + c2;
		}
		wide[i + 4] += carry;
	}
	return reduceWideModP(wide);
}

Uint256 feSqr(const Uint256 &a) noexcept {
	return feMul(a, a);
}

Uint256 feInv(const Uint256 &a) noexcept {
	if (a.isZero()) {
		return Uint256{};
	}
	// Fermat's little theorem: a^(p-2) mod p
	// p - 2 = FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2D
	static const Uint256 exp = {{
		0xFFFFFFFEFFFFFC2DULL,
		0xFFFFFFFFFFFFFFFFULL,
		0xFFFFFFFFFFFFFFFFULL,
		0xFFFFFFFFFFFFFFFFULL
	}};
	Uint256 result = Uint256::fromU64(1);
	Uint256 base = a;
	for (int limb = 0; limb < 4; ++limb) {
		uint64_t w = exp.d[limb];
		for (int bit = 0; bit < 64; ++bit) {
			if (w & 1ULL) {
				result = feMul(result, base);
			}
			base = feSqr(base);
			w >>= 1;
		}
	}
	return result;
}

std::optional<Uint256> feSqrt(const Uint256 &a) noexcept {
	// Since p = 3 (mod 4), sqrt(a) = a^((p + 1) / 4) mod p if a is a quadratic residue.
	// (p + 1) / 4 = 0x3FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFBFFFFF0C
	static const Uint256 exp = {{
		0xFFFFFFFFBFFFFF0CULL,
		0xFFFFFFFFFFFFFFFFULL,
		0xFFFFFFFFFFFFFFFFULL,
		0x3FFFFFFFFFFFFFFFULL
	}};
	Uint256 result = Uint256::fromU64(1);
	Uint256 base = a;
	for (int limb = 0; limb < 4; ++limb) {
		uint64_t w = exp.d[limb];
		for (int bit = 0; bit < 64; ++bit) {
			if (w & 1ULL) {
				result = feMul(result, base);
			}
			base = feSqr(base);
			w >>= 1;
		}
	}
	if (feSqr(result) != a) {
		return std::nullopt;
	}
	return result;
}

bool feBatchInv(const Uint256 *in, Uint256 *out, size_t count) {
	if (count == 0) return true;
	std::vector<Uint256> prefix(count);
	prefix[0] = in[0];
	if (prefix[0].isZero()) return false;
	for (size_t i = 1; i < count; ++i) {
		if (in[i].isZero()) return false;
		prefix[i] = feMul(prefix[i - 1], in[i]);
	}
	Uint256 inv = feInv(prefix[count - 1]);
	for (size_t i = count - 1; i > 0; --i) {
		out[i] = feMul(inv, prefix[i - 1]);
		inv = feMul(inv, in[i]);
	}
	out[0] = inv;
	return true;
}

bool isValidPrivateKey(const Uint256 &k) noexcept {
	return !k.isZero() && (k < SECP256K1_N);
}

bool isValidPrivateKeyBytes(const std::array<uint8_t, 32> &bytes) noexcept {
	return isValidPrivateKey(Uint256::fromBeBytes(bytes));
}

SecretKey32 generatePrivateKey() {
	SecretKey32 key;
	// Rejection sampling guarantees uniform distribution over [1, SECP256K1_N - 1]
	for (int attempt = 0; attempt < 64; ++attempt) {
		osRandomBytes(key.bytes.data(), key.bytes.size());
		if (isValidPrivateKeyBytes(key.bytes)) {
			return key;
		}
	}
	key.wipe();
	throw std::runtime_error("CSPRNG failed rejection sampling for secp256k1 private key");
}

Uint256 scalarReduceModN(const Uint256 &a) noexcept {
	Uint256 r = a;
	if (r >= SECP256K1_N) {
		Uint256 tmp;
		subRaw(r, SECP256K1_N, tmp);
		r = tmp;
	}
	return r;
}

Uint256 scalarAddModN(const Uint256 &a, const Uint256 &b) noexcept {
	const Uint256 ar = scalarReduceModN(a);
	const Uint256 br = scalarReduceModN(b);
	return addMod(ar, br, SECP256K1_N);
}

bool combinePrivateKeyAndOffset(const SecretKey32 &baseKey, const Uint256 &offset, SecretKey32 &outKey) noexcept {
	Uint256 k0 = Uint256::fromBeBytes(baseKey.bytes);
	if (!isValidPrivateKey(k0)) {
		secureZero(&k0, sizeof(k0));
		outKey.wipe();
		return false;
	}
	Uint256 k = scalarAddModN(k0, offset);
	secureZero(&k0, sizeof(k0));
	if (!isValidPrivateKey(k)) {
		secureZero(&k, sizeof(k));
		outKey.wipe();
		return false;
	}
	outKey.bytes = k.toBeBytes();
	secureZero(&k, sizeof(k));
	return true;
}

std::array<uint64_t, 4> generateDeviceOffsetSeed(uint32_t deviceIndex) {
	if (deviceIndex >= OFFSET_MAX_DEVICES) {
		throw std::invalid_argument("Device index exceeds offset partitioning capacity (65535)");
	}
	std::array<uint8_t, 24> raw{};
	std::array<uint64_t, 4> lanes{{0, 0, 0, 0}};
	for (int attempt = 0; attempt < 16; ++attempt) {
		osRandomBytes(raw.data(), raw.size());
		for (int i = 0; i < 3; ++i) {
			uint64_t v = 0;
			for (int j = 0; j < 8; ++j) {
				v = (v << 8) | static_cast<uint64_t>(raw[static_cast<size_t>(i * 8 + j)]);
			}
			lanes[static_cast<size_t>(i)] = v;
		}
		// Keep lane[0..2] non-zero so seed + id is never zero even on device 0, id 0.
		if ((lanes[0] | lanes[1] | lanes[2]) != 0) {
			lanes[3] = static_cast<uint64_t>(deviceIndex) << OFFSET_ID_BITS;
			return lanes;
		}
	}
	throw std::runtime_error("CSPRNG returned all-zero offset seed repeatedly");
}

Uint256 computeOffsetScalar(const std::array<uint64_t, 4> &seed, uint64_t round, uint32_t foundId, bool *overflow256) noexcept {
	Uint256 res;
	uint64_t carry = 0;

	// Lane 0: seed[0] + round
	res.d[0] = seed[0] + round;
	carry = (res.d[0] < seed[0]) ? 1ULL : 0ULL;

	// Lane 1: seed[1] + carry (proper overflow check: carry ONLY when carry==1 and seed[1]==UINT64_MAX)
	res.d[1] = seed[1] + carry;
	carry = (res.d[1] < seed[1]) ? 1ULL : 0ULL;

	// Lane 2: seed[2] + carry
	res.d[2] = seed[2] + carry;
	carry = (res.d[2] < seed[2]) ? 1ULL : 0ULL;

	// Lane 3: seed[3] + carry + foundId
	const uint64_t s1 = seed[3] + carry;
	const uint64_t c1 = (s1 < seed[3]) ? 1ULL : 0ULL;
	const uint64_t s2 = s1 + static_cast<uint64_t>(foundId);
	const uint64_t c2 = (s2 < s1) ? 1ULL : 0ULL;
	res.d[3] = s2;

	if (overflow256 != nullptr) {
		*overflow256 = (c1 + c2) != 0;
	}
	return res;
}

bool isOnCurve(const SecpPoint &p) noexcept {
	if (p.infinity) return false;
	if (p.x >= SECP256K1_P || p.y >= SECP256K1_P) return false;
	const Uint256 lhs = feSqr(p.y);
	const Uint256 x3 = feMul(feSqr(p.x), p.x);
	const Uint256 rhs = feAdd(x3, Uint256::fromU64(7));
	return lhs == rhs;
}

SecpPoint pointDouble(const SecpPoint &p) noexcept {
	if (p.infinity || p.y.isZero()) {
		return SecpPoint{};
	}
	const Uint256 x2 = feSqr(p.x);
	const Uint256 threeX2 = feAdd(feAdd(x2, x2), x2);
	const Uint256 twoY = feAdd(p.y, p.y);
	const Uint256 lambda = feMul(threeX2, feInv(twoY));
	const Uint256 x3 = feSub(feSub(feSqr(lambda), p.x), p.x);
	const Uint256 y3 = feSub(feMul(lambda, feSub(p.x, x3)), p.y);
	return SecpPoint{x3, y3, false};
}

SecpPoint pointAdd(const SecpPoint &a, const SecpPoint &b) noexcept {
	if (a.infinity) return b;
	if (b.infinity) return a;
	if (a.x == b.x) {
		if (a.y == b.y) {
			return pointDouble(a);
		}
		return SecpPoint{};
	}
	const Uint256 lambda = feMul(feSub(b.y, a.y), feInv(feSub(b.x, a.x)));
	const Uint256 x3 = feSub(feSub(feSqr(lambda), a.x), b.x);
	const Uint256 y3 = feSub(feMul(lambda, feSub(a.x, x3)), a.y);
	return SecpPoint{x3, y3, false};
}

SecpPoint scalarMul(const Uint256 &k, const SecpPoint &base) noexcept {
	if (k.isZero() || base.infinity) {
		return SecpPoint{};
	}
	// MSB-first double-and-add in Jacobian coordinates
	JPoint acc;
	bool started = false;
	for (int limb = 3; limb >= 0; --limb) {
		const uint64_t w = k.d[limb];
		for (int bit = 63; bit >= 0; --bit) {
			if (started) {
				acc = jDouble(acc);
			}
			if ((w >> bit) & 1ULL) {
				if (!started) {
					acc = JPoint{base.x, base.y, Uint256::fromU64(1), false};
					started = true;
				} else {
					acc = jAddAffine(acc, base);
				}
			}
		}
	}
	return jToAffine(acc);
}

SecpPoint scalarMulGenerator(const Uint256 &k) noexcept {
	return scalarMul(k, SECP256K1_G);
}

std::optional<SecpPoint> derivePublicKey(const Uint256 &k) noexcept {
	if (!isValidPrivateKey(k)) {
		return std::nullopt;
	}
	const SecpPoint p = scalarMulGenerator(k);
	if (p.infinity || !isOnCurve(p)) {
		return std::nullopt;
	}
	return p;
}

std::optional<SecpPoint> derivePublicKey(const SecretKey32 &k) noexcept {
	Uint256 scalar = Uint256::fromBeBytes(k.bytes);
	const auto pub = derivePublicKey(scalar);
	secureZero(&scalar, sizeof(scalar));
	return pub;
}

std::optional<SecpPoint> deriveOffsetPublicKey(const SecpPoint &basePub, const Uint256 &offset) noexcept {
	if (!isOnCurve(basePub)) {
		return std::nullopt;
	}
	const Uint256 reduced = scalarReduceModN(offset);
	const SecpPoint delta = scalarMulGenerator(reduced);
	const SecpPoint sum = pointAdd(basePub, delta);
	if (sum.infinity || !isOnCurve(sum)) {
		return std::nullopt;
	}
	return sum;
}

std::optional<SecpPoint> parsePublicKeyHex(const std::string &hex, std::string *errorOut) {
	// Trim whitespace
	size_t b = 0;
	while (b < hex.size() && std::isspace(static_cast<unsigned char>(hex[b]))) ++b;
	size_t e = hex.size();
	while (e > b && std::isspace(static_cast<unsigned char>(hex[e - 1]))) --e;

	std::string s = hex.substr(b, e - b);
	if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		s = s.substr(2);
	}

	if (s.size() == 130) {
		if (!(s[0] == '0' && s[1] == '4')) {
			if (errorOut) *errorOut = "65-byte uncompressed public key must start with 04 prefix";
			return std::nullopt;
		}
		s = s.substr(2);
	}

	if (s.size() == 128) {
		const auto x = Uint256::fromHex(s.substr(0, 64), true);
		const auto y = Uint256::fromHex(s.substr(64, 64), true);
		if (!x || !y) {
			if (errorOut) *errorOut = "Public key contains non-hexadecimal characters";
			return std::nullopt;
		}
		SecpPoint pt{*x, *y, false};
		if (!isOnCurve(pt)) {
			if (errorOut) *errorOut = "Public key point does not lie on secp256k1 curve";
			return std::nullopt;
		}
		return pt;
	}

	if (s.size() == 66) {
		const int prefixHi = hexNibble(s[0]);
		const int prefixLo = hexNibble(s[1]);
		if (prefixHi != 0 || (prefixLo != 2 && prefixLo != 3)) {
			if (errorOut) *errorOut = "Compressed public key must start with 02 or 03";
			return std::nullopt;
		}
		const auto x = Uint256::fromHex(s.substr(2, 64), true);
		if (!x || *x >= SECP256K1_P) {
			if (errorOut) *errorOut = "Compressed public key X coordinate is invalid";
			return std::nullopt;
		}
		const Uint256 rhs = feAdd(feMul(feSqr(*x), *x), Uint256::fromU64(7));
		auto y = feSqrt(rhs);
		if (!y) {
			if (errorOut) *errorOut = "Compressed public key X coordinate has no point on secp256k1";
			return std::nullopt;
		}
		const bool wantOdd = (prefixLo == 3);
		const bool isOdd = (y->d[0] & 1ULL) != 0;
		if (isOdd != wantOdd) {
			y = feNeg(*y);
		}
		SecpPoint pt{*x, *y, false};
		if (!isOnCurve(pt)) {
			if (errorOut) *errorOut = "Decompressed public key is not on secp256k1";
			return std::nullopt;
		}
		return pt;
	}

	if (errorOut) {
		*errorOut = "Public key must be 128 hex chars (X||Y), 130 hex chars (04||X||Y), or 66 hex chars (02/03||X)";
	}
	return std::nullopt;
}

} // namespace tron
