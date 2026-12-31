#include "SelfTest.hpp"
#include "CpuSearcher.hpp"
#include "CryptoSecure.hpp"
#include "Mode.hpp"
#include "Secp256k1.hpp"
#include "TronAddress.hpp"

#ifndef TRON_NO_OPENCL
#include "CLMemory.hpp"
#include "Dispatcher.hpp"
#include "OpenCLUtils.hpp"
#include "kernel_profanity.hpp"
#endif

#include <array>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace tron {

namespace {

struct TestRunner {
	SelfTestReport report;
	bool verbose = true;

	void check(const std::string &name, bool ok, const std::string &detail = "") {
		if (ok) {
			++report.passed;
			report.items.push_back({name, "PASS", detail});
			if (verbose) std::cout << "  [PASS] " << name << "\n";
		} else {
			++report.failed;
			report.items.push_back({name, "FAIL", detail});
			if (verbose) {
				std::cout << "  [FAIL] " << name;
				if (!detail.empty()) std::cout << " (" << detail << ")";
				std::cout << "\n";
			}
		}
	}

	void skip(const std::string &name, const std::string &reason) {
		++report.skipped;
		report.items.push_back({name, "SKIP", reason});
		if (verbose) std::cout << "  [SKIP] " << name << " (" << reason << ")\n";
	}
};

} // namespace

SelfTestReport runSelfTestDetailed(const SelfTestOptions &opts) {
	TestRunner tr;
	tr.verbose = opts.verbose;
	tr.report.csprngBackend = csprngBackendName();

	if (opts.verbose) {
		std::cout << "=== TronAddressGen 内置密码学与后端自检 ===\n";
		std::cout << "OS CSPRNG: " << tr.report.csprngBackend << "\n\n";
	}

	// 1. Keccak-256 vs NIST SHA3-256 check (critical for TRON!)
	{
		const auto kEmpty = keccak256(nullptr, 0);
		tr.check(
			"Keccak-256(\"\") (confirming Keccak 0x01 padding, not SHA3 0x06)",
			bytesToHexLower(kEmpty.data(), 32) == "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470");

		const char *abc = "abc";
		const auto kAbc = keccak256(reinterpret_cast<const uint8_t *>(abc), 3);
		tr.check(
			"Keccak-256(\"abc\") known vector",
			bytesToHexLower(kAbc.data(), 32) == "4e03657aea45a94fc7d47ba826c8d667c0d1e6e33a64a036ec44f58fa12d6c45");
	}

	// 2. SHA-256 & Double SHA-256 known vectors
	{
		const auto sEmpty = sha256(nullptr, 0);
		tr.check(
			"SHA-256(\"\") NIST vector",
			bytesToHexLower(sEmpty.data(), 32) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

		const char *abc = "abc";
		const auto sAbc = sha256(reinterpret_cast<const uint8_t *>(abc), 3);
		tr.check(
			"SHA-256(\"abc\") NIST vector",
			bytesToHexLower(sAbc.data(), 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	}

	// 3. secp256k1 & TRON Address derivation vectors
	{
		// Private key = 1 -> Public key = G -> ETH 0x7E5F4552091A69125d5DfCb7b8C2659029395Bdf -> TRON
		const auto pub1 = derivePublicKey(Uint256::fromU64(1));
		tr.check("secp256k1 1*G == G and on curve", pub1.has_value() && *pub1 == SECP256K1_G && isOnCurve(*pub1));
		const auto h20_1 = publicKeyToHash20(*pub1);
		tr.check(
			"Private key 1 -> Keccak256 tail 20 bytes",
			bytesToHexLower(h20_1.data(), 20) == "7e5f4552091a69125d5dfcb7b8c2659029395bdf");
		const std::string tron1 = hash20ToTronAddress(h20_1);
		tr.check(
			"Private key 1 -> TRON Base58Check address (TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC)",
			tron1 == "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC",
			"got " + tron1);
		const auto v1 = validateTronAddress(tron1);
		tr.check("validateTronAddress(k=1) passes format & checksum", v1.formatValid && v1.checksumValid);

		// Private key = 2 -> known X coordinate
		const auto pub2 = derivePublicKey(Uint256::fromU64(2));
		tr.check(
			"secp256k1 2*G known X coordinate",
			pub2.has_value() && pub2->x.toHexLower() == "c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5");

		// Private key boundary checks: 0, n, n+1 invalid; 1 and n-1 valid
		tr.check("Private key 0 rejected", !isValidPrivateKey(Uint256::fromU64(0)));
		tr.check("Private key n rejected", !isValidPrivateKey(SECP256K1_N));
		Uint256 nMinus1 = SECP256K1_N;
		nMinus1.d[0] -= 1;
		tr.check("Private key n-1 accepted", isValidPrivateKey(nMinus1));
		const auto pubNMinus1 = derivePublicKey(nMinus1);
		tr.check(
			"(n-1)*G == -G (same X, negated Y mod p)",
			pubNMinus1.has_value() && pubNMinus1->x == SECP256K1_G.x && pubNMinus1->y == feNeg(SECP256K1_G.y));

		// Scalar addition wraparound mod n: (n-1) + 1 == 0 (invalid!), (n-1) + 2 == 1
		SecretKey32 skNMinus1;
		skNMinus1.bytes = nMinus1.toBeBytes();
		SecretKey32 outZero;
		tr.check(
			"combinePrivateKeyAndOffset((n-1), 1) rejects illegal zero scalar",
			!combinePrivateKeyAndOffset(skNMinus1, Uint256::fromU64(1), outZero));
		SecretKey32 outOne;
		tr.check(
			"combinePrivateKeyAndOffset((n-1), 2) wraps cleanly to 1",
			combinePrivateKeyAndOffset(skNMinus1, Uint256::fromU64(2), outOne) &&
			Uint256::fromBeBytes(outOne.bytes) == Uint256::fromU64(1));

		// 256-bit carry bug regression test (original Tronnn failed when seed[1]==0 or seed[2]==0)
		const std::array<uint64_t, 4> zeroMidSeed{{1ULL, 0ULL, 0ULL, 0ULL}};
		const Uint256 offNoCarry = computeOffsetScalar(zeroMidSeed, 1ULL, 0U);
		tr.check(
			"Offset 256-bit carry does NOT misfire when middle limbs are 0",
			offNoCarry.d[0] == 2ULL && offNoCarry.d[1] == 0ULL && offNoCarry.d[2] == 0ULL && offNoCarry.d[3] == 0ULL);

		const std::array<uint64_t, 4> maxLowSeed{{UINT64_MAX, UINT64_MAX, 0ULL, 0ULL}};
		const Uint256 offCarry = computeOffsetScalar(maxLowSeed, 1ULL, 5U);
		tr.check(
			"Offset 256-bit carry propagates cleanly across limbs + foundId",
			offCarry.d[0] == 0ULL && offCarry.d[1] == 0ULL && offCarry.d[2] == 1ULL && offCarry.d[3] == 5ULL);
	}

	// 4. OS CSPRNG sanity & uniqueness check
	{
		std::set<std::string> keys;
		bool allValid = true;
		for (int i = 0; i < 64; ++i) {
			SecretKey32 k = generatePrivateKey();
			if (!isValidPrivateKeyBytes(k.bytes)) allValid = false;
			keys.insert(bytesToHexLower(k.bytes.data(), 32));
		}
		tr.check("OS CSPRNG produces 64 unique valid secp256k1 private keys", allValid && keys.size() == 64);
	}

	// 5. Prefix & Suffix 1..10 boundary matching + prefilter lossless check
	{
		const std::string addr1 = "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC"; // k=1
		const size_t suffixLens[] = {1, 5, 6, 9, 10};
		for (size_t slen : suffixLens) {
			ModeBuildOptions mo;
			mo.directSuffix = addr1.substr(34 - slen, slen);
			const Mode m = Mode::build(mo);
			std::string mutated = addr1;
			// Flip the leftmost character inside the suffix window (tests exact boundary, esp. slen=10!)
			mutated[34 - slen] = (mutated[34 - slen] == 'A') ? 'B' : 'A';
			tr.check(
				"Suffix boundary length=" + std::to_string(slen) + " matches exact & rejects 1-char mismatch",
				m.matchesAddress(addr1) && !m.matchesAddress(mutated));
		}

		// Prefix + Suffix AND + Multi-rule OR
		ModeBuildOptions multi;
		multi.directRules = {"TAAA:zzzzzz", "TMVQ:XuHK2HC"};
		const Mode mMulti = Mode::build(multi);
		uint32_t matchedIdx = 999;
		tr.check(
			"Multi-rule OR + single-rule (prefix AND suffix) matches rule #1",
			mMulti.matchesAddress(addr1, &matchedIdx) && matchedIdx == 1);

		// Unreachable TRON mainnet prefix rejection (T999 < T9yD14Nj...)
		bool rejectedUnreachable = false;
		try {
			ModeBuildOptions unreach;
			unreach.directPrefix = "T999";
			(void)Mode::build(unreach);
		} catch (const std::exception &) {
			rejectedUnreachable = true;
		}
		tr.check("Unreachable TRON mainnet prefix (T999 < T9yD...) rejected", rejectedUnreachable);

		// Invalid Base58 rejection
		bool rejectedBadB58 = false;
		try {
			ModeBuildOptions bad;
			bad.directSuffix = "888O0I";
			(void)Mode::build(bad);
		} catch (const std::exception &) {
			rejectedBadB58 = true;
		}
		tr.check("Invalid Base58 characters (0/O/I/l) rejected", rejectedBadB58);
	}

	// 6. CPU backend live public-key search + offline key recovery agreement
	{
		const Uint256 k0 = Uint256::fromU64(123456789ULL);
		SecretKey32 sk0;
		sk0.bytes = k0.toBeBytes();
		const SecpPoint p0 = *derivePublicKey(k0);

		ModeBuildOptions mo;
		mo.directSuffix = "8"; // 1/58 hit probability -> instant hits
		const Mode m = Mode::build(mo);

		CpuSearchConfig cfg;
		cfg.mode = m;
		cfg.unsafeDirectKeyMode = false;
		cfg.basePublicKey = p0;
		cfg.basePublicKeyHex = p0.toHexUncompressed();
		cfg.threads = 2;
		cfg.batchSize = 64;
		cfg.quitCount = 3;
		cfg.durationSeconds = 10.0;
		cfg.quiet = true;

		CpuSearcher searcher(cfg);
		const auto res = searcher.run();
		bool allRecoverOk = (res.errors.empty() && res.hits.size() >= 1);
		for (const auto &hit : res.hits) {
			const auto offOpt = Uint256::fromHex(hit.offsetHex, true);
			SecretKey32 finalKey;
			if (!offOpt || !combinePrivateKeyAndOffset(sk0, *offOpt, finalKey)) {
				allRecoverOk = false;
				break;
			}
			const auto recoveredAddr = privateKeyToTronAddress(finalKey);
			if (!recoveredAddr || *recoveredAddr != hit.address || !m.matchesAddress(*recoveredAddr)) {
				allRecoverOk = false;
				break;
			}
		}
		tr.check(
			"CPU backend public-key search + (k0 + offset) mod n offline recovery agreement",
			allRecoverOk,
			"hits=" + std::to_string(res.hits.size()));
	}

	// 7. OpenCL GPU/CPU kernel cross-verification
#ifndef TRON_NO_OPENCL
	if (opts.runOpenCL) {
		std::vector<ocl::DeviceInfo> devs = ocl::enumerateDevices(CL_DEVICE_TYPE_GPU);
		if (devs.empty() && opts.allowCpuOpenCL) {
			devs = ocl::enumerateDevices(CL_DEVICE_TYPE_ALL);
		}

		if (devs.empty()) {
			tr.skip("OpenCL kernel cross-verification", "No OpenCL GPU detected (pass --device-type all to test OpenCL CPU)");
		} else {
			const auto &dev = devs[0];
			if (opts.verbose) {
				std::cout << "\nOpenCL 交叉验证设备: #" << dev.index << " " << dev.deviceName
				          << " [" << ocl::deviceTypeToString(dev.deviceType) << "]\n";
			}

			// 7a. Direct GPU vs CPU Keccak-256 + double-SHA256 + Base58Check pipeline check on 32 diverse keys
			try {
				ocl::ContextHandle ctx = ocl::createDeviceContext(dev.deviceId);
				ocl::CommandQueueHandle queue = ocl::createCommandQueue(ctx.get(), dev.deviceId, false);
				ocl::ProgramHandle prog = ocl::buildProgramWithCache(
					ctx.get(), dev, KERNEL_PROFANITY_VERSION,
					Dispatcher::fullKernelSource(),
					"-D PROFANITY_INVERSE_SIZE=64 -D PROFANITY_HIT_CAPACITY=256",
					false, "");
				ocl::KernelHandle kTest = ocl::createKernel(prog.get(), "profanity_test_pubkey_to_tron");

				constexpr size_t N_VEC = 32;
				std::vector<uint8_t> hostPubs(N_VEC * 64);
				std::vector<std::array<uint8_t, 20>> cpuHashes(N_VEC);
				std::vector<std::string> cpuAddrs(N_VEC);

				for (size_t i = 0; i < N_VEC; ++i) {
					Uint256 k = (i < 4) ? Uint256::fromU64(i + 1) : Uint256::fromBeBytes(generatePrivateKey().bytes);
					const SecpPoint pt = *derivePublicKey(k);
					const auto pub64 = pt.toUncompressed64();
					std::memcpy(hostPubs.data() + i * 64, pub64.data(), 64);
					cpuHashes[i] = publicKeyToHash20(pt);
					cpuAddrs[i] = hash20ToTronAddress(cpuHashes[i]);
				}

				CLMemory<cl_uchar> memPubs(ctx.get(), queue.get(), CL_MEM_READ_ONLY, N_VEC * 64, hostPubs.data(), "test_pubs");
				CLMemory<cl_uchar> memHash(ctx.get(), queue.get(), CL_MEM_WRITE_ONLY, N_VEC * 20, false, "test_hash");
				CLMemory<cl_uchar> memAddr(ctx.get(), queue.get(), CL_MEM_WRITE_ONLY, N_VEC * 35, false, "test_addr");

				memPubs.write(true);
				memPubs.setKernelArg(kTest.get(), 0);
				memHash.setKernelArg(kTest.get(), 1);
				memAddr.setKernelArg(kTest.get(), 2);

				const size_t globalSize = N_VEC;
				ocl::OpenCLException::throwIfError(
					"profanity_test_pubkey_to_tron enqueue failed",
					clEnqueueNDRangeKernel(queue.get(), kTest.get(), 1, nullptr, &globalSize, nullptr, 0, nullptr, nullptr));
				ocl::OpenCLException::throwIfError("clFinish failed", clFinish(queue.get()));
				memHash.read(true);
				memAddr.read(true);

				bool exactMatch = true;
				for (size_t i = 0; i < N_VEC; ++i) {
					if (std::memcmp(memHash.data() + i * 20, cpuHashes[i].data(), 20) != 0) {
						exactMatch = false;
						break;
					}
					const std::string gpuAddr(reinterpret_cast<const char *>(memAddr.data() + i * 35), 34);
					if (gpuAddr != cpuAddrs[i]) {
						exactMatch = false;
						break;
					}
				}
				tr.check("OpenCL vs CPU bit-exact Keccak-256 + double-SHA256 + Base58Check (32 vectors)", exactMatch);
			} catch (const std::exception &e) {
				tr.check("OpenCL vs CPU pipeline verification", false, e.what());
			}

			// 7b. Live OpenCL public-key search + CPU re-derivation + (k0 + offset) mod n recovery
			//     testing BOTH suffix rule AND prefix+suffix combination rule!
			try {
				SecretKey32 sk0 = generatePrivateKey();
				const SecpPoint p0 = *derivePublicKey(sk0);

				ModeBuildOptions mo;
				mo.directRules = {"TM:8", "TN:9", "TP:A"}; // Exercises BOTH prefix top64 prefilter AND suffix mod prefilter!
				const Mode m = Mode::build(mo);

				DeviceTuning tuning;
				tuning.worksizeLocal = 0;
				tuning.inverseSize = 64;
				tuning.inverseMultiple = 64; // 4096 points per round -> fast even on PoCL CPU

				DispatchConfig dcfg;
				dcfg.mode = m;
				dcfg.unsafeDirectKeyMode = false;
				dcfg.basePublicKey = p0;
				dcfg.basePublicKeyHex = p0.toHexUncompressed();
				dcfg.quitCount = 3;
				dcfg.durationSeconds = 20.0;
				dcfg.useCache = false;
				dcfg.quiet = true;

				Dispatcher disp({dev}, {tuning}, dcfg);
				const auto summary = disp.run();

				bool liveOk = summary.errors.empty() && summary.verificationFailures == 0 && !summary.hits.empty();
				for (const auto &hit : summary.hits) {
					const auto offOpt = Uint256::fromHex(hit.offsetHex, true);
					SecretKey32 finalKey;
					if (!offOpt || !combinePrivateKeyAndOffset(sk0, *offOpt, finalKey)) {
						liveOk = false;
						break;
					}
					const auto recAddr = privateKeyToTronAddress(finalKey);
					if (!recAddr || *recAddr != hit.address || !m.matchesAddress(*recAddr)) {
						liveOk = false;
						break;
					}
				}
				tr.check(
					"OpenCL live public-key search + prefix/suffix prefilters + offline recovery",
					liveOk,
					"hits=" + std::to_string(summary.hits.size()) + ", errors=" + std::to_string(summary.errors.size()));
			} catch (const std::exception &e) {
				tr.check("OpenCL live public-key search agreement", false, e.what());
			}
		}
	}
#else
	tr.skip("OpenCL kernel cross-verification", "Built with TRON_NO_OPENCL (CPU-only build)");
#endif

	if (opts.verbose) {
		std::cout << "\n自检完成: 通过=" << tr.report.passed << ", 失败=" << tr.report.failed << ", 跳过=" << tr.report.skipped << "\n";
	}
	return tr.report;
}

int runSelfTest(const SelfTestOptions &opts) {
	const SelfTestReport rep = runSelfTestDetailed(opts);
	return (rep.failed == 0) ? 0 : 1;
}

} // namespace tron
