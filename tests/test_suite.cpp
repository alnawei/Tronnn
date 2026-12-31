#include "ArgParser.hpp"
#include "CpuSearcher.hpp"
#include "CryptoSecure.hpp"
#include "KeyWorkflow.hpp"
#include "Mode.hpp"
#include "Secp256k1.hpp"
#include "SelfTest.hpp"
#include "SpeedSample.hpp"
#include "TronAddress.hpp"

#ifndef TRON_NO_OPENCL
#include "CLMemory.hpp"
#include "Dispatcher.hpp"
#include "OpenCLUtils.hpp"
#include "kernel_profanity.hpp"
#endif

#ifdef TRON_HAVE_LIBSECP256K1
#include <secp256k1.h>
#endif

#ifdef TRON_HAVE_OPENSSL
#include <openssl/evp.h>
#endif

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

int g_pass = 0;
int g_fail = 0;
int g_skip = 0;

void expect(const std::string &name, bool cond, const std::string &detail = "") {
	if (cond) {
		++g_pass;
		std::cout << "  [PASS] " << name << "\n";
	} else {
		++g_fail;
		std::cout << "  [FAIL] " << name;
		if (!detail.empty()) std::cout << " :: " << detail;
		std::cout << "\n";
	}
}

void skipTest(const std::string &name, const std::string &reason) {
	++g_skip;
	std::cout << "  [SKIP] " << name << " (" << reason << ")\n";
}

constexpr uint32_t B58_W3364_TEST[25] = {
	1064U, 924U, 1068U, 1016U, 3184U, 2588U, 2336U, 3268U, 1156U,
	3040U, 2640U, 168U, 500U, 1408U, 2108U, 1388U, 1648U, 900U,
	516U, 1776U, 480U, 948U, 1620U, 256U, 1U
};

uint32_t hostMod3364(const uint8_t b[25]) {
	uint32_t sum = 0;
	for (int i = 0; i < 25; ++i) sum += static_cast<uint32_t>(b[i]) * B58_W3364_TEST[i];
	return sum % 3364U;
}

void testCryptography() {
	std::cout << "\n--- 1. 密码学核心与第三方库独立交叉验证 ---\n";

	// Keccak-256 vectors (must NOT equal NIST SHA3-256!)
	const auto k0 = tron::keccak256(nullptr, 0);
	expect("Keccak-256(\"\") == c5d24601...",
	       tron::bytesToHexLower(k0.data(), 32) == "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470");
	const std::string sAbc = "abc";
	const auto kAbc = tron::keccak256(reinterpret_cast<const uint8_t *>(sAbc.data()), sAbc.size());
	expect("Keccak-256(\"abc\") == 4e03657a...",
	       tron::bytesToHexLower(kAbc.data(), 32) == "4e03657aea45a94fc7d47ba826c8d667c0d1e6e33a64a036ec44f58fa12d6c45");

	// Multi-block Keccak-256 (> 136 bytes)
	std::vector<uint8_t> longMsg(200, 0x41); // 200 * 'A'
	const auto kLong = tron::keccak256(longMsg.data(), longMsg.size());
	expect("Keccak-256(200*'A') non-zero deterministic", !tron::Uint256::fromBeBytes(kLong).isZero());

	// SHA-256 cross-verified against OpenSSL EVP_sha256
#ifdef TRON_HAVE_OPENSSL
	{
		bool allShaMatch = true;
		const size_t lengths[] = {0, 1, 20, 21, 32, 55, 56, 63, 64, 65, 128, 257};
		for (size_t len : lengths) {
			std::vector<uint8_t> buf(len);
			if (len > 0) tron::osRandomBytes(buf.data(), len);
			const auto ours = tron::sha256(buf.data(), len);

			unsigned char ossl[32];
			unsigned int outLen = 0;
			EVP_Digest(buf.data(), len, ossl, &outLen, EVP_sha256(), nullptr);
			if (outLen != 32 || std::memcmp(ours.data(), ossl, 32) != 0) {
				allShaMatch = false;
				break;
			}
		}
		expect("SHA-256 cross-verified against OpenSSL 3 EVP_sha256 (12 lengths incl. 21/32/55/56/64)", allShaMatch);
	}
#else
	skipTest("OpenSSL SHA-256 cross-verification", "OpenSSL not linked");
#endif

	// secp256k1 cross-verified against Bitcoin Core libsecp256k1!
#ifdef TRON_HAVE_LIBSECP256K1
	{
		secp256k1_context *sctx = secp256k1_context_create(SECP256K1_CONTEXT_SIGN | SECP256K1_CONTEXT_VERIFY);
		bool allPubMatch = true;
		bool allTweakMatch = true;

		std::vector<tron::Uint256> testKeys;
		testKeys.push_back(tron::Uint256::fromU64(1));
		testKeys.push_back(tron::Uint256::fromU64(2));
		testKeys.push_back(tron::Uint256::fromU64(3));
		tron::Uint256 nMinus1 = tron::SECP256K1_N;
		nMinus1.d[0] -= 1;
		testKeys.push_back(nMinus1);
		tron::Uint256 nMinus2 = tron::SECP256K1_N;
		nMinus2.d[0] -= 2;
		testKeys.push_back(nMinus2);

		for (int i = 0; i < 64; ++i) {
			auto sk = tron::generatePrivateKey();
			testKeys.push_back(tron::Uint256::fromBeBytes(sk.bytes));
		}

		for (const auto &k : testKeys) {
			const auto kBytes = k.toBeBytes();
			secp256k1_pubkey refPub{};
			if (!secp256k1_ec_pubkey_create(sctx, &refPub, kBytes.data())) {
				allPubMatch = false;
				break;
			}
			unsigned char ser65[65];
			size_t serLen = 65;
			secp256k1_ec_pubkey_serialize(sctx, ser65, &serLen, &refPub, SECP256K1_EC_UNCOMPRESSED);

			const auto ourPub = tron::derivePublicKey(k);
			if (!ourPub) {
				allPubMatch = false;
				break;
			}
			const auto our64 = ourPub->toUncompressed64();
			if (serLen != 65 || ser65[0] != 0x04 || std::memcmp(ser65 + 1, our64.data(), 64) != 0) {
				allPubMatch = false;
				break;
			}

			// Also test compressed pubkey parsing roundtrip
			unsigned char comp33[33];
			size_t compLen = 33;
			secp256k1_ec_pubkey_serialize(sctx, comp33, &compLen, &refPub, SECP256K1_EC_COMPRESSED);
			const auto decomp = tron::parsePublicKeyHex(tron::bytesToHexLower(comp33, 33));
			if (!decomp || *decomp != *ourPub) {
				allPubMatch = false;
				break;
			}

			// Also verify P0 + offset * G == (k0 + offset) * G via libsecp256k1 tweak!
			const auto offsetKey = tron::generatePrivateKey();
			const auto offsetU = tron::Uint256::fromBeBytes(offsetKey.bytes);
			secp256k1_pubkey tweakedPub = refPub;
			if (secp256k1_ec_pubkey_tweak_add(sctx, &tweakedPub, offsetKey.bytes.data()) == 1) {
				unsigned char tw65[65];
				size_t twLen = 65;
				secp256k1_ec_pubkey_serialize(sctx, tw65, &twLen, &tweakedPub, SECP256K1_EC_UNCOMPRESSED);
				const auto ourTweaked = tron::deriveOffsetPublicKey(*ourPub, offsetU);
				if (!ourTweaked || std::memcmp(tw65 + 1, ourTweaked->toUncompressed64().data(), 64) != 0) {
					allTweakMatch = false;
					break;
				}
			}
		}
		secp256k1_context_destroy(sctx);
		expect("secp256k1 derivePublicKey & compressed decompression cross-verified against Bitcoin Core libsecp256k1 (69 keys)", allPubMatch);
		expect("secp256k1 P0 + offset*G cross-verified against libsecp256k1 pubkey_tweak_add (69 pairs)", allTweakMatch);
	}
#else
	skipTest("libsecp256k1 cross-verification", "libsecp256k1 not linked");
#endif

	// TRON known address & Base58Check validation tests
	const auto addrK1 = tron::privateKeyToTronAddress(tron::Uint256::fromU64(1));
	expect("TRON address for private key 1 == TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC",
	       addrK1.has_value() && *addrK1 == "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC");

	const auto vGood = tron::validateTronAddress("TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D");
	expect("validateTronAddress accepts valid real TRON address", vGood.formatValid && vGood.checksumValid);

	const auto vBadChk = tron::validateTronAddress("TUvvo588wF97jjiBb1Hsqao2ZfhdMrMiHa");
	expect("validateTronAddress detects checksum mismatch on edited template", vBadChk.formatValid && !vBadChk.checksumValid);

	const auto vBadChar = tron::validateTronAddress("TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao0O");
	expect("validateTronAddress rejects non-Base58 characters (0, O)", !vBadChar.formatValid && !vBadChar.checksumValid);

	const auto vBadLen = tron::validateTronAddress("TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8");
	expect("validateTronAddress rejects 33-char address", !vBadLen.formatValid);

	// Scalar / curve-order boundaries & CSPRNG statistical sanity
	expect("isValidPrivateKey(0) == false", !tron::isValidPrivateKey(tron::Uint256::fromU64(0)));
	expect("isValidPrivateKey(N) == false", !tron::isValidPrivateKey(tron::SECP256K1_N));
	tron::Uint256 nPlus1 = tron::SECP256K1_N;
	nPlus1.d[0] += 1;
	expect("isValidPrivateKey(N+1) == false", !tron::isValidPrivateKey(nPlus1));
	tron::Uint256 allFF = {{UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX}};
	expect("isValidPrivateKey(2^256 - 1) == false", !tron::isValidPrivateKey(allFF));

	// OS CSPRNG distribution sanity (512 keys = 131072 bits; expected ~50% ones within 5 sigma)
	std::set<std::string> uniqKeys;
	size_t ones = 0;
	bool allInRange = true;
	constexpr size_t N_RNG = 512;
	for (size_t i = 0; i < N_RNG; ++i) {
		auto sk = tron::generatePrivateKey();
		if (!tron::isValidPrivateKeyBytes(sk.bytes)) allInRange = false;
		uniqKeys.insert(tron::bytesToHexLower(sk.bytes.data(), 32));
		for (uint8_t b : sk.bytes) {
			for (int bit = 0; bit < 8; ++bit) {
				ones += (b >> bit) & 1U;
			}
		}
	}
	const double totalBits = static_cast<double>(N_RNG * 256);
	const double ratio = static_cast<double>(ones) / totalBits;
	expect("OS CSPRNG generates 512 unique valid keys with balanced bit ratio (~0.5)",
	       allInRange && uniqKeys.size() == N_RNG && std::fabs(ratio - 0.5) < 0.02,
	       "ones ratio=" + std::to_string(ratio));

	// Multi-device offset slot separation (devices 0..7 never collide even at max round)
	bool slotsDisjoint = true;
	for (uint32_t d = 0; d < 8; ++d) {
		auto s0 = tron::generateDeviceOffsetSeed(d);
		auto s1 = tron::generateDeviceOffsetSeed(d + 1);
		bool ov = false;
		const auto lastOfD = tron::computeOffsetScalar(s0, (1ULL << 60), UINT32_MAX, &ov);
		const auto firstOfNext = tron::computeOffsetScalar(s1, 0ULL, 0U, &ov);
		if (ov || !(lastOfD < firstOfNext) || !(lastOfD < tron::SECP256K1_N)) {
			slotsDisjoint = false;
			break;
		}
	}
	expect("Multi-device offset partitioning keeps devices disjoint and < N with zero 256-bit overflow", slotsDisjoint);
}

void testMatchingAndPrefilters() {
	std::cout << "\n--- 2. TRON 匹配规则、边界与无损预过滤测试 ---\n";

	const std::string addr = "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC";

	// Exhaustive suffix lengths 1..10 & prefix lengths 1..10
	bool allSuffixOk = true;
	for (size_t slen = 1; slen <= 10; ++slen) {
		ModeBuildOptions mo;
		mo.directSuffix = addr.substr(34 - slen, slen);
		const Mode m = Mode::build(mo);
		if (!m.matchesAddress(addr)) {
			allSuffixOk = false;
			break;
		}
		// Flip EVERY position inside the suffix window individually -> must reject!
		for (size_t pos = 34 - slen; pos < 34; ++pos) {
			std::string bad = addr;
			bad[pos] = (bad[pos] == 'A') ? 'B' : 'A';
			if (m.matchesAddress(bad)) {
				allSuffixOk = false;
				break;
			}
		}
	}
	expect("All suffix lengths 1..10 (incl. 1,5,6,9,10) match exact & reject every single-char flip", allSuffixOk);

	bool allPrefixOk = true;
	for (size_t plen = 1; plen <= 10; ++plen) {
		ModeBuildOptions mo;
		mo.directPrefix = addr.substr(0, plen);
		const Mode m = Mode::build(mo);
		if (!m.matchesAddress(addr)) {
			allPrefixOk = false;
			break;
		}
		for (size_t pos = 0; pos < plen; ++pos) {
			std::string bad = addr;
			bad[pos] = (bad[pos] == 'A') ? 'B' : 'A';
			if (m.matchesAddress(bad)) {
				allPrefixOk = false;
				break;
			}
		}
	}
	expect("All prefix lengths 1..10 match exact & reject every single-char flip", allPrefixOk);

	// File parsing: CRLF, LF, UTF-8 BOM, blank lines, comments, duplicates, 20-char & 34-char & PREFIX:SUFFIX
	const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "tron_test_rules";
	std::filesystem::create_directories(tmpDir);
	const std::filesystem::path ruleFile = tmpDir / "rules_crlf.txt";
	{
		std::ofstream out(ruleFile, std::ios::binary);
		out << "\xEF\xBB\xBF# Comment line with UTF-8 BOM\r\n"
		    << "\r\n"
		    << "   // Another comment\r\n"
		    << "TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D # inline comment\r\n"
		    << "TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D\n" // duplicate!
		    << "TMVQ:XuHK2HC\r\n"
		    << "TMVQGm1qAQYrLXuHK2HC\r\n"; // 20-char legacy format
	}
	{
		ModeBuildOptions mo;
		mo.matchingInput = ruleFile.string();
		mo.prefixCount = 2;
		mo.suffixCount = 6;
		const Mode m = Mode::build(mo);
		expect("CRLF + BOM + blank lines + comments + dedup parses cleanly (3 unique rules, 1 dup removed)",
		       m.ruleCount() == 3 && m.duplicatesRemoved == 1,
		       "rules=" + std::to_string(m.ruleCount()) + ", dups=" + std::to_string(m.duplicatesRemoved));
		uint32_t idx = 99;
		expect("Multi-rule OR matches rule #0 (real addr)", m.matchesAddress("TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D", &idx) && idx == 0);
		expect("Multi-rule OR matches rule #1 (PREFIX:SUFFIX)", m.matchesAddress(addr, &idx) && idx == 1);
	}

	// Strict address checksum rejection vs warning mode
	{
		ModeBuildOptions mo;
		mo.matchingInput = "TUvvo588wF97jjiBb1Hsqao2ZfhdMrMiHa";
		mo.strictAddressChecksum = true;
		bool threw = false;
		try {
			(void)Mode::build(mo);
		} catch (...) {
			threw = true;
		}
		expect("--strict-address rejects 34-char input with invalid Base58Check checksum", threw);

		mo.strictAddressChecksum = false;
		std::vector<std::string> warns;
		const Mode mWarn = Mode::build(mo, &warns);
		expect("Default template mode accepts valid-Base58 34-char template with warning",
		       mWarn.ruleCount() == 1 && !warns.empty());
	}

	// Rule limit overflow test (> 256 rules must throw instead of wrapping cl_uchar!)
	{
		const std::filesystem::path manyFile = tmpDir / "many_rules.txt";
		std::ofstream out(manyFile, std::ios::binary);
		const std::string alph = tron::BASE58_ALPHABET;
		for (size_t i = 0; i < 270; ++i) {
			out << ":" << alph[i / 58] << alph[i % 58] << "88\n";
		}
		out.close();

		ModeBuildOptions mo;
		mo.matchingInput = manyFile.string();
		bool rejectedOverflow = false;
		try {
			(void)Mode::build(mo);
		} catch (const std::exception &) {
			rejectedOverflow = true;
		}
		expect("Rule count > 256 (270 rules) rejected cleanly (prevents cl_uchar wraparound)", rejectedOverflow);
	}

	// Lossless prefilter verification on 300 random generated TRON addresses
	{
		bool zeroFalseNegatives = true;
		for (int i = 0; i < 300; ++i) {
			auto sk = tron::generatePrivateKey();
			auto pub = *tron::derivePublicKey(sk);
			auto h20 = tron::publicKeyToHash20(pub);
			uint8_t tron25[25];
			tron25[0] = 0x41;
			std::memcpy(tron25 + 1, h20.data(), 20);
			auto chk = tron::doubleSha256(tron25, 21);
			std::memcpy(tron25 + 21, chk.data(), 4);
			std::string a = tron::base58Encode(tron25, 25);

			uint64_t top64 = (0x41ULL << 56) |
				(uint64_t(h20[0]) << 48) | (uint64_t(h20[1]) << 40) | (uint64_t(h20[2]) << 32) |
				(uint64_t(h20[3]) << 24) | (uint64_t(h20[4]) << 16) | (uint64_t(h20[5]) << 8) | uint64_t(h20[6]);
			uint32_t rem3364 = hostMod3364(tron25);

			// Build exact 4-char prefix + 4-char suffix rule from `a`
			ModeBuildOptions mo;
			mo.directPrefix = a.substr(0, 4);
			mo.directSuffix = a.substr(30, 4);
			Mode m = Mode::build(mo);
			if (!m.enablePrefixTop64Prefilter || m.suffixPrefilterDepth != 2 ||
			    !m.passesPrefixTop64Prefilter(top64) || !m.passesSuffixModPrefilter(rem3364) ||
			    !m.matchesAddress(a)) {
				zeroFalseNegatives = false;
				break;
			}
		}
		expect("Prefix top64 & Suffix mod-3364 fast prefilters have 0 false negatives across 300 random TRON addresses", zeroFalseNegatives);
	}

	std::filesystem::remove_all(tmpDir);
}

void testArgParserAndSecurity() {
	std::cout << "\n--- 3. ArgParser 严格校验与私钥存储安全测试 ---\n";

	// Strict ArgParser checks
	{
		size_t v = 0;
		const char *argvNeg[] = {"prog", "--work", "-5"};
		ArgParser p1(3, const_cast<char **>(argvNeg));
		p1.addSwitch('w', "work", v);
		expect("ArgParser rejects negative value for unsigned option", !p1.parse());

		const char *argvGarbage[] = {"prog", "--work", "64abc"};
		ArgParser p2(3, const_cast<char **>(argvGarbage));
		p2.addSwitch('w', "work", v);
		expect("ArgParser rejects trailing non-numeric garbage", !p2.parse());

		const char *argvDup[] = {"prog", "--work", "64", "-w", "128"};
		ArgParser p3(5, const_cast<char **>(argvDup));
		p3.addSwitch('w', "work", v);
		expect("ArgParser rejects duplicate non-repeatable option", !p3.parse());

		const char *argvMissing[] = {"prog", "--work"};
		ArgParser p4(2, const_cast<char **>(argvMissing));
		p4.addSwitch('w', "work", v);
		expect("ArgParser rejects missing value", !p4.parse());

		const char *argvEq[] = {"prog", "--work=128"};
		ArgParser p5(2, const_cast<char **>(argvEq));
		p5.addSwitch('w', "work", v);
		expect("ArgParser accepts --flag=value syntax", p5.parse() && v == 128 && p5.wasProvided("work"));
	}

	// SpeedSample zero-delta safety (never returns inf/nan!)
	{
		SpeedSample sp(10);
		sp.sample(1000.0);
		sp.sample(1000.0);
		const double r = sp.getSpeed();
		expect("SpeedSample never produces NaN or Inf on instant consecutive samples", std::isfinite(r));
	}

	// Secure memory wiping & exclusive 0600 file creation
	{
		uint8_t buf[32];
		tron::osRandomBytes(buf, sizeof(buf));
		tron::secureZero(buf, sizeof(buf));
		bool allZero = true;
		for (uint8_t b : buf) if (b != 0) allZero = false;
		expect("secureZero reliably zeroes buffer", allZero);

		const std::filesystem::path secDir = std::filesystem::temp_directory_path() / "tron_test_sec";
		std::filesystem::create_directories(secDir);
		const std::filesystem::path keyPath = secDir / "secret_key.json";
		std::filesystem::remove(keyPath);

		tron::writeSensitiveFileExclusive(keyPath.string(), "{\"private_key_hex\":\"test\"}\n");
		bool refusedOverwrite = false;
		try {
			tron::writeSensitiveFileExclusive(keyPath.string(), "overwrite");
		} catch (const std::exception &) {
			refusedOverwrite = true;
		}
		expect("writeSensitiveFileExclusive refuses to overwrite existing key file", refusedOverwrite);

#ifndef _WIN32
		struct stat st{};
		const bool statOk = (::stat(keyPath.c_str(), &st) == 0);
		expect("writeSensitiveFileExclusive enforces 0600 permissions on POSIX",
		       statOk && ((st.st_mode & 0777) == 0600));
#endif

		// loadPublicKeyFile MUST refuse loading a private key JSON file!
		bool refusedPrivAsPub = false;
		try {
			const std::filesystem::path fakeKeyJson = secDir / "base_key_trap.json";
			std::ofstream out(fakeKeyJson);
			out << "{\"public_key\":\"" << tron::SECP256K1_G.toHexUncompressed()
			    << "\",\"private_key_hex\":\"0000000000000000000000000000000000000000000000000000000000000001\"}\n";
			out.close();
			(void)tron::loadPublicKeyFile(fakeKeyJson.string());
		} catch (const std::exception &) {
			refusedPrivAsPub = true;
		}
		expect("loadPublicKeyFile refuses to load a file containing private_key_hex", refusedPrivAsPub);

		std::filesystem::remove_all(secDir);
	}
}

void testOpenCLPlantedAndMultiDevice() {
	std::cout << "\n--- 4. OpenCL 植入精确匹配 (含 10 位后缀/前缀/组合)、缓存回退与多设备测试 ---\n";
#ifdef TRON_NO_OPENCL
	skipTest("OpenCL tests", "Built with TRON_NO_OPENCL");
#else
	std::vector<ocl::DeviceInfo> devs = ocl::enumerateDevices(CL_DEVICE_TYPE_ALL);
	if (devs.empty()) {
		skipTest("OpenCL planted & multi-device tests", "No OpenCL devices available");
		return;
	}

	const auto &dev = devs[0];

	// Planted exact target test:
	// Choose base private key k0, base public key P0 = k0*G, deterministic test seed S,
	// work-item id = 37, round = 2 -> compute exact expected TRON address on CPU!
	// Then test OpenCL kernel with:
	//   (a) 10-char suffix rule (EXACTLY exercises the fixed i=10 boundary!)
	//   (b) 10-char prefix rule
	//   (c) 10-char prefix + 10-char suffix combined rule
	//   (d) 10-char suffix with ONLY the 10th suffix char flipped (MUST NOT MATCH — proves 10th char is truly checked!)
	const tron::SecretKey32 sk0 = tron::generatePrivateKey();
	const tron::SecpPoint p0 = *tron::derivePublicKey(sk0);
	const std::array<uint64_t, 4> testSeed{{0x123456789ABCDEF0ULL, 0ULL, 0ULL, 0ULL}};
	const uint32_t plantedId = 37U;
	const uint64_t plantedRound = 2ULL;

	std::array<uint64_t, 4> devSeed = testSeed;
	devSeed[3] = static_cast<uint64_t>(dev.index) << tron::OFFSET_ID_BITS;
	const tron::Uint256 expectedOffset = tron::computeOffsetScalar(devSeed, plantedRound, plantedId);
	const tron::SecpPoint expectedPub = *tron::deriveOffsetPublicKey(p0, expectedOffset);
	const std::string expectedAddr = tron::publicKeyToTronAddress(expectedPub);

	auto runPlanted = [&](const Mode &mode, bool expectHit) -> bool {
		DeviceTuning tuning;
		tuning.worksizeLocal = 0;
		tuning.inverseSize = 64;
		tuning.inverseMultiple = 4; // 256 work-items (>= plantedId 37) -> super fast!

		DispatchConfig cfg;
		cfg.mode = mode;
		cfg.unsafeDirectKeyMode = false;
		cfg.basePublicKey = p0;
		cfg.basePublicKeyHex = p0.toHexUncompressed();
		cfg.quitCount = 1;
		cfg.durationSeconds = expectHit ? 15.0 : 0.4;
		cfg.useCache = false;
		cfg.quiet = true;
		cfg.selfTestSeedOverride = testSeed;

		Dispatcher disp({dev}, {tuning}, cfg);
		const auto res = disp.run();
		if (!res.errors.empty() || res.verificationFailures != 0) {
			return false;
		}
		if (!expectHit) {
			return res.hits.empty();
		}
		if (res.hits.size() != 1) return false;
		const auto &hit = res.hits[0];
		if (hit.address != expectedAddr || hit.offsetHex != expectedOffset.toHexLower()) {
			return false;
		}
		// Full offline recovery check: k = (k0 + offset) mod n -> address
		tron::SecretKey32 finalKey;
		const auto offU = tron::Uint256::fromHex(hit.offsetHex, true);
		if (!offU || !tron::combinePrivateKeyAndOffset(sk0, *offU, finalKey)) return false;
		const auto recAddr = tron::privateKeyToTronAddress(finalKey);
		return recAddr.has_value() && *recAddr == expectedAddr;
	};

	// (a) 10-char suffix planted test
	{
		ModeBuildOptions mo;
		mo.directSuffix = expectedAddr.substr(24, 10);
		expect("OpenCL planted 10-char suffix hits exact offset & passes offline key recovery",
		       runPlanted(Mode::build(mo), true));
	}

	// (b) 10-char prefix planted test
	{
		ModeBuildOptions mo;
		mo.directPrefix = expectedAddr.substr(0, 10);
		expect("OpenCL planted 10-char prefix (with top64 prefilter) hits exact offset",
		       runPlanted(Mode::build(mo), true));
	}

	// (c) 10-char prefix + 10-char suffix combined planted test
	{
		ModeBuildOptions mo;
		mo.directPrefix = expectedAddr.substr(0, 10);
		mo.directSuffix = expectedAddr.substr(24, 10);
		expect("OpenCL planted 10-prefix + 10-suffix combined rule hits exact offset",
		       runPlanted(Mode::build(mo), true));
	}

	// (d) 10-char suffix negative boundary test: flip ONLY index 24 (the 10th char from right!)
	//     Old buggy kernel (`i > 10`) would have FALSELY matched this because it only checked 9 chars!
	{
		std::string mutatedSuf10 = expectedAddr.substr(24, 10);
		mutatedSuf10[0] = (mutatedSuf10[0] == 'A') ? 'B' : 'A';
		ModeBuildOptions mo;
		mo.directSuffix = mutatedSuf10;
		expect("OpenCL 10-char suffix rejects 9/10 match when 10th suffix char differs (regression test)",
		       runPlanted(Mode::build(mo), false));
	}

	// (e) Kernel cache write + cache hit + corrupted cache graceful fallback to source compilation
	{
		const std::filesystem::path cacheDir = std::filesystem::temp_directory_path() / "tron_test_ocl_cache";
		std::filesystem::remove_all(cacheDir);
		ocl::ContextHandle ctx = ocl::createDeviceContext(dev.deviceId);
		const std::string src = Dispatcher::fullKernelSource();
		const std::string opts = "-D PROFANITY_INVERSE_SIZE=64 -D PROFANITY_HIT_CAPACITY=256";

		bool used1 = false;
		auto p1 = ocl::buildProgramWithCache(ctx.get(), dev, KERNEL_PROFANITY_VERSION, src, opts, true, cacheDir.string(), &used1);
		bool used2 = false;
		auto p2 = ocl::buildProgramWithCache(ctx.get(), dev, KERNEL_PROFANITY_VERSION, src, opts, true, cacheDir.string(), &used2);
		expect("OpenCL kernel cache saves binary on 1st build and hits cache on 2nd build",
		       static_cast<bool>(p1) && !used1 && static_cast<bool>(p2) && used2);

		// Corrupt cached file and confirm safe fallback without exception
		const std::string key = ocl::computeKernelCacheKey(dev, KERNEL_PROFANITY_VERSION, opts, src);
		const std::filesystem::path binPath = cacheDir / ("cache-opencl." + key + ".bin");
		{
			std::ofstream corrupt(binPath, std::ios::binary | std::ios::trunc);
			corrupt << "CORRUPT_BINARY_DATA_12345";
		}
		bool used3 = true;
		std::string warn3;
		auto p3 = ocl::buildProgramWithCache(ctx.get(), dev, KERNEL_PROFANITY_VERSION, src, opts, true, cacheDir.string(), &used3, &warn3);
		expect("OpenCL corrupted cache safely falls back to source compilation with warning",
		       static_cast<bool>(p3) && !used3 && !warn3.empty());

		std::filesystem::remove_all(cacheDir);
	}

	// (f) Multi-device test if >= 2 OpenCL devices are present (e.g. POCL_DEVICES="cpu cpu")
	if (devs.size() >= 2) {
		ModeBuildOptions mo;
		mo.directSuffix = "8";
		const Mode m = Mode::build(mo);
		std::vector<DeviceTuning> tunings;
		for (size_t i = 0; i < devs.size(); ++i) {
			tunings.push_back(DeviceTuning{0, 0, 64, 32});
		}
		DispatchConfig cfg;
		cfg.mode = m;
		cfg.unsafeDirectKeyMode = false;
		cfg.basePublicKey = p0;
		cfg.basePublicKeyHex = p0.toHexUncompressed();
		cfg.quitCount = 4;
		cfg.durationSeconds = 20.0;
		cfg.useCache = false;
		cfg.quiet = true;

		Dispatcher multiDisp(devs, tunings, cfg);
		const auto mres = multiDisp.run();
		expect("Multi-device OpenCL (" + std::to_string(devs.size()) + " devices) hits exact quit-count=4 with 0 errors",
		       mres.errors.empty() && mres.verificationFailures == 0 && mres.verifiedHits == 4,
		       "hits=" + std::to_string(mres.verifiedHits) + ", errors=" + std::to_string(mres.errors.size()));
	} else {
		skipTest("Multi-device OpenCL test", "Only 1 OpenCL device visible (run with POCL_DEVICES=\"cpu cpu\" to enable)");
	}
#endif
}

} // namespace

int main() {
	std::cout << "=== TronAddressGen C++ 自动化单元测试与交叉验证套件 ===\n";
	testCryptography();
	testMatchingAndPrefilters();
	testArgParserAndSecurity();
	testOpenCLPlantedAndMultiDevice();

	std::cout << "\n========================================\n";
	std::cout << "测试汇总: 通过=" << g_pass << ", 失败=" << g_fail << ", 跳过=" << g_skip << "\n";
	std::cout << "========================================\n";
	return (g_fail == 0) ? 0 : 1;
}
