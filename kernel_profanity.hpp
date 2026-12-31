#ifndef HPP_KERNEL_PROFANITY
#define HPP_KERNEL_PROFANITY

#include <string>

// Version string included in OpenCL binary cache key so kernel changes auto-invalidate stale caches.
inline const std::string KERNEL_PROFANITY_VERSION = "tron-profanity-v2.0-pubkey-fused";

const std::string kernel_profanity = R"(
#define MP_WORDS 8
#define MP_BITS 32
#define bswap32(n) (rotate((n) & 0x00FF00FFU, 24U) | (rotate((n), 8U) & 0x00FF00FFU))

#ifndef PROFANITY_HIT_CAPACITY
#define PROFANITY_HIT_CAPACITY 256
#endif

typedef uint mp_word;
typedef struct __attribute__((aligned(16))) {
	mp_word d[MP_WORDS];
} mp_number;

// secp256k1 field prime p = 2^256 - 2^32 - 977
__constant const mp_number mod              = { {0xfffffc2fU, 0xfffffffeU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU} };
__constant const mp_number tripleNegativeGx = { {0xbb17b196U, 0xf2287becU, 0x76958573U, 0xf82c096eU, 0x946adeeaU, 0xff1ed83eU, 0x1269ccfaU, 0x92c4cc83U} };
__constant const mp_number doubleNegativeGy = { {0x09de52bfU, 0xc7705edfU, 0xb2f557ccU, 0x05d0976eU, 0xe3ddeeaeU, 0x44b60807U, 0xb2b87735U, 0x6f8a4b11U} };
__constant const mp_number negativeGy       = { {0x04ef2777U, 0x63b82f6fU, 0x597aabe6U, 0x02e84bb7U, 0xf1eef757U, 0xa25b0403U, 0xd95c3b9aU, 0xb7c52588U} };
__constant const mp_number negativeGx       = { {0xe907e497U, 0xa60d7ea3U, 0xd231d726U, 0xfd640324U, 0x3178f4f8U, 0xaa5f9d6aU, 0x06234453U, 0x86419981U} };

static inline mp_word mp_sub(mp_number * const r, const mp_number * const a, const mp_number * const b) {
	mp_word t, c = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		t = a->d[i] - b->d[i] - c;
		c = t > a->d[i] ? 1U : (t == a->d[i] ? c : 0U);
		r->d[i] = t;
	}
	return c;
}

static inline mp_word mp_sub_mod(mp_number * const r) {
	mp_word t, c = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		t = r->d[i] - mod.d[i] - c;
		c = t > r->d[i] ? 1U : (t == r->d[i] ? c : 0U);
		r->d[i] = t;
	}
	return c;
}

static inline void mp_mod_sub(mp_number * const r, const mp_number * const a, const mp_number * const b) {
	mp_word i, t, c = 0U;
	for (i = 0; i < MP_WORDS; ++i) {
		t = a->d[i] - b->d[i] - c;
		c = t < a->d[i] ? 0U : (t == a->d[i] ? c : 1U);
		r->d[i] = t;
	}
	if (c) {
		c = 0U;
		for (i = 0; i < MP_WORDS; ++i) {
			r->d[i] += mod.d[i] + c;
			c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
		}
	}
}

static inline void mp_mod_sub_const(mp_number * const r, __constant const mp_number * const a, const mp_number * const b) {
	mp_word i, t, c = 0U;
	for (i = 0; i < MP_WORDS; ++i) {
		t = a->d[i] - b->d[i] - c;
		c = t < a->d[i] ? 0U : (t == a->d[i] ? c : 1U);
		r->d[i] = t;
	}
	if (c) {
		c = 0U;
		for (i = 0; i < MP_WORDS; ++i) {
			r->d[i] += mod.d[i] + c;
			c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
		}
	}
}

static inline void mp_mod_sub_const_b(mp_number * const r, const mp_number * const a, __constant const mp_number * const b) {
	mp_word i, t, c = 0U;
	for (i = 0; i < MP_WORDS; ++i) {
		t = a->d[i] - b->d[i] - c;
		c = t < a->d[i] ? 0U : (t == a->d[i] ? c : 1U);
		r->d[i] = t;
	}
	if (c) {
		c = 0U;
		for (i = 0; i < MP_WORDS; ++i) {
			r->d[i] += mod.d[i] + c;
			c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
		}
	}
}

static inline void mp_mod_sub_gx(mp_number * const r, const mp_number * const a) {
	mp_word i, t, c = 0U;
	t = a->d[0] - 0x16f81798U; c = t < a->d[0] ? 0U : (t == a->d[0] ? c : 1U); r->d[0] = t;
	t = a->d[1] - 0x59f2815bU - c; c = t < a->d[1] ? 0U : (t == a->d[1] ? c : 1U); r->d[1] = t;
	t = a->d[2] - 0x2dce28d9U - c; c = t < a->d[2] ? 0U : (t == a->d[2] ? c : 1U); r->d[2] = t;
	t = a->d[3] - 0x029bfcdbU - c; c = t < a->d[3] ? 0U : (t == a->d[3] ? c : 1U); r->d[3] = t;
	t = a->d[4] - 0xce870b07U - c; c = t < a->d[4] ? 0U : (t == a->d[4] ? c : 1U); r->d[4] = t;
	t = a->d[5] - 0x55a06295U - c; c = t < a->d[5] ? 0U : (t == a->d[5] ? c : 1U); r->d[5] = t;
	t = a->d[6] - 0xf9dcbbacU - c; c = t < a->d[6] ? 0U : (t == a->d[6] ? c : 1U); r->d[6] = t;
	t = a->d[7] - 0x79be667eU - c; c = t < a->d[7] ? 0U : (t == a->d[7] ? c : 1U); r->d[7] = t;
	if (c) {
		c = 0U;
		for (i = 0; i < MP_WORDS; ++i) {
			r->d[i] += mod.d[i] + c;
			c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
		}
	}
}

static inline void mp_mod_sub_gy(mp_number * const r, const mp_number * const a) {
	mp_word i, t, c = 0U;
	t = a->d[0] - 0xfb10d4b8U; c = t < a->d[0] ? 0U : (t == a->d[0] ? c : 1U); r->d[0] = t;
	t = a->d[1] - 0x9c47d08fU - c; c = t < a->d[1] ? 0U : (t == a->d[1] ? c : 1U); r->d[1] = t;
	t = a->d[2] - 0xa6855419U - c; c = t < a->d[2] ? 0U : (t == a->d[2] ? c : 1U); r->d[2] = t;
	t = a->d[3] - 0xfd17b448U - c; c = t < a->d[3] ? 0U : (t == a->d[3] ? c : 1U); r->d[3] = t;
	t = a->d[4] - 0x0e1108a8U - c; c = t < a->d[4] ? 0U : (t == a->d[4] ? c : 1U); r->d[4] = t;
	t = a->d[5] - 0x5da4fbfcU - c; c = t < a->d[5] ? 0U : (t == a->d[5] ? c : 1U); r->d[5] = t;
	t = a->d[6] - 0x26a3c465U - c; c = t < a->d[6] ? 0U : (t == a->d[6] ? c : 1U); r->d[6] = t;
	t = a->d[7] - 0x483ada77U - c; c = t < a->d[7] ? 0U : (t == a->d[7] ? c : 1U); r->d[7] = t;
	if (c) {
		c = 0U;
		for (i = 0; i < MP_WORDS; ++i) {
			r->d[i] += mod.d[i] + c;
			c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
		}
	}
}

static inline mp_word mp_add(mp_number * const r, const mp_number * const a) {
	mp_word c = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		r->d[i] += a->d[i] + c;
		c = r->d[i] < a->d[i] ? 1U : (r->d[i] == a->d[i] ? c : 0U);
	}
	return c;
}

static inline mp_word mp_add_mod(mp_number * const r) {
	mp_word c = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		r->d[i] += mod.d[i] + c;
		c = r->d[i] < mod.d[i] ? 1U : (r->d[i] == mod.d[i] ? c : 0U);
	}
	return c;
}

static inline mp_word mp_add_more(mp_number * const r, mp_word * const extraR, const mp_number * const a, const mp_word * const extraA) {
	const mp_word c = mp_add(r, a);
	*extraR += *extraA + c;
	return *extraR < *extraA ? 1U : (*extraR == *extraA ? c : 0U);
}

static inline mp_word mp_gte(const mp_number * const a, const mp_number * const b) {
	mp_word l = 0U, g = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		if (a->d[i] < b->d[i]) l |= (1U << i);
		if (a->d[i] > b->d[i]) g |= (1U << i);
	}
	return g >= l;
}

static inline void mp_shr_extra(mp_number * const r, mp_word * const e) {
	r->d[0] = (r->d[1] << 31) | (r->d[0] >> 1);
	r->d[1] = (r->d[2] << 31) | (r->d[1] >> 1);
	r->d[2] = (r->d[3] << 31) | (r->d[2] >> 1);
	r->d[3] = (r->d[4] << 31) | (r->d[3] >> 1);
	r->d[4] = (r->d[5] << 31) | (r->d[4] >> 1);
	r->d[5] = (r->d[6] << 31) | (r->d[5] >> 1);
	r->d[6] = (r->d[7] << 31) | (r->d[6] >> 1);
	r->d[7] = (*e << 31) | (r->d[7] >> 1);
	*e >>= 1;
}

static inline void mp_shr(mp_number * const r) {
	r->d[0] = (r->d[1] << 31) | (r->d[0] >> 1);
	r->d[1] = (r->d[2] << 31) | (r->d[1] >> 1);
	r->d[2] = (r->d[3] << 31) | (r->d[2] >> 1);
	r->d[3] = (r->d[4] << 31) | (r->d[3] >> 1);
	r->d[4] = (r->d[5] << 31) | (r->d[4] >> 1);
	r->d[5] = (r->d[6] << 31) | (r->d[5] >> 1);
	r->d[6] = (r->d[7] << 31) | (r->d[6] >> 1);
	r->d[7] >>= 1;
}

static inline mp_word mp_mul_word_add_extra(mp_number * const r, const mp_number * const a, const mp_word w, mp_word * const extra) {
	mp_word cM = 0U;
	mp_word cA = 0U;
	mp_word tM = 0U;
	for (mp_word i = 0; i < MP_WORDS; ++i) {
		tM = (a->d[i] * w + cM);
		cM = mul_hi(a->d[i], w) + (tM < cM);
		r->d[i] += tM + cA;
		cA = r->d[i] < tM ? 1U : (r->d[i] == tM ? cA : 0U);
	}
	*extra += cM + cA;
	return *extra < cM ? 1U : (*extra == cM ? cA : 0U);
}

// Fast secp256k1 prime reduction (from 1inch/1miner / @madera):
// Since p = 2^256 - (2^32 + 977), (r - q*p) mod 2^256 == (r + q*(2^32 + 977)) mod 2^256.
static inline void mp_mul_mod_word_sub(mp_number * const r, const mp_word w, const bool withModHigher) {
	const mp_word lo977 = 977U * w;
	const mp_word hi977 = mul_hi(977U, w);

	const mp_word p0 = lo977;
	const ulong p1_full = (ulong)w + (ulong)hi977 + (withModHigher ? 0x000003D1UL : 0UL);
	const mp_word p1 = (mp_word)p1_full;
	const mp_word p2 = (mp_word)(p1_full >> 32) + (withModHigher ? 1U : 0U);

	ulong s = (ulong)r->d[0] + (ulong)p0;
	r->d[0] = (mp_word)s;
	mp_word c = (mp_word)(s >> 32);

	s = (ulong)r->d[1] + (ulong)p1 + (ulong)c;
	r->d[1] = (mp_word)s;
	c = (mp_word)(s >> 32);

	s = (ulong)r->d[2] + (ulong)p2 + (ulong)c;
	r->d[2] = (mp_word)s;
	c = (mp_word)(s >> 32);

	for (mp_word i = 3; i < MP_WORDS; ++i) {
		s = (ulong)r->d[i] + (ulong)c;
		r->d[i] = (mp_word)s;
		c = (mp_word)(s >> 32);
	}
}

static inline void mp_mod_mul(mp_number * const r, const mp_number * const X, const mp_number * const Y) {
	mp_number Z = { {0U} };
	mp_word extraWord;
	for (int i = MP_WORDS - 1; i >= 0; --i) {
		extraWord = Z.d[7];
		Z.d[7] = Z.d[6]; Z.d[6] = Z.d[5]; Z.d[5] = Z.d[4]; Z.d[4] = Z.d[3];
		Z.d[3] = Z.d[2]; Z.d[2] = Z.d[1]; Z.d[1] = Z.d[0]; Z.d[0] = 0U;
		const bool overflow = mp_mul_word_add_extra(&Z, X, Y->d[i], &extraWord) != 0U;
		mp_mul_mod_word_sub(&Z, extraWord, overflow);
	}
	*r = Z;
}

static inline void mp_mod_inverse(mp_number * const r) {
	mp_number A = { { 1U } };
	mp_number C = { { 0U } };
	mp_number v = mod;

	mp_word extraA = 0U;
	mp_word extraC = 0U;

	while (r->d[0] || r->d[1] || r->d[2] || r->d[3] || r->d[4] || r->d[5] || r->d[6] || r->d[7]) {
		while (!(r->d[0] & 1U)) {
			mp_shr(r);
			if (A.d[0] & 1U) {
				extraA += mp_add_mod(&A);
			}
			mp_shr_extra(&A, &extraA);
		}
		while (!(v.d[0] & 1U)) {
			mp_shr(&v);
			if (C.d[0] & 1U) {
				extraC += mp_add_mod(&C);
			}
			mp_shr_extra(&C, &extraC);
		}
		if (mp_gte(r, &v)) {
			mp_sub(r, r, &v);
			mp_add_more(&A, &extraA, &C, &extraC);
		} else {
			mp_sub(&v, &v, r);
			mp_add_more(&C, &extraC, &A, &extraA);
		}
	}

	while (extraC) {
		extraC -= mp_sub_mod(&C);
	}

	v = mod;
	mp_sub(r, &v, &C);
}

typedef struct __attribute__((aligned(16))) {
	mp_number x;
	mp_number y;
} point;

static inline bool mp_eq(const mp_number * const a, const mp_number * const b) {
	return ((a->d[0] ^ b->d[0]) | (a->d[1] ^ b->d[1]) | (a->d[2] ^ b->d[2]) | (a->d[3] ^ b->d[3]) |
	        (a->d[4] ^ b->d[4]) | (a->d[5] ^ b->d[5]) | (a->d[6] ^ b->d[6]) | (a->d[7] ^ b->d[7])) == 0U;
}

static inline void point_add(point * const r, const point * const p, const point * const o) {
	mp_number tmp;
	mp_number newX;
	mp_number newY;

	if (mp_eq(&p->x, &o->x)) {
		// Point doubling (used during init if p == o)
		mp_number threeX2, twoY;
		mp_mod_mul(&tmp, &p->x, &p->x);
		// threeX2 = 3 * x^2 mod p
		mp_number zero = { {0U} };
		mp_mod_sub(&threeX2, &zero, &tmp); // -x^2
		mp_mod_sub(&threeX2, &tmp, &threeX2); // 2*x^2
		mp_number negTmp;
		mp_mod_sub(&negTmp, &zero, &tmp);
		mp_mod_sub(&threeX2, &threeX2, &negTmp); // 3*x^2

		mp_number negY;
		mp_mod_sub(&negY, &zero, &p->y);
		mp_mod_sub(&twoY, &p->y, &negY); // 2*y
		mp_mod_inverse(&twoY);
		mp_mod_mul(&tmp, &threeX2, &twoY);
	} else {
		mp_mod_sub(&tmp, &o->x, &p->x);
		mp_mod_inverse(&tmp);
		mp_mod_sub(&newX, &o->y, &p->y);
		mp_mod_mul(&tmp, &tmp, &newX);
	}

	mp_mod_mul(&newX, &tmp, &tmp);
	mp_mod_sub(&newX, &newX, &p->x);
	mp_mod_sub(&newX, &newX, &o->x);

	mp_mod_sub(&newY, &p->x, &newX);
	mp_mod_mul(&newY, &newY, &tmp);
	mp_mod_sub(&newY, &newY, &p->y);

	r->x = newX;
	r->y = newY;
}

typedef struct {
	uint found;
	uint foundId;
	uchar foundHash[20];
} result;

typedef struct __attribute__((aligned(16))) {
	uchar mask[20];
	uchar target[20];
	uint prefixCount;
	uint suffixCount;
	ulong prefixMinTop64;
	ulong prefixMaxTop64;
} tron_rule_gpu;

static inline void profanity_init_seed(
	__global const point * const precomp,
	point * const p,
	bool * const pIsFirst,
	const size_t precompOffset,
	const ulong seed)
{
	point o;
	for (uchar i = 0; i < 8; ++i) {
		const uchar shift = i * 8;
		const uchar byte = (uchar)((seed >> shift) & 0xFFUL);
		if (byte) {
			o = precomp[precompOffset + (size_t)i * 255 + (size_t)(byte - 1)];
			if (*pIsFirst) {
				*p = o;
				*pIsFirst = false;
			} else {
				point_add(p, p, &o);
			}
		}
	}
}

static inline void profanity_finalize_init_point(
	__global const point * const precomp,
	__global mp_number * const pDeltaX,
	__global mp_number * const pPrevLambda,
	point p,
	const size_t id)
{
	mp_number tmp1, tmp2;
	point tmp3;

	// Current lambda at p: (p.y - G.y) / (p.x - G.x)
	mp_mod_sub_gx(&tmp1, &p.x);
	mp_mod_inverse(&tmp1);
	mp_mod_sub_gy(&tmp2, &p.y);
	mp_mod_mul(&tmp1, &tmp1, &tmp2);

	// Advance once to p + G (precomp[0] == G)
	tmp3 = precomp[0];
	point_add(&p, &tmp3, &p);

	// Store deltaX = (p + G).x - G.x and prevLambda
	mp_mod_sub_gx(&p.x, &p.x);
	pDeltaX[id] = p.x;
	pPrevLambda[id] = tmp1;
}

// Public-key separated initialization (DEFAULT SECURE MODE):
// Computes P = P0 + (seed + id * 2^192) * G. No base private key ever enters GPU memory!
__kernel void profanity_init_pubkey(
	__global const point * const precomp,
	__global mp_number * const pDeltaX,
	__global mp_number * const pPrevLambda,
	__global result * const pResult,
	const ulong4 seed,
	const ulong4 pubX,
	const ulong4 pubY)
{
	const size_t id = get_global_id(0);

	point p;
	p.x.d[0] = (uint)(pubX.x & 0xFFFFFFFFUL); p.x.d[1] = (uint)(pubX.x >> 32);
	p.x.d[2] = (uint)(pubX.y & 0xFFFFFFFFUL); p.x.d[3] = (uint)(pubX.y >> 32);
	p.x.d[4] = (uint)(pubX.z & 0xFFFFFFFFUL); p.x.d[5] = (uint)(pubX.z >> 32);
	p.x.d[6] = (uint)(pubX.w & 0xFFFFFFFFUL); p.x.d[7] = (uint)(pubX.w >> 32);

	p.y.d[0] = (uint)(pubY.x & 0xFFFFFFFFUL); p.y.d[1] = (uint)(pubY.x >> 32);
	p.y.d[2] = (uint)(pubY.y & 0xFFFFFFFFUL); p.y.d[3] = (uint)(pubY.y >> 32);
	p.y.d[4] = (uint)(pubY.z & 0xFFFFFFFFUL); p.y.d[5] = (uint)(pubY.z >> 32);
	p.y.d[6] = (uint)(pubY.w & 0xFFFFFFFFUL); p.y.d[7] = (uint)(pubY.w >> 32);

	point p_offset;
	bool bIsFirst = true;

	profanity_init_seed(precomp, &p_offset, &bIsFirst, 8 * 255 * 0, seed.x);
	profanity_init_seed(precomp, &p_offset, &bIsFirst, 8 * 255 * 1, seed.y);
	profanity_init_seed(precomp, &p_offset, &bIsFirst, 8 * 255 * 2, seed.z);
	profanity_init_seed(precomp, &p_offset, &bIsFirst, 8 * 255 * 3, seed.w + (ulong)id);

	if (!bIsFirst) {
		point_add(&p, &p, &p_offset);
	}

	profanity_finalize_init_point(precomp, pDeltaX, pPrevLambda, p, id);

	if (id == 0) {
		pResult[0].found = 0U;
	}
}

// Legacy direct-key initialization (explicit --unsafe-direct-key compatibility mode only)
__kernel void profanity_init_direct(
	__global const point * const precomp,
	__global mp_number * const pDeltaX,
	__global mp_number * const pPrevLambda,
	__global result * const pResult,
	const ulong4 seed)
{
	const size_t id = get_global_id(0);
	point p = precomp[0];
	bool bIsFirst = true;

	profanity_init_seed(precomp, &p, &bIsFirst, 8 * 255 * 0, seed.x);
	profanity_init_seed(precomp, &p, &bIsFirst, 8 * 255 * 1, seed.y);
	profanity_init_seed(precomp, &p, &bIsFirst, 8 * 255 * 2, seed.z);
	profanity_init_seed(precomp, &p, &bIsFirst, 8 * 255 * 3, seed.w + (ulong)id);

	profanity_finalize_init_point(precomp, pDeltaX, pPrevLambda, p, id);

	if (id == 0) {
		pResult[0].found = 0U;
	}
}

__kernel void profanity_inverse(
	__global const mp_number * const pDeltaX,
	__global mp_number * const pInverse)
{
	const size_t id = get_global_id(0) * PROFANITY_INVERSE_SIZE;

	mp_number negDoubleGy = doubleNegativeGy;
	mp_number copy1, copy2;
	mp_number buffer[PROFANITY_INVERSE_SIZE];
	mp_number buffer2[PROFANITY_INVERSE_SIZE];

	buffer[0] = pDeltaX[id];
	for (uint i = 1; i < PROFANITY_INVERSE_SIZE; ++i) {
		buffer2[i] = pDeltaX[id + i];
		mp_mod_mul(&buffer[i], &buffer2[i], &buffer[i - 1]);
	}

	copy1 = buffer[PROFANITY_INVERSE_SIZE - 1];
	mp_mod_inverse(&copy1);
	mp_mod_mul(&copy1, &copy1, &negDoubleGy);

	for (uint i = PROFANITY_INVERSE_SIZE - 1; i > 0; --i) {
		mp_mod_mul(&copy2, &copy1, &buffer[i - 1]);
		mp_mod_mul(&copy1, &copy1, &buffer2[i]);
		pInverse[id + i] = copy2;
	}

	pInverse[id] = copy1;
}

static inline uchar hash_byte(const uint address[5], const int i) {
	return (uchar)((address[i >> 2] >> ((i & 3) << 3)) & 0xFFU);
}

// Fused point-iteration + Keccak-256 + lossless prefix/suffix prefilters + double-SHA256 +
// safe 32-bit-limb Base58 + fixed 10-char suffix & multi-rule matching kernel.
// Eliminates global memory roundtrip of 20-byte hashes and separate score kernel launch.
__kernel void profanity_iterate_tron(
	__global mp_number * const pDeltaX,
	__global const mp_number * const pInverse,
	__global mp_number * const pPrevLambda,
	__global result * const pResult,
	__constant const tron_rule_gpu * const rules,
	const uint ruleCount,
	const uint enablePrefixPrefilter,
	const uint suffixPrefilterDepth)
{
	const size_t id = get_global_id(0);

	mp_number dX = pDeltaX[id];
	mp_number tmp = pInverse[id];
	mp_number lambda = pPrevLambda[id];

	// lambda' = (-2*G_y / dX) - lambda
	mp_mod_sub(&lambda, &tmp, &lambda);

	// lambda^2
	mp_mod_mul(&tmp, &lambda, &lambda);

	// dX' = lambda^2 - dX - 3*G_x = (-3*G_x) - (dX - lambda^2)
	mp_mod_sub(&dX, &dX, &tmp);
	mp_mod_sub_const(&dX, &tripleNegativeGx, &dX);

	pDeltaX[id] = dX;
	pPrevLambda[id] = lambda;

	// y' = -G_y - lambda * dX'
	mp_mod_mul(&tmp, &lambda, &dX);
	mp_mod_sub_const(&tmp, &negativeGy, &tmp);

	// Restore X' = dX' + G_x = dX' - (-G_x)
	mp_mod_sub_const_b(&dX, &dX, &negativeGx);

	// Keccak-256(X_be || Y_be)
	ethhash h = { { 0 } };
	h.d[0]  = bswap32(dX.d[7]);
	h.d[1]  = bswap32(dX.d[6]);
	h.d[2]  = bswap32(dX.d[5]);
	h.d[3]  = bswap32(dX.d[4]);
	h.d[4]  = bswap32(dX.d[3]);
	h.d[5]  = bswap32(dX.d[2]);
	h.d[6]  = bswap32(dX.d[1]);
	h.d[7]  = bswap32(dX.d[0]);
	h.d[8]  = bswap32(tmp.d[7]);
	h.d[9]  = bswap32(tmp.d[6]);
	h.d[10] = bswap32(tmp.d[5]);
	h.d[11] = bswap32(tmp.d[4]);
	h.d[12] = bswap32(tmp.d[3]);
	h.d[13] = bswap32(tmp.d[2]);
	h.d[14] = bswap32(tmp.d[1]);
	h.d[15] = bswap32(tmp.d[0]);
	h.d[16] ^= 0x01U;

	sha3_keccakf(&h);

	const uint addr[5] = { h.d[3], h.d[4], h.d[5], h.d[6], h.d[7] };

	// Unpack the 20 raw address bytes once for SHA-256 words & prefix top64 prefilter
	const uchar b0  = hash_byte(addr, 0);
	const uchar b1  = hash_byte(addr, 1);
	const uchar b2  = hash_byte(addr, 2);
	const uchar b3  = hash_byte(addr, 3);
	const uchar b4  = hash_byte(addr, 4);
	const uchar b5  = hash_byte(addr, 5);
	const uchar b6  = hash_byte(addr, 6);

	const uint w0 = (0x41U << 24) | ((uint)b0 << 16) | ((uint)b1 << 8) | (uint)b2;
	const uint w1 = ((uint)b3 << 24) | ((uint)b4 << 16) | ((uint)b5 << 8) | (uint)b6;

	// Fast lossless prefilter #1 (BEFORE double-SHA256!):
	// Check if top 64 bits (0x41 || hash20[0..6]) lie inside ANY rule's exact Base58 prefix range.
	if (enablePrefixPrefilter) {
		const ulong top64 = ((ulong)w0 << 32) | (ulong)w1;
		bool prefixPass = false;
		for (uint r = 0; r < ruleCount; ++r) {
			if (top64 >= rules[r].prefixMinTop64 && top64 <= rules[r].prefixMaxTop64) {
				prefixPass = true;
				break;
			}
		}
		if (!prefixPass) {
			return;
		}
	}

	const uchar b7  = hash_byte(addr, 7);
	const uchar b8  = hash_byte(addr, 8);
	const uchar b9  = hash_byte(addr, 9);
	const uchar b10 = hash_byte(addr, 10);
	const uchar b11 = hash_byte(addr, 11);
	const uchar b12 = hash_byte(addr, 12);
	const uchar b13 = hash_byte(addr, 13);
	const uchar b14 = hash_byte(addr, 14);
	const uchar b15 = hash_byte(addr, 15);
	const uchar b16 = hash_byte(addr, 16);
	const uchar b17 = hash_byte(addr, 17);
	const uchar b18 = hash_byte(addr, 18);
	const uchar b19 = hash_byte(addr, 19);

	const uint w2 = ((uint)b7  << 24) | ((uint)b8  << 16) | ((uint)b9  << 8) | (uint)b10;
	const uint w3 = ((uint)b11 << 24) | ((uint)b12 << 16) | ((uint)b13 << 8) | (uint)b14;
	const uint w4 = ((uint)b15 << 24) | ((uint)b16 << 16) | ((uint)b17 << 8) | (uint)b18;
	const uint w5 = ((uint)b19 << 24) | 0x00800000U;

	const uint chk = tron_checksum_from_words(w0, w1, w2, w3, w4, w5);

	uchar tron25[25];
	tron25[0]  = 0x41;
	tron25[1]  = b0;  tron25[2]  = b1;  tron25[3]  = b2;  tron25[4]  = b3;
	tron25[5]  = b4;  tron25[6]  = b5;  tron25[7]  = b6;  tron25[8]  = b7;
	tron25[9]  = b8;  tron25[10] = b9;  tron25[11] = b10; tron25[12] = b11;
	tron25[13] = b12; tron25[14] = b13; tron25[15] = b14; tron25[16] = b15;
	tron25[17] = b16; tron25[18] = b17; tron25[19] = b18; tron25[20] = b19;
	tron25[21] = (uchar)((chk >> 24) & 0xFFU);
	tron25[22] = (uchar)((chk >> 16) & 0xFFU);
	tron25[23] = (uchar)((chk >> 8)  & 0xFFU);
	tron25[24] = (uchar)(chk & 0xFFU);

	// Fast lossless prefilter #2 (BEFORE full Base58 encoding!):
	// Computes the exact last 2 Base58 digits via dot product mod 3364 (= 58^2),
	// eliminating 98.28% (depth=1) to 99.97% (depth=2) of Base58 encodings with zero false negatives.
	if (suffixPrefilterDepth > 0U) {
		const uint rem3364 = tron25_mod_3364(tron25);
		const uchar c0 = (uchar)BASE58_ALPHABET[rem3364 % 58U];
		const uchar c1 = (uchar)BASE58_ALPHABET[rem3364 / 58U];
		bool suffixPass = false;
		for (uint r = 0; r < ruleCount; ++r) {
			if ((c0 & rules[r].mask[19]) == rules[r].target[19]) {
				if (suffixPrefilterDepth < 2U || (c1 & rules[r].mask[18]) == rules[r].target[18]) {
					suffixPass = true;
					break;
				}
			}
		}
		if (!suffixPass) {
			return;
		}
	}

	char tron_addr[40];
	const int alen = base58_encode25_tron(tron25, tron_addr);
	if (alen != 34) {
		return;
	}

	// Exact rule verification:
	//   - Within each rule: prefix[0..prefixCount-1] AND suffix[34-suffixCount..33] (up to 10 chars!)
	//   - Across rules: OR (first matching rule triggers a hit)
	for (uint r = 0; r < ruleCount; ++r) {
		const uint pCount = rules[r].prefixCount;
		const uint sCount = rules[r].suffixCount;
		bool matched = true;

		for (uint i = 0; i < pCount; ++i) {
			const uchar ch = (uchar)tron_addr[i];
			if (rules[r].mask[i] == 0 || (ch & rules[r].mask[i]) != rules[r].target[i]) {
				matched = false;
				break;
			}
		}

		if (matched) {
			// Fixed 10-char suffix boundary: k = 0..sCount-1 -> slot = 19..10 -> addr[33..24]
			for (uint k = 0; k < sCount; ++k) {
				const uint slot = 19U - k;
				const uchar ch = (uchar)tron_addr[33U - k];
				if (rules[r].mask[slot] == 0 || (ch & rules[r].mask[slot]) != rules[r].target[slot]) {
					matched = false;
					break;
				}
			}
		}

		if (matched) {
			const uint hitSlot = atomic_inc(&pResult[0].found);
			if (hitSlot < PROFANITY_HIT_CAPACITY) {
				pResult[hitSlot + 1].found = r + 1U;
				pResult[hitSlot + 1].foundId = (uint)id;
				for (int i = 0; i < 20; ++i) {
					pResult[hitSlot + 1].foundHash[i] = tron25[i + 1];
				}
			}
			break;
		}
	}
}

// Self-test helper kernel: converts an array of 64-byte big-endian (X||Y) public keys directly
// to 20-byte hash + 34-char TRON address on GPU so CPU/GPU crypto agreement can be exhaustively verified.
__kernel void profanity_test_pubkey_to_tron(
	__global const uchar * const pubkeys64,
	__global uchar * const outHash20,
	__global uchar * const outTronAddr35)
{
	const size_t id = get_global_id(0);
	__global const uchar * const pk = pubkeys64 + id * 64;

	ethhash h = { { 0 } };
	for (int i = 0; i < 64; ++i) {
		h.b[i] = pk[i];
	}
	h.b[64] ^= 0x01;
	sha3_keccakf(&h);

	const uint addr[5] = { h.d[3], h.d[4], h.d[5], h.d[6], h.d[7] };
	uchar b[20];
	for (int i = 0; i < 20; ++i) {
		b[i] = hash_byte(addr, i);
		outHash20[id * 20 + i] = b[i];
	}

	const uint w0 = (0x41U << 24) | ((uint)b[0] << 16) | ((uint)b[1] << 8) | (uint)b[2];
	const uint w1 = ((uint)b[3] << 24) | ((uint)b[4] << 16) | ((uint)b[5] << 8) | (uint)b[6];
	const uint w2 = ((uint)b[7] << 24) | ((uint)b[8] << 16) | ((uint)b[9] << 8) | (uint)b[10];
	const uint w3 = ((uint)b[11] << 24) | ((uint)b[12] << 16) | ((uint)b[13] << 8) | (uint)b[14];
	const uint w4 = ((uint)b[15] << 24) | ((uint)b[16] << 16) | ((uint)b[17] << 8) | (uint)b[18];
	const uint w5 = ((uint)b[19] << 24) | 0x00800000U;

	const uint chk = tron_checksum_from_words(w0, w1, w2, w3, w4, w5);

	uchar tron25[25];
	tron25[0] = 0x41;
	for (int i = 0; i < 20; ++i) tron25[i + 1] = b[i];
	tron25[21] = (uchar)((chk >> 24) & 0xFFU);
	tron25[22] = (uchar)((chk >> 16) & 0xFFU);
	tron25[23] = (uchar)((chk >> 8) & 0xFFU);
	tron25[24] = (uchar)(chk & 0xFFU);

	char tron_addr[40];
	const int alen = base58_encode25_tron(tron25, tron_addr);
	for (int i = 0; i < 34; ++i) {
		outTronAddr35[id * 35 + i] = (i < alen) ? (uchar)tron_addr[i] : 0;
	}
	outTronAddr35[id * 35 + 34] = 0;
}
)";

#endif /* HPP_KERNEL_PROFANITY */
