#ifndef HPP_MODE
#define HPP_MODE

#include "types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct MatchRule {
	std::array<uint8_t, 20> mask{};   // [0..9] prefix, [10..19] suffix (address[24..33])
	std::array<uint8_t, 20> target{}; // [0..9] prefix, [10..19] suffix
	uint32_t prefixCount = 0;         // 0..10
	uint32_t suffixCount = 0;         // 0..10
	uint64_t prefixMinTop64 = 0;
	uint64_t prefixMaxTop64 = UINT64_MAX;
	bool caseInsensitive = false;
	std::string description;
	std::string canonicalKey; // Used for deduplication
};

struct ModeBuildOptions {
	std::string matchingInput;             // Legacy --matching <34-char addr | 20-char template | file>
	std::string directPrefix;              // Optional --prefix <Base58>
	std::string directSuffix;              // Optional --suffix <Base58>
	std::vector<std::string> directRules;  // Optional repeatable --rule <PREFIX:SUFFIX>
	uint32_t prefixCount = 0;              // Default 0 (applies to --matching)
	uint32_t suffixCount = 6;              // Default 6 (applies to --matching)
	bool prefixCountSpecified = false;
	bool suffixCountSpecified = false;
	bool caseInsensitive = false;
	bool strictAddressChecksum = false;    // Reject 34-char --matching entries whose Base58Check checksum fails
};

class Mode {
public:
	static constexpr uint32_t MAX_RULES = TRON_MAX_MATCHING_RULES;
	static constexpr uint32_t MAX_PREFIX_LEN = 10;
	static constexpr uint32_t MAX_SUFFIX_LEN = 10;

	Mode();

	// Backward-compatible helper (matches original signature with improved validation & limits)
	static Mode matching(const std::string &matchingInput, uint32_t prefixCount = 0, uint32_t suffixCount = 6, bool caseInsensitive = false, bool strictAddress = false);

	// Full modern rule builder supporting --matching, --prefix, --suffix, repeatable --rule, and files.
	// Throws std::runtime_error on invalid input, invalid Base58 chars, impossible TRON prefixes,
	// checksum violations (when strict), or rule counts exceeding MAX_RULES.
	static Mode build(const ModeBuildOptions &opts, std::vector<std::string> *warningsOut = nullptr);

	// Canonical host-side matcher:
	//   - Within a rule: prefix AND suffix must BOTH match in full.
	//   - Across multiple rules: OR (first matching rule wins and sets matchedRuleIdx).
	bool matchesAddress(const std::string &tronAddress, uint32_t *matchedRuleIdx = nullptr) const noexcept;

	// Fast prefix top-64-bit check (returns false only if mathematically impossible for ANY rule to match)
	bool passesPrefixTop64Prefilter(uint64_t top64) const noexcept;

	// Fast suffix mod-3364 / mod-58 check (returns false only if mathematically impossible for ANY rule to match)
	bool passesSuffixModPrefilter(uint32_t rem3364) const noexcept;

	// Exports flat GPU rule descriptors for OpenCL constant memory
	std::vector<tron_rule_gpu> toGpuRules() const;

	bool empty() const noexcept { return rules.empty(); }
	uint32_t ruleCount() const noexcept { return static_cast<uint32_t>(rules.size()); }

	std::vector<MatchRule> rules;

	// Legacy fields preserved for inspectability / compatibility
	std::vector<cl_uchar> data1;
	std::vector<cl_uchar> data2;
	cl_uint matchingCount = 0;
	cl_uint prefixCount = 0;
	cl_uint suffixCount = 0;

	// Global fast-prefilter capabilities (guaranteed zero false negatives across all rules)
	bool enablePrefixTop64Prefilter = false;
	uint32_t suffixPrefilterDepth = 0; // 0 = disabled, 1 = last 1 char (mod 58), 2 = last 2 chars (mod 3364)
	size_t duplicatesRemoved = 0;
};

#endif /* HPP_MODE */
