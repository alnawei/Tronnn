#ifndef HPP_SELF_TEST
#define HPP_SELF_TEST

#include <string>
#include <vector>

namespace tron {

struct SelfTestOptions {
	bool runOpenCL = true;
	bool allowCpuOpenCL = false; // If true, also test OpenCL CPU devices (e.g. PoCL) when no GPU is present
	bool verbose = true;
};

struct SelfTestItem {
	std::string name;
	std::string status; // "PASS", "FAIL", "SKIP"
	std::string detail;
};

struct SelfTestReport {
	int passed = 0;
	int failed = 0;
	int skipped = 0;
	std::string csprngBackend;
	std::string openclDeviceLabel;
	std::vector<SelfTestItem> items;
};

// Runs built-in cryptographic, matching, CPU backend, and OpenCL cross-verification self-tests
// and returns a structured report suitable for both CLI and GUI display.
SelfTestReport runSelfTestDetailed(const SelfTestOptions &opts);

// Convenience CLI wrapper: returns 0 if every executed check passed, non-zero if any check failed.
int runSelfTest(const SelfTestOptions &opts);

} // namespace tron

#endif /* HPP_SELF_TEST */
