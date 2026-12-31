#ifndef HPP_TYPES
#define HPP_TYPES

/* The structs declared in this file have explicit size and alignment hints
 * to guarantee an identical binary layout between C++ host code and OpenCL kernels.
 */

#include <cstdint>

#ifndef TRON_NO_OPENCL
#if defined(__APPLE__) || defined(__MACOSX)
#include <OpenCL/cl.h>
#else
#include <CL/cl.h>
#endif
#else
typedef uint8_t cl_uchar;
typedef uint32_t cl_uint;
typedef uint64_t cl_ulong;
typedef int32_t cl_int;
typedef struct { uint64_t s[4]; } cl_ulong4;
#endif

#define MP_NWORDS 8

// Maximum number of hits captured per OpenCL device per round (slot 0 holds atomic count, slots 1..CAPACITY hold hits)
#define PROFANITY_HIT_CAPACITY 256

// Maximum number of matching rules loaded into constant memory (prevents cl_uchar overflow; uses cl_uint)
#define TRON_MAX_MATCHING_RULES 256

typedef cl_uint mp_word;

typedef struct alignas(16) {
	mp_word d[MP_NWORDS];
} mp_number;

typedef struct alignas(16) {
	mp_number x;
	mp_number y;
} point;

// Result buffer layout:
//   pResult[0].found = atomic count of total matches in this round (may exceed PROFANITY_HIT_CAPACITY)
//   pResult[1..PROFANITY_HIT_CAPACITY]:
//     found     = matched rule index (0-based) + 1 (so non-zero indicates valid slot)
//     foundId   = work-item global id
//     foundHash = 20-byte Keccak-256 tail (ETH/TRON raw 20-byte address)
typedef struct {
	cl_uint found;
	cl_uint foundId;
	cl_uchar foundHash[20];
} result;

// Compact per-rule descriptor uploaded to OpenCL constant memory
typedef struct alignas(16) {
	cl_uchar mask[20];       // [0..9]: prefix ASCII bitmasks, [10..19]: suffix ASCII bitmasks (address[24..33])
	cl_uchar target[20];     // [0..9]: prefix expected ASCII, [10..19]: suffix expected ASCII
	cl_uint prefixCount;     // 0..10
	cl_uint suffixCount;     // 0..10
	cl_ulong prefixMinTop64; // Inclusive lower bound on top 64 bits (0x41 || hash20[0..6])
	cl_ulong prefixMaxTop64; // Inclusive upper bound on top 64 bits (0x41 || hash20[0..6])
} tron_rule_gpu;

static_assert(sizeof(mp_number) == 32, "mp_number must be 32 bytes");
static_assert(alignof(mp_number) == 16, "mp_number must be 16-byte aligned");
static_assert(sizeof(point) == 64, "point must be 64 bytes");
static_assert(sizeof(result) == 28, "result must be 28 bytes");
static_assert(sizeof(tron_rule_gpu) == 64, "tron_rule_gpu must be 64 bytes");

#endif /* HPP_TYPES */