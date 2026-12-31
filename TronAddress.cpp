#include "TronAddress.hpp"

#include <algorithm>
#include <cstring>

namespace tron {

const char BASE58_ALPHABET[59] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

namespace {

// Lookup table for ASCII -> Base58 digit value (-1 = invalid)
const int8_t *base58Table() noexcept {
	static const auto table = []() {
		std::array<int8_t, 256> t;
		t.fill(-1);
		for (int i = 0; i < 58; ++i) {
			t[static_cast<uint8_t>(BASE58_ALPHABET[i])] = static_cast<int8_t>(i);
		}
		return t;
	}();
	return table.data();
}

inline uint64_t rotl64(uint64_t x, unsigned int s) noexcept {
	return (x << s) | (x >> (64U - s));
}

inline uint32_t rotr32(uint32_t x, unsigned int s) noexcept {
	return (x >> s) | (x << (32U - s));
}

constexpr uint64_t KECCAKF_RNDC[24] = {
	0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL,
	0x8000000080008000ULL, 0x000000000000808bULL, 0x0000000080000001ULL,
	0x8000000080008081ULL, 0x8000000000008009ULL, 0x000000000000008aULL,
	0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
	0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL,
	0x8000000000008003ULL, 0x8000000000008002ULL, 0x8000000000000080ULL,
	0x000000000000800aULL, 0x800000008000000aULL, 0x8000000080008081ULL,
	0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL
};

constexpr unsigned int KECCAKF_ROTC[24] = {
	1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14,
	27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44
};

constexpr unsigned int KECCAKF_PILN[24] = {
	10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4,
	15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1
};

void keccakF1600(uint64_t st[25]) noexcept {
	uint64_t bc[5];
	for (int round = 0; round < 24; ++round) {
		// Theta
		for (int i = 0; i < 5; ++i) {
			bc[i] = st[i] ^ st[i + 5] ^ st[i + 10] ^ st[i + 15] ^ st[i + 20];
		}
		for (int i = 0; i < 5; ++i) {
			const uint64_t t = bc[(i + 4) % 5] ^ rotl64(bc[(i + 1) % 5], 1);
			for (int j = 0; j < 25; j += 5) {
				st[j + i] ^= t;
			}
		}

		// Rho Pi
		uint64_t t = st[1];
		for (int i = 0; i < 24; ++i) {
			const unsigned int j = KECCAKF_PILN[i];
			bc[0] = st[j];
			st[j] = rotl64(t, KECCAKF_ROTC[i]);
			t = bc[0];
		}

		// Chi
		for (int j = 0; j < 25; j += 5) {
			for (int i = 0; i < 5; ++i) {
				bc[i] = st[j + i];
			}
			for (int i = 0; i < 5; ++i) {
				st[j + i] ^= (~bc[(i + 1) % 5]) & bc[(i + 2) % 5];
			}
		}

		// Iota
		st[0] ^= KECCAKF_RNDC[round];
	}
}

constexpr uint32_t SHA256_K[64] = {
	0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
	0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
	0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
	0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
	0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
	0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
	0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
	0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

void sha256Transform(uint32_t state[8], const uint8_t block[64]) noexcept {
	uint32_t w[64];
	for (int i = 0; i < 16; ++i) {
		w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
		       (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
		       (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
		       static_cast<uint32_t>(block[i * 4 + 3]);
	}
	for (int i = 16; i < 64; ++i) {
		const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
	uint32_t e = state[4], f = state[5], g = state[6], h = state[7];

	for (int i = 0; i < 64; ++i) {
		const uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		const uint32_t ch = (e & f) ^ ((~e) & g);
		const uint32_t t1 = h + S1 + ch + SHA256_K[i] + w[i];
		const uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		const uint32_t t2 = S0 + maj;

		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}

	state[0] += a; state[1] += b; state[2] += c; state[3] += d;
	state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

// Multiply 256-bit unsigned integer by small factor (< 2^32) and add small value.
void u256MulAddSmall(Uint256 &v, uint64_t mul, uint64_t add) noexcept {
	uint64_t carry = add;
	for (int i = 0; i < 4; ++i) {
		const uint64_t lo32 = v.d[i] & 0xFFFFFFFFULL;
		const uint64_t hi32 = v.d[i] >> 32;
		const uint64_t p0 = lo32 * mul + (carry & 0xFFFFFFFFULL);
		const uint64_t p1 = hi32 * mul + (carry >> 32) + (p0 >> 32);
		v.d[i] = (p0 & 0xFFFFFFFFULL) | (p1 << 32);
		carry = p1 >> 32;
	}
}

uint64_t u256Top64Of200Bit(const Uint256 &v) noexcept {
	// 25-byte big-endian integer in 256-bit LE limbs:
	// bits 199..192 are in d[3] bits 7..0; bits 191..136 are in d[2] bits 63..8.
	return (v.d[3] << 56) | (v.d[2] >> 8);
}

} // namespace

bool isValidBase58Char(char c) noexcept {
	return base58Table()[static_cast<uint8_t>(c)] >= 0;
}

int base58CharValue(char c) noexcept {
	return base58Table()[static_cast<uint8_t>(c)];
}

std::array<uint8_t, 32> keccak256(const uint8_t *data, size_t len) noexcept {
	constexpr size_t RATE = 136; // (1600 - 2*256) / 8
	uint64_t st[25] = {0};

	size_t offset = 0;
	while (len - offset >= RATE) {
		for (size_t i = 0; i < RATE / 8; ++i) {
			uint64_t lane = 0;
			for (size_t b = 0; b < 8; ++b) {
				lane |= static_cast<uint64_t>(data[offset + i * 8 + b]) << (b * 8);
			}
			st[i] ^= lane;
		}
		keccakF1600(st);
		offset += RATE;
	}

	uint8_t block[RATE];
	std::memset(block, 0, sizeof(block));
	const size_t rem = len - offset;
	if (rem > 0) {
		std::memcpy(block, data + offset, rem);
	}
	// Keccak-256 domain separator 0x01 (NOT NIST SHA3-256 0x06)
	block[rem] ^= 0x01;
	block[RATE - 1] ^= 0x80;

	for (size_t i = 0; i < RATE / 8; ++i) {
		uint64_t lane = 0;
		for (size_t b = 0; b < 8; ++b) {
			lane |= static_cast<uint64_t>(block[i * 8 + b]) << (b * 8);
		}
		st[i] ^= lane;
	}
	keccakF1600(st);

	std::array<uint8_t, 32> out{};
	for (size_t i = 0; i < 4; ++i) {
		for (size_t b = 0; b < 8; ++b) {
			out[i * 8 + b] = static_cast<uint8_t>((st[i] >> (b * 8)) & 0xFFU);
		}
	}
	return out;
}

std::array<uint8_t, 32> sha256(const uint8_t *data, size_t len) noexcept {
	uint32_t state[8] = {
		0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
		0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
	};

	size_t offset = 0;
	while (len - offset >= 64) {
		sha256Transform(state, data + offset);
		offset += 64;
	}

	uint8_t block[64];
	std::memset(block, 0, sizeof(block));
	const size_t rem = len - offset;
	if (rem > 0) {
		std::memcpy(block, data + offset, rem);
	}
	block[rem] = 0x80;

	if (rem >= 56) {
		sha256Transform(state, block);
		std::memset(block, 0, sizeof(block));
	}

	const uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
	for (int i = 0; i < 8; ++i) {
		block[56 + i] = static_cast<uint8_t>((bitLen >> (56 - i * 8)) & 0xFFU);
	}
	sha256Transform(state, block);

	std::array<uint8_t, 32> out{};
	for (int i = 0; i < 8; ++i) {
		out[static_cast<size_t>(i * 4)] = static_cast<uint8_t>((state[i] >> 24) & 0xFFU);
		out[static_cast<size_t>(i * 4 + 1)] = static_cast<uint8_t>((state[i] >> 16) & 0xFFU);
		out[static_cast<size_t>(i * 4 + 2)] = static_cast<uint8_t>((state[i] >> 8) & 0xFFU);
		out[static_cast<size_t>(i * 4 + 3)] = static_cast<uint8_t>(state[i] & 0xFFU);
	}
	return out;
}

std::array<uint8_t, 32> doubleSha256(const uint8_t *data, size_t len) noexcept {
	const auto first = sha256(data, len);
	return sha256(first.data(), first.size());
}

std::string base58Encode(const uint8_t *data, size_t len) {
	size_t zeros = 0;
	while (zeros < len && data[zeros] == 0) {
		++zeros;
	}

	const size_t size = (len - zeros) * 138 / 100 + 2;
	std::vector<uint8_t> b58(size, 0);
	size_t length = 0;

	for (size_t i = zeros; i < len; ++i) {
		uint32_t carry = data[i];
		size_t j = 0;
		for (auto it = b58.rbegin(); (carry != 0 || j < length) && it != b58.rend(); ++it, ++j) {
			carry += 256U * static_cast<uint32_t>(*it);
			*it = static_cast<uint8_t>(carry % 58U);
			carry /= 58U;
		}
		length = j;
	}

	auto it = b58.begin() + static_cast<std::ptrdiff_t>(size - length);
	while (it != b58.end() && *it == 0) {
		++it;
	}

	std::string out;
	out.reserve(zeros + static_cast<size_t>(b58.end() - it));
	out.assign(zeros, '1');
	while (it != b58.end()) {
		out.push_back(BASE58_ALPHABET[*it]);
		++it;
	}
	return out;
}

bool base58Decode(const std::string &str, std::vector<uint8_t> &out) {
	out.clear();
	if (str.empty()) {
		return false;
	}

	size_t zeros = 0;
	while (zeros < str.size() && str[zeros] == '1') {
		++zeros;
	}

	const size_t size = (str.size() - zeros) * 733 / 1000 + 2;
	std::vector<uint8_t> b256(size, 0);
	size_t length = 0;

	for (size_t i = zeros; i < str.size(); ++i) {
		const int val = base58CharValue(str[i]);
		if (val < 0) {
			return false;
		}
		uint32_t carry = static_cast<uint32_t>(val);
		size_t j = 0;
		for (auto it = b256.rbegin(); (carry != 0 || j < length) && it != b256.rend(); ++it, ++j) {
			carry += 58U * static_cast<uint32_t>(*it);
			*it = static_cast<uint8_t>(carry & 0xFFU);
			carry >>= 8;
		}
		length = j;
	}

	auto it = b256.begin() + static_cast<std::ptrdiff_t>(size - length);
	while (it != b256.end() && *it == 0) {
		++it;
	}

	out.reserve(zeros + static_cast<size_t>(b256.end() - it));
	out.assign(zeros, 0x00);
	out.insert(out.end(), it, b256.end());
	return true;
}

std::string base58CheckEncode(const uint8_t *payload, size_t payloadLen) {
	std::vector<uint8_t> buf(payloadLen + 4);
	std::memcpy(buf.data(), payload, payloadLen);
	const auto chk = doubleSha256(payload, payloadLen);
	std::memcpy(buf.data() + payloadLen, chk.data(), 4);
	return base58Encode(buf.data(), buf.size());
}

bool base58CheckDecode(const std::string &str, std::vector<uint8_t> &payloadOut) {
	payloadOut.clear();
	std::vector<uint8_t> raw;
	if (!base58Decode(str, raw) || raw.size() < 5) {
		return false;
	}
	const size_t payloadLen = raw.size() - 4;
	const auto chk = doubleSha256(raw.data(), payloadLen);
	if (std::memcmp(chk.data(), raw.data() + payloadLen, 4) != 0) {
		return false;
	}
	payloadOut.assign(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(payloadLen));
	return true;
}

std::array<uint8_t, 20> publicKeyToHash20(const SecpPoint &pub) noexcept {
	const auto pub64 = pub.toUncompressed64();
	const auto digest = keccak256(pub64.data(), pub64.size());
	std::array<uint8_t, 20> hash20{};
	std::copy(digest.begin() + 12, digest.end(), hash20.begin());
	return hash20;
}

std::string hash20ToTronAddress(const uint8_t hash20[20]) {
	uint8_t payload[21];
	payload[0] = TRON_MAINNET_PREFIX;
	std::memcpy(payload + 1, hash20, 20);
	return base58CheckEncode(payload, sizeof(payload));
}

std::string hash20ToTronAddress(const std::array<uint8_t, 20> &hash20) {
	return hash20ToTronAddress(hash20.data());
}

std::string publicKeyToTronAddress(const SecpPoint &pub) {
	return hash20ToTronAddress(publicKeyToHash20(pub));
}

std::optional<std::string> privateKeyToTronAddress(const Uint256 &privKey) {
	const auto pub = derivePublicKey(privKey);
	if (!pub) {
		return std::nullopt;
	}
	return publicKeyToTronAddress(*pub);
}

std::optional<std::string> privateKeyToTronAddress(const SecretKey32 &privKey) {
	const auto pub = derivePublicKey(privKey);
	if (!pub) {
		return std::nullopt;
	}
	return publicKeyToTronAddress(*pub);
}

AddressValidationResult validateTronAddress(const std::string &address) {
	AddressValidationResult res;
	if (address.size() != TRON_ADDRESS_LENGTH) {
		res.error = "TRON address must be exactly 34 characters (got " + std::to_string(address.size()) + ")";
		return res;
	}
	if (address[0] != 'T') {
		res.error = "TRON mainnet address must start with 'T'";
		return res;
	}
	for (size_t i = 0; i < address.size(); ++i) {
		if (!isValidBase58Char(address[i])) {
			res.error = std::string("Invalid Base58 character '") + address[i] + "' at position " + std::to_string(i);
			return res;
		}
	}
	res.formatValid = true;

	std::vector<uint8_t> raw;
	if (!base58Decode(address, raw) || raw.size() != 25) {
		res.error = "Decoded Base58 length is not 25 bytes (out of TRON address numeric range)";
		return res;
	}
	if (raw[0] != TRON_MAINNET_PREFIX) {
		res.error = "Decoded version byte is not 0x41 (TRON mainnet)";
		return res;
	}
	const auto chk = doubleSha256(raw.data(), 21);
	if (std::memcmp(chk.data(), raw.data() + 21, 4) != 0) {
		res.error = "Base58Check double-SHA256 checksum mismatch";
		return res;
	}
	std::copy(raw.begin() + 1, raw.begin() + 21, res.hash20.begin());
	res.checksumValid = true;
	return res;
}

bool computePrefixTop64Bounds(const std::string &prefix, uint64_t &minTop64, uint64_t &maxTop64) {
	if (prefix.empty() || prefix.size() > TRON_ADDRESS_LENGTH) {
		return false;
	}

	Uint256 xMin{};
	Uint256 xMax{};
	for (char c : prefix) {
		const int v = base58CharValue(c);
		if (v < 0) {
			return false;
		}
		u256MulAddSmall(xMin, 58ULL, static_cast<uint64_t>(v));
		u256MulAddSmall(xMax, 58ULL, static_cast<uint64_t>(v));
	}

	const size_t remaining = TRON_ADDRESS_LENGTH - prefix.size();
	for (size_t i = 0; i < remaining; ++i) {
		u256MulAddSmall(xMin, 58ULL, 0ULL);
		u256MulAddSmall(xMax, 58ULL, 57ULL);
	}

	// TRON mainnet valid 200-bit numeric interval: [0x41 * 2^192, 0x42 * 2^192 - 1]
	const Uint256 tronMin = {{0ULL, 0ULL, 0ULL, 0x41ULL}};
	const Uint256 tronMax = {{0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0x41ULL}};

	if (xMax < tronMin || tronMax < xMin) {
		return false; // Prefix cannot occur for any 0x41 TRON mainnet address
	}

	const Uint256 clampedMin = (xMin < tronMin) ? tronMin : xMin;
	const Uint256 clampedMax = (tronMax < xMax) ? tronMax : xMax;

	minTop64 = u256Top64Of200Bit(clampedMin);
	maxTop64 = u256Top64Of200Bit(clampedMax);
	return minTop64 <= maxTop64;
}

std::string bytesToHexLower(const uint8_t *data, size_t len) {
	static constexpr char kHex[] = "0123456789abcdef";
	std::string out(len * 2, '0');
	for (size_t i = 0; i < len; ++i) {
		out[i * 2] = kHex[data[i] >> 4];
		out[i * 2 + 1] = kHex[data[i] & 0x0F];
	}
	return out;
}

bool hexToBytes(const std::string &hex, std::vector<uint8_t> &out) {
	out.clear();
	size_t start = 0;
	if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
		start = 2;
	}
	const size_t len = hex.size() - start;
	if (len == 0 || (len % 2) != 0) {
		return false;
	}
	out.resize(len / 2);
	auto nibble = [](char c) -> int {
		if (c >= '0' && c <= '9') return c - '0';
		if (c >= 'a' && c <= 'f') return c - 'a' + 10;
		if (c >= 'A' && c <= 'F') return c - 'A' + 10;
		return -1;
	};
	for (size_t i = 0; i < out.size(); ++i) {
		const int hi = nibble(hex[start + i * 2]);
		const int lo = nibble(hex[start + i * 2 + 1]);
		if (hi < 0 || lo < 0) {
			out.clear();
			return false;
		}
		out[i] = static_cast<uint8_t>((hi << 4) | lo);
	}
	return true;
}

} // namespace tron
