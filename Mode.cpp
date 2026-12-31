#include "Mode.hpp"
#include "TronAddress.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {

std::string trimWhitespace(const std::string &s) {
	size_t start = 0;
	while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
		++start;
	}
	size_t end = s.size();
	while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
		--end;
	}
	return s.substr(start, end - start);
}

void stripUtf8Bom(std::string &s) {
	if (s.size() >= 3 &&
	    static_cast<unsigned char>(s[0]) == 0xEF &&
	    static_cast<unsigned char>(s[1]) == 0xBB &&
	    static_cast<unsigned char>(s[2]) == 0xBF) {
		s.erase(0, 3);
	}
}

void stripInlineComment(std::string &s) {
	const size_t hashPos = s.find('#');
	const size_t slashPos = s.find("//");
	size_t cut = std::string::npos;
	if (hashPos != std::string::npos) cut = hashPos;
	if (slashPos != std::string::npos && (cut == std::string::npos || slashPos < cut)) cut = slashPos;
	if (cut != std::string::npos) {
		s.erase(cut);
	}
}

void encodeRuleChar(char c, bool caseInsensitive, uint8_t &maskOut, uint8_t &targetOut) {
	if (caseInsensitive && std::isalpha(static_cast<unsigned char>(c))) {
		// Note: In Base58, 'I'/'i', 'O'/'o', 'L'/'l' have asymmetric case availability:
		// 'i' exists (not 'I'), 'o' exists (not 'O'), 'L' exists (not 'l').
		// Using 0xDF mask matches ASCII upper/lower pair, and Base58 output never emits I/O/l,
		// so 'i' only matches 'i', 'o' only matches 'o', 'L' only matches 'L', and all other
		// letters match both cases cleanly!
		maskOut = 0xDF;
		targetOut = static_cast<uint8_t>(std::toupper(static_cast<unsigned char>(c)));
	} else {
		maskOut = 0xFF;
		targetOut = static_cast<uint8_t>(c);
	}
}

MatchRule makeRuleFromPrefixSuffix(
	const std::string &prefix,
	const std::string &suffix,
	bool caseInsensitive,
	const std::string &sourceLabel,
	std::vector<std::string> *warningsOut) {
	if (prefix.size() > Mode::MAX_PREFIX_LEN) {
		throw std::runtime_error(sourceLabel + ": prefix length (" + std::to_string(prefix.size()) +
		                         ") exceeds maximum of " + std::to_string(Mode::MAX_PREFIX_LEN));
	}
	if (suffix.size() > Mode::MAX_SUFFIX_LEN) {
		throw std::runtime_error(sourceLabel + ": suffix length (" + std::to_string(suffix.size()) +
		                         ") exceeds maximum of " + std::to_string(Mode::MAX_SUFFIX_LEN));
	}
	if (prefix.empty() && suffix.empty()) {
		throw std::runtime_error(sourceLabel + ": rule must specify at least a prefix or a suffix");
	}

	// Validate prefix characters
	if (!prefix.empty()) {
		if (!caseInsensitive && prefix[0] != 'T') {
			throw std::runtime_error(sourceLabel + ": TRON mainnet address prefix must start with 'T' (got '" + prefix + "')");
		}
		if (caseInsensitive && std::toupper(static_cast<unsigned char>(prefix[0])) != 'T') {
			throw std::runtime_error(sourceLabel + ": TRON mainnet address prefix must start with 'T' (got '" + prefix + "')");
		}
		for (size_t i = 0; i < prefix.size(); ++i) {
			const char c = prefix[i];
			if (!tron::isValidBase58Char(c)) {
				// In case-insensitive mode, allow 'I'/'O'/'l' ONLY if mapped? Better: always reject non-Base58 chars to prevent user confusion!
				throw std::runtime_error(sourceLabel + ": invalid Base58 character '" + std::string(1, c) +
				                         "' in prefix \"" + prefix + "\" (Base58 excludes 0, O, I, l)");
			}
		}
	}

	// Validate suffix characters
	for (size_t i = 0; i < suffix.size(); ++i) {
		const char c = suffix[i];
		if (!tron::isValidBase58Char(c)) {
			throw std::runtime_error(sourceLabel + ": invalid Base58 character '" + std::string(1, c) +
			                         "' in suffix \"" + suffix + "\" (Base58 excludes 0, O, I, l)");
		}
	}

	MatchRule rule;
	rule.prefixCount = static_cast<uint32_t>(prefix.size());
	rule.suffixCount = static_cast<uint32_t>(suffix.size());
	rule.caseInsensitive = caseInsensitive;
	rule.mask.fill(0);
	rule.target.fill(0);

	// Prefix fills slots [0 .. prefixCount - 1]
	for (size_t i = 0; i < prefix.size(); ++i) {
		encodeRuleChar(prefix[i], caseInsensitive, rule.mask[i], rule.target[i]);
	}

	// Suffix fills slots [20 - suffixCount .. 19] (mapped to TRON address[34 - suffixCount .. 33])
	// For example, a 10-char suffix fills slots [10..19] = address[24..33].
	for (size_t i = 0; i < suffix.size(); ++i) {
		const size_t slot = 20 - suffix.size() + i;
		encodeRuleChar(suffix[i], caseInsensitive, rule.mask[slot], rule.target[slot]);
	}

	// Exact prefix range check & pre-SHA256 top-64-bit prefilter bounds
	if (!prefix.empty() && !caseInsensitive) {
		uint64_t lo64 = 0, hi64 = UINT64_MAX;
		if (!tron::computePrefixTop64Bounds(prefix, lo64, hi64)) {
			throw std::runtime_error(
				sourceLabel + ": prefix \"" + prefix + "\" is mathematically unreachable on TRON mainnet "
				"(valid TRON addresses range from T9yD14Nj... to TYsbWxNn...)");
		}
		rule.prefixMinTop64 = lo64;
		rule.prefixMaxTop64 = hi64;
	} else {
		rule.prefixMinTop64 = 0;
		rule.prefixMaxTop64 = UINT64_MAX;
		if (!prefix.empty() && caseInsensitive && warningsOut) {
			// Check if even at least one case variant is reachable (pos 0 must be 'T')
			if (prefix.size() >= 2) {
				char c1 = prefix[1];
				bool anyReachable = false;
				for (char cand : {static_cast<char>(std::toupper(static_cast<unsigned char>(c1))),
				                  static_cast<char>(std::tolower(static_cast<unsigned char>(c1)))}) {
					if (tron::isValidBase58Char(cand)) {
						uint64_t a = 0, b = 0;
						std::string p2 = std::string("T") + cand;
						if (tron::computePrefixTop64Bounds(p2, a, b)) anyReachable = true;
					}
				}
				if (!anyReachable) {
					throw std::runtime_error(
						sourceLabel + ": prefix \"" + prefix + "\" cannot match any TRON mainnet address even case-insensitively");
				}
			}
		}
	}

	// Build description and canonical dedup key
	std::ostringstream desc;
	if (!prefix.empty()) desc << "prefix=" << prefix;
	if (!prefix.empty() && !suffix.empty()) desc << ",";
	if (!suffix.empty()) desc << "suffix=" << suffix;
	if (caseInsensitive) desc << " (ci)";
	rule.description = desc.str();

	std::ostringstream key;
	key << rule.prefixCount << ":" << rule.suffixCount << ":";
	for (size_t i = 0; i < 20; ++i) {
		key << static_cast<int>(rule.mask[i]) << "," << static_cast<int>(rule.target[i]) << ";";
	}
	rule.canonicalKey = key.str();
	return rule;
}

MatchRule parseMatchingEntry(
	const std::string &entry,
	uint32_t defaultPrefixCount,
	uint32_t defaultSuffixCount,
	bool caseInsensitive,
	bool strictAddressChecksum,
	const std::string &sourceLabel,
	std::vector<std::string> *warningsOut) {
	// Format A: Explicit "PREFIX:SUFFIX" syntax (e.g. "T88:888888", ":MrMiHa", "TAAA:")
	const size_t colonPos = entry.find(':');
	if (colonPos != std::string::npos) {
		if (entry.find(':', colonPos + 1) != std::string::npos) {
			throw std::runtime_error(sourceLabel + ": invalid rule syntax (multiple ':'): \"" + entry + "\"");
		}
		const std::string pre = trimWhitespace(entry.substr(0, colonPos));
		const std::string suf = trimWhitespace(entry.substr(colonPos + 1));
		return makeRuleFromPrefixSuffix(pre, suf, caseInsensitive, sourceLabel, warningsOut);
	}

	// Format B: 34-char TRON address or 34-char template
	if (entry.size() == tron::TRON_ADDRESS_LENGTH) {
		const auto val = tron::validateTronAddress(entry);
		if (!val.formatValid) {
			throw std::runtime_error(sourceLabel + ": invalid 34-char TRON address/template \"" + entry + "\": " + val.error);
		}
		if (!val.checksumValid) {
			if (strictAddressChecksum) {
				throw std::runtime_error(
					sourceLabel + ": 34-char TRON address \"" + entry + "\" failed Base58Check checksum (" + val.error + ")");
			}
			if (warningsOut) {
				warningsOut->push_back(
					sourceLabel + ": \"" + entry + "\" 未通过 Base58Check 校验和，已按 34 位靓号模板解析（如需严格地址校验请加 --strict-address）");
			}
		}

		const std::string pre = entry.substr(0, defaultPrefixCount);
		const std::string suf = (defaultSuffixCount > 0) ? entry.substr(tron::TRON_ADDRESS_LENGTH - defaultSuffixCount, defaultSuffixCount) : "";
		return makeRuleFromPrefixSuffix(pre, suf, caseInsensitive, sourceLabel, warningsOut);
	}

	// Format C: Legacy 20-char compact template (10 prefix chars + 10 suffix chars)
	if (entry.size() == 20) {
		const std::string pre = entry.substr(0, defaultPrefixCount);
		const std::string suf = (defaultSuffixCount > 0) ? entry.substr(20 - defaultSuffixCount, defaultSuffixCount) : "";
		return makeRuleFromPrefixSuffix(pre, suf, caseInsensitive, sourceLabel, warningsOut);
	}

	throw std::runtime_error(
		sourceLabel + ": unsupported matching entry \"" + entry + "\" (length=" + std::to_string(entry.size()) +
		"). Expected 34-char TRON address, 20-char prefix10+suffix10 template, or PREFIX:SUFFIX rule.");
}

bool looksLikeDirectMatchingToken(const std::string &input) {
	if (input.find(':') != std::string::npos) {
		// Distinguish Windows drive path (e.g. C:\foo.txt) from PREFIX:SUFFIX rule
		if (input.size() >= 2 && std::isalpha(static_cast<unsigned char>(input[0])) && input[1] == ':' &&
		    (input.size() == 2 || input[2] == '\\' || input[2] == '/')) {
			return false;
		}
		return true;
	}
	if (input.size() == tron::TRON_ADDRESS_LENGTH && input[0] == 'T') {
		return true;
	}
	return false;
}

} // namespace

Mode::Mode() = default;

Mode Mode::matching(
	const std::string &matchingInput,
	uint32_t prefixCount,
	uint32_t suffixCount,
	bool caseInsensitive,
	bool strictAddress) {
	ModeBuildOptions opts;
	opts.matchingInput = matchingInput;
	opts.prefixCount = prefixCount;
	opts.suffixCount = suffixCount;
	opts.prefixCountSpecified = true;
	opts.suffixCountSpecified = true;
	opts.caseInsensitive = caseInsensitive;
	opts.strictAddressChecksum = strictAddress;
	return Mode::build(opts, nullptr);
}

Mode Mode::build(const ModeBuildOptions &opts, std::vector<std::string> *warningsOut) {
	if (opts.prefixCount > MAX_PREFIX_LEN) {
		throw std::runtime_error("prefix-count cannot exceed " + std::to_string(MAX_PREFIX_LEN));
	}
	if (opts.suffixCount > MAX_SUFFIX_LEN) {
		throw std::runtime_error("suffix-count cannot exceed " + std::to_string(MAX_SUFFIX_LEN));
	}

	Mode mode;
	std::set<std::string> seenKeys;

	auto addRule = [&](MatchRule &&rule) {
		if (!seenKeys.insert(rule.canonicalKey).second) {
			++mode.duplicatesRemoved;
			return;
		}
		if (mode.rules.size() >= MAX_RULES) {
			throw std::runtime_error(
				"Matching rule count exceeds maximum limit of " + std::to_string(MAX_RULES) +
				" (prevents GPU constant memory and counter overflow)");
		}
		mode.rules.push_back(std::move(rule));
	};

	// 1. Direct --prefix / --suffix combination (single AND rule)
	if (!opts.directPrefix.empty() || !opts.directSuffix.empty()) {
		addRule(makeRuleFromPrefixSuffix(
			opts.directPrefix, opts.directSuffix, opts.caseInsensitive, "--prefix/--suffix", warningsOut));
	}

	// 2. Repeatable --rule PREFIX:SUFFIX entries (multi-rule OR)
	for (size_t i = 0; i < opts.directRules.size(); ++i) {
		const std::string t = trimWhitespace(opts.directRules[i]);
		if (t.empty()) {
			throw std::runtime_error("--rule #" + std::to_string(i + 1) + " is empty");
		}
		addRule(parseMatchingEntry(
			t, opts.prefixCount, opts.suffixCount, opts.caseInsensitive, opts.strictAddressChecksum,
			"--rule #" + std::to_string(i + 1), warningsOut));
	}

	// 3. Legacy --matching (single 34-char TRON address, PREFIX:SUFFIX, or rule file)
	if (!opts.matchingInput.empty()) {
		if (opts.prefixCount == 0 && opts.suffixCount == 0 && opts.matchingInput.find(':') == std::string::npos) {
			// Still allow if file contains PREFIX:SUFFIX lines; otherwise individual 34/20-char lines will reject cleanly.
		}

		// Check if matchingInput is an existing file first; if not, check if it's a direct token.
		std::ifstream file(opts.matchingInput, std::ios::binary);
		if (file.is_open()) {
			std::string line;
			size_t lineNo = 0;
			while (std::getline(file, line)) {
				++lineNo;
				if (lineNo == 1) {
					stripUtf8Bom(line);
				}
				// Handle CRLF cleanly on Linux/macOS/Windows
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				stripInlineComment(line);
				const std::string cleaned = trimWhitespace(line);
				if (cleaned.empty()) {
					continue;
				}
				addRule(parseMatchingEntry(
					cleaned,
					opts.prefixCount,
					opts.suffixCount,
					opts.caseInsensitive,
					opts.strictAddressChecksum,
					opts.matchingInput + ":" + std::to_string(lineNo),
					warningsOut));
			}
		} else if (looksLikeDirectMatchingToken(opts.matchingInput)) {
			addRule(parseMatchingEntry(
				opts.matchingInput,
				opts.prefixCount,
				opts.suffixCount,
				opts.caseInsensitive,
				opts.strictAddressChecksum,
				"--matching",
				warningsOut));
		} else {
			throw std::runtime_error(
				"Failed to open matching file '" + opts.matchingInput +
				"' (and it is not a valid 34-char TRON address or PREFIX:SUFFIX rule)");
		}
	}

	if (mode.rules.empty()) {
		throw std::runtime_error("No valid matching rules loaded. Provide --matching, --prefix, --suffix, or --rule.");
	}

	// Populate legacy flat arrays & aggregate metadata
	mode.matchingCount = static_cast<cl_uint>(mode.rules.size());
	mode.prefixCount = opts.prefixCount;
	mode.suffixCount = opts.suffixCount;
	mode.data1.reserve(mode.rules.size() * 20);
	mode.data2.reserve(mode.rules.size() * 20);

	bool allHavePrefixTop64 = true;
	uint32_t minSuffix = 2;

	for (const auto &r : mode.rules) {
		for (size_t i = 0; i < 20; ++i) {
			mode.data1.push_back(r.mask[i]);
			mode.data2.push_back(r.target[i]);
		}
		// Pre-SHA256 prefix range filter is valid and effective when every rule has prefixCount >= 2 and exact bounds
		if (r.prefixCount < 2 || r.caseInsensitive ||
		    (r.prefixMinTop64 == 0 && r.prefixMaxTop64 == UINT64_MAX)) {
			allHavePrefixTop64 = false;
		}
		if (r.suffixCount < minSuffix) {
			minSuffix = r.suffixCount;
		}
	}

	mode.enablePrefixTop64Prefilter = allHavePrefixTop64;
	mode.suffixPrefilterDepth = minSuffix; // 0, 1, or 2
	return mode;
}

bool Mode::matchesAddress(const std::string &tronAddress, uint32_t *matchedRuleIdx) const noexcept {
	if (tronAddress.size() != tron::TRON_ADDRESS_LENGTH) {
		return false;
	}

	for (uint32_t r = 0; r < rules.size(); ++r) {
		const auto &rule = rules[r];
		bool ok = true;

		// Prefix match: positions [0 .. rule.prefixCount - 1]
		for (uint32_t i = 0; i < rule.prefixCount; ++i) {
			const uint8_t ch = static_cast<uint8_t>(tronAddress[i]);
			if (rule.mask[i] == 0 || (ch & rule.mask[i]) != rule.target[i]) {
				ok = false;
				break;
			}
		}

		// Suffix match: positions [34 - rule.suffixCount .. 33], covering up to all 10 chars (slots 10..19)
		if (ok) {
			for (uint32_t k = 0; k < rule.suffixCount; ++k) {
				const size_t slot = 19 - k;
				const size_t addrPos = 33 - k;
				const uint8_t ch = static_cast<uint8_t>(tronAddress[addrPos]);
				if (rule.mask[slot] == 0 || (ch & rule.mask[slot]) != rule.target[slot]) {
					ok = false;
					break;
				}
			}
		}

		if (ok) {
			if (matchedRuleIdx != nullptr) {
				*matchedRuleIdx = r;
			}
			return true;
		}
	}
	return false;
}

bool Mode::passesPrefixTop64Prefilter(uint64_t top64) const noexcept {
	if (!enablePrefixTop64Prefilter) {
		return true;
	}
	for (const auto &r : rules) {
		if (top64 >= r.prefixMinTop64 && top64 <= r.prefixMaxTop64) {
			return true;
		}
	}
	return false;
}

bool Mode::passesSuffixModPrefilter(uint32_t rem3364) const noexcept {
	if (suffixPrefilterDepth == 0) {
		return true;
	}
	const uint8_t c0 = static_cast<uint8_t>(tron::BASE58_ALPHABET[rem3364 % 58U]);
	const uint8_t c1 = static_cast<uint8_t>(tron::BASE58_ALPHABET[rem3364 / 58U]);
	for (const auto &r : rules) {
		if ((c0 & r.mask[19]) == r.target[19]) {
			if (suffixPrefilterDepth < 2 || (c1 & r.mask[18]) == r.target[18]) {
				return true;
			}
		}
	}
	return false;
}

std::vector<tron_rule_gpu> Mode::toGpuRules() const {
	std::vector<tron_rule_gpu> gpu;
	gpu.reserve(rules.size());
	for (const auto &r : rules) {
		tron_rule_gpu g{};
		for (size_t i = 0; i < 20; ++i) {
			g.mask[i] = r.mask[i];
			g.target[i] = r.target[i];
		}
		g.prefixCount = r.prefixCount;
		g.suffixCount = r.suffixCount;
		g.prefixMinTop64 = r.prefixMinTop64;
		g.prefixMaxTop64 = r.prefixMaxTop64;
		gpu.push_back(g);
	}
	return gpu;
}
