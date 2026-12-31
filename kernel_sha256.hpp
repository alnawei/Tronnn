#ifndef HPP_KERNEL_SHA256
#define HPP_KERNEL_SHA256

#include <string>

const std::string kernel_sha256 = R"(
__constant const uint SHA256_K[64] = {
	0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
	0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
	0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
	0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
	0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
	0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
	0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
	0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
	0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
	0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
	0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
	0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
	0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
	0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
	0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
	0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static inline uint sha_rotr(const uint x, const uint n) {
	return rotate(x, 32U - n);
}

static inline uint sha_sig0(const uint x) { return sha_rotr(x, 7U) ^ sha_rotr(x, 18U) ^ (x >> 3U); }
static inline uint sha_sig1(const uint x) { return sha_rotr(x, 17U) ^ sha_rotr(x, 19U) ^ (x >> 10U); }
static inline uint sha_csig0(const uint x) { return sha_rotr(x, 2U) ^ sha_rotr(x, 13U) ^ sha_rotr(x, 22U); }
static inline uint sha_csig1(const uint x) { return sha_rotr(x, 6U) ^ sha_rotr(x, 11U) ^ sha_rotr(x, 25U); }

// Compact single-block SHA-256 compression using a 16-word rolling message schedule
// to keep GPU register pressure low while reading round constants from __constant memory.
static inline void sha256_block_rolling(uint w[16], uint state[8]) {
	uint a = 0x6a09e667U;
	uint b = 0xbb67ae85U;
	uint c = 0x3c6ef372U;
	uint d = 0xa54ff53aU;
	uint e = 0x510e527fU;
	uint f = 0x9b05688cU;
	uint g = 0x1f83d9abU;
	uint h = 0x5be0cd19U;

	for (int i = 0; i < 64; ++i) {
		uint wi;
		if (i < 16) {
			wi = w[i];
		} else {
			wi = w[(i - 16) & 15] + sha_sig0(w[(i - 15) & 15]) + w[(i - 7) & 15] + sha_sig1(w[(i - 2) & 15]);
			w[i & 15] = wi;
		}
		const uint t1 = h + sha_csig1(e) + ((e & f) ^ (~e & g)) + SHA256_K[i] + wi;
		const uint t2 = sha_csig0(a) + ((a & b) ^ (a & c) ^ (b & c));
		h = g;
		g = f;
		f = e;
		e = d + t1;
		d = c;
		c = b;
		b = a;
		a = t1 + t2;
	}

	state[0] = a + 0x6a09e667U;
	state[1] = b + 0xbb67ae85U;
	state[2] = c + 0x3c6ef372U;
	state[3] = d + 0xa54ff53aU;
	state[4] = e + 0x510e527fU;
	state[5] = f + 0x9b05688cU;
	state[6] = g + 0x1f83d9abU;
	state[7] = h + 0x5be0cd19U;
}

// Computes the 4-byte TRON Base58Check checksum = double_sha256(0x41 || hash20)[0..3]
// directly from the 20 raw hash bytes (given as 6 pre-packed big-endian SHA-256 words w0..w5).
static inline uint tron_checksum_from_words(
	const uint w0, const uint w1, const uint w2,
	const uint w3, const uint w4, const uint w5)
{
	uint w[16];
	w[0] = w0;
	w[1] = w1;
	w[2] = w2;
	w[3] = w3;
	w[4] = w4;
	w[5] = w5;
	w[6] = 0U; w[7] = 0U; w[8] = 0U; w[9] = 0U;
	w[10] = 0U; w[11] = 0U; w[12] = 0U; w[13] = 0U; w[14] = 0U;
	w[15] = 168U; // 21 bytes * 8 bits

	uint h1[8];
	sha256_block_rolling(w, h1);

	// Second SHA-256 over the 32-byte digest h1[0..7]
	w[0] = h1[0]; w[1] = h1[1]; w[2] = h1[2]; w[3] = h1[3];
	w[4] = h1[4]; w[5] = h1[5]; w[6] = h1[6]; w[7] = h1[7];
	w[8] = 0x80000000U;
	w[9] = 0U; w[10] = 0U; w[11] = 0U; w[12] = 0U; w[13] = 0U; w[14] = 0U;
	w[15] = 256U; // 32 bytes * 8 bits

	uint h2[8];
	sha256_block_rolling(w, h2);
	return h2[0];
}

__constant const char BASE58_ALPHABET[59] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

// Exact weights 256^(24-i) mod 3364 (= 58^2) for i = 0..24.
// Maximum weighted sum = 9,180,255 << 2^32 (zero overflow in 32-bit uint).
__constant const uint B58_W3364[25] = {
	1064U, 924U, 1068U, 1016U, 3184U, 2588U, 2336U, 3268U, 1156U,
	3040U, 2640U, 168U, 500U, 1408U, 2108U, 1388U, 1648U, 900U,
	516U, 1776U, 480U, 948U, 1620U, 256U, 1U
};

// Computes (tron25 mod 58^2) in ~25 uint multiply-adds without running full Base58.
static inline uint tron25_mod_3364(const uchar tron25[25]) {
	uint sum = 0U;
	for (int i = 0; i < 25; ++i) {
		sum += (uint)tron25[i] * B58_W3364[i];
	}
	return sum % 3364U;
}

// Safe, fast 32-bit-limb Base58 encoding for 25-byte TRON addresses (0x41 || hash20 || chk4).
// Always produces 34 characters (zero leading zero bytes since tron25[0] == 0x41).
// Output buffer MUST be at least 35 bytes; digits array has 36 entries (fixes original OOB bug!).
static inline int base58_encode25_tron(const uchar input[25], char output[40]) {
	// Pack 25 big-endian bytes into 7 32-bit limbs (n[0] = LSB, n[6] = top byte input[0])
	uint n[7];
	n[6] = (uint)input[0];
	n[5] = ((uint)input[1] << 24)  | ((uint)input[2] << 16)  | ((uint)input[3] << 8)  | (uint)input[4];
	n[4] = ((uint)input[5] << 24)  | ((uint)input[6] << 16)  | ((uint)input[7] << 8)  | (uint)input[8];
	n[3] = ((uint)input[9] << 24)  | ((uint)input[10] << 16) | ((uint)input[11] << 8) | (uint)input[12];
	n[2] = ((uint)input[13] << 24) | ((uint)input[14] << 16) | ((uint)input[15] << 8) | (uint)input[16];
	n[1] = ((uint)input[17] << 24) | ((uint)input[18] << 16) | ((uint)input[19] << 8) | (uint)input[20];
	n[0] = ((uint)input[21] << 24) | ((uint)input[22] << 16) | ((uint)input[23] << 8) | (uint)input[24];

	int top = 6;
	while (top >= 0 && n[top] == 0U) {
		--top;
	}

	uchar digits[36];
	int nd = 0;
	while (top >= 0 && nd < 36) {
		ulong rem = 0UL;
		for (int i = top; i >= 0; --i) {
			const ulong cur = (rem << 32) | (ulong)n[i];
			n[i] = (uint)(cur / 58UL);
			rem = cur % 58UL;
		}
		digits[nd++] = (uchar)rem;
		while (top >= 0 && n[top] == 0U) {
			--top;
		}
	}

	int zero_count = 0;
	while (zero_count < 25 && input[zero_count] == 0) {
		++zero_count;
	}

	int out_idx = 0;
	for (int i = 0; i < zero_count && out_idx < 39; ++i) {
		output[out_idx++] = '1';
	}
	for (int i = nd - 1; i >= 0 && out_idx < 39; --i) {
		output[out_idx++] = BASE58_ALPHABET[digits[i]];
	}
	output[out_idx] = '\0';
	return out_idx;
}
)";

#endif /* HPP_KERNEL_SHA256 */
