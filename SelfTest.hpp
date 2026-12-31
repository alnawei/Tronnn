#ifndef HPP_SELF_TEST
#define HPP_SELF_TEST

#include <string>

namespace tron {

struct SelfTestOptions {
	bool runOpenCL = true;
	bool allowCpuOpenCL = false; // If true, also test OpenCL CPU devices (e.g. PoCL) when no GPU is present
	bool verbose = true;
};

// Runs built-in cryptographic, matching, CPU backend, and OpenCL cross-verification self-tests.
// Returns 0 if every executed check passed, non-zero if any check failed.
int runSelfTest(const SelfTestOptions &opts);

} // namespace tron

#endif /* HPP_SELF_TEST */
