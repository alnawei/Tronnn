#include "KeyWorkflow.hpp"
#include "TronAddress.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace tron {

namespace {

std::string trim(const std::string &s) {
	size_t b = 0;
	while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
	size_t e = s.size();
	while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
	return s.substr(b, e - b);
}

std::string jsonEscape(const std::string &s) {
	std::string out;
	out.reserve(s.size() + 8);
	for (unsigned char c : s) {
		switch (c) {
			case '\"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\b': out += "\\b"; break;
			case '\f': out += "\\f"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (c < 0x20) {
					char buf[8];
					std::snprintf(buf, sizeof(buf), "\\u%04x", c);
					out += buf;
				} else {
					out.push_back(static_cast<char>(c));
				}
		}
	}
	return out;
}

// Minimal, strict extractor for flat JSON string fields ("key": "value").
std::optional<std::string> extractJsonStringField(const std::string &json, const std::string &key) {
	const std::string pattern = "\"" + key + "\"";
	size_t pos = 0;
	while ((pos = json.find(pattern, pos)) != std::string::npos) {
		pos += pattern.size();
		while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
		if (pos >= json.size() || json[pos] != ':') continue;
		++pos;
		while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
		if (pos >= json.size() || json[pos] != '"') continue;
		++pos;
		std::string value;
		bool escaped = false;
		for (; pos < json.size(); ++pos) {
			const char c = json[pos];
			if (escaped) {
				switch (c) {
					case '"': value.push_back('"'); break;
					case '\\': value.push_back('\\'); break;
					case '/': value.push_back('/'); break;
					case 'n': value.push_back('\n'); break;
					case 'r': value.push_back('\r'); break;
					case 't': value.push_back('\t'); break;
					default: value.push_back(c); break;
				}
				escaped = false;
			} else if (c == '\\') {
				escaped = true;
			} else if (c == '"') {
				return value;
			} else {
				value.push_back(c);
			}
		}
		return std::nullopt;
	}
	return std::nullopt;
}

std::optional<uint64_t> extractJsonUintField(const std::string &json, const std::string &key) {
	const std::string pattern = "\"" + key + "\"";
	size_t pos = 0;
	while ((pos = json.find(pattern, pos)) != std::string::npos) {
		pos += pattern.size();
		while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
		if (pos >= json.size() || json[pos] != ':') continue;
		++pos;
		while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
		size_t end = pos;
		while (end < json.size() && std::isdigit(static_cast<unsigned char>(json[end]))) ++end;
		if (end == pos) return std::nullopt;
		try {
			return std::stoull(json.substr(pos, end - pos));
		} catch (...) {
			return std::nullopt;
		}
	}
	return std::nullopt;
}

std::string readWholeFile(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in.is_open()) {
		throw std::runtime_error("Failed to open file: " + path);
	}
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

void printPrivateKeySecurityWarning() {
	std::cerr << "\n[安全警告 / SECURITY WARNING]\n"
	          << "  1. 私钥等同于资产完全控制权，切勿上传、截图、通过聊天软件发送或提交至 Git 仓库。\n"
	          << "  2. 使用生成的靓号地址接收大额资产前，请务必离线复核私钥与地址一致，并配置 TRON 多签权限。\n"
	          << "  3. 导出后的密钥文件请妥善离线备份，使用完毕后安全擦除临时副本。\n\n";
}

} // namespace

PublicKeyFileData loadPublicKeyFile(const std::string &path) {
	const std::string raw = trim(readWholeFile(path));
	if (raw.empty()) {
		throw std::runtime_error("Public key file is empty: " + path);
	}

	std::string pubHex;
	if (!raw.empty() && raw[0] == '{') {
		const auto extracted = extractJsonStringField(raw, "public_key");
		if (!extracted || extracted->empty()) {
			throw std::runtime_error("JSON public key file missing \"public_key\" field: " + path);
		}
		// Explicitly refuse loading a file that looks like a base private key file on a search node!
		if (extractJsonStringField(raw, "private_key_hex").has_value()) {
			throw std::runtime_error(
				"Security block: '" + path + "' contains a private_key_hex field! "
				"Never pass a private key file to --pub-file; pass the public-only file (--pub-out) instead.");
		}
		pubHex = *extracted;
	} else {
		pubHex = raw;
	}

	std::string err;
	const auto pt = parsePublicKeyHex(pubHex, &err);
	if (!pt) {
		throw std::runtime_error("Invalid public key in '" + path + "': " + err);
	}

	PublicKeyFileData data;
	data.publicKey = *pt;
	data.publicKeyHex = pt->toHexUncompressed();
	data.baseAddress = publicKeyToTronAddress(*pt);
	return data;
}

bool loadBasePrivateKeyFile(const std::string &path, SecretKey32 &outKey, std::string *outPubHex, std::string *errorOut) {
	ScopedSecretString content;
	try {
		content.str() = trim(readWholeFile(path));
	} catch (const std::exception &e) {
		if (errorOut) *errorOut = e.what();
		return false;
	}

	if (content.str().empty()) {
		if (errorOut) *errorOut = "Base key file is empty: " + path;
		return false;
	}

	ScopedSecretString keyHex;
	std::optional<std::string> expectedPubHex;
	if (content.str()[0] == '{') {
		auto extracted = extractJsonStringField(content.str(), "private_key_hex");
		if (!extracted) {
			extracted = extractJsonStringField(content.str(), "private_key");
		}
		if (!extracted || extracted->empty()) {
			if (errorOut) *errorOut = "JSON key file missing \"private_key_hex\" field: " + path;
			return false;
		}
		keyHex.str() = std::move(*extracted);
		expectedPubHex = extractJsonStringField(content.str(), "public_key");
	} else {
		keyHex.str() = content.str();
	}

	auto parsed = Uint256::fromHex(keyHex.str(), true);
	if (!parsed || !isValidPrivateKey(*parsed)) {
		if (parsed) secureZero(&(*parsed), sizeof(*parsed));
		if (errorOut) *errorOut = "Invalid secp256k1 private key (must be 64 hex chars in [1, n-1])";
		return false;
	}

	outKey.bytes = parsed->toBeBytes();
	secureZero(&(*parsed), sizeof(*parsed));

	const auto derivedPub = derivePublicKey(outKey);
	if (!derivedPub) {
		outKey.wipe();
		if (errorOut) *errorOut = "Failed to derive public key from base private key";
		return false;
	}

	const std::string derivedPubHex = derivedPub->toHexUncompressed();
	if (expectedPubHex && !expectedPubHex->empty()) {
		std::string err;
		const auto expectedPt = parsePublicKeyHex(*expectedPubHex, &err);
		if (!expectedPt || *expectedPt != *derivedPub) {
			outKey.wipe();
			if (errorOut) *errorOut = "Key file consistency check failed: public_key does not match private_key_hex * G";
			return false;
		}
	}

	if (outPubHex != nullptr) {
		*outPubHex = derivedPubHex;
	}
	return true;
}

bool readPrivateKeyFromStdin(SecretKey32 &outKey, std::string *errorOut) {
	ScopedSecretString line;
	if (!std::getline(std::cin, line.str())) {
		if (errorOut) *errorOut = "Failed to read private key from stdin";
		return false;
	}
	std::string trimmed = trim(line.str());
	line.wipe();
	ScopedSecretString secretTrimmed(std::move(trimmed));

	auto parsed = Uint256::fromHex(secretTrimmed.str(), true);
	if (!parsed || !isValidPrivateKey(*parsed)) {
		if (parsed) secureZero(&(*parsed), sizeof(*parsed));
		if (errorOut) *errorOut = "Invalid secp256k1 private key on stdin (must be 64 hex chars in [1, n-1])";
		return false;
	}

	outKey.bytes = parsed->toBeBytes();
	secureZero(&(*parsed), sizeof(*parsed));
	return true;
}

std::string currentLocalTimestamp() {
	const auto now = std::chrono::system_clock::now();
	const std::time_t tt = std::chrono::system_clock::to_time_t(now);
	std::tm localTm{};
#if defined(_WIN32)
	localtime_s(&localTm, &tt);
#else
	localtime_r(&tt, &localTm);
#endif
	char buf[32] = {0};
	if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &localTm) == 0) {
		return "";
	}
	return std::string(buf);
}

void appendPublicSearchResultJsonl(const std::string &path, const SearchHitRecord &rec) {
	if (path.empty()) return;
	std::ofstream out(path, std::ios::binary | std::ios::app);
	if (!out.is_open()) {
		throw std::runtime_error("Failed to open search result output file: " + path);
	}
	const std::string ts = rec.hitTimestamp.empty() ? currentLocalTimestamp() : rec.hitTimestamp;
	out << "{\"version\":1"
	    << ",\"address\":\"" << jsonEscape(rec.address) << "\""
	    << ",\"hash20\":\"" << jsonEscape(rec.hash20Hex) << "\""
	    << ",\"offset_hex\":\"" << jsonEscape(rec.offsetHex) << "\""
	    << ",\"base_public_key\":\"" << jsonEscape(rec.basePublicKeyHex) << "\""
	    << ",\"rule_index\":" << rec.ruleIndex
	    << ",\"rule\":\"" << jsonEscape(rec.ruleDesc) << "\""
	    << ",\"device\":\"" << jsonEscape(rec.deviceLabel) << "\""
	    << ",\"elapsed_s\":" << rec.elapsedSeconds
	    << ",\"timestamp\":\"" << jsonEscape(ts) << "\""
	    << ",\"cpu_verified\":" << (rec.cpuVerified ? "true" : "false")
	    << "}\n";
	out.flush();
	if (!out.good()) {
		throw std::runtime_error("Failed writing search result record to: " + path);
	}
}

std::vector<SearchHitRecord> loadSearchResultsJsonl(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in.is_open()) {
		throw std::runtime_error("Failed to open search results file: " + path);
	}
	std::vector<SearchHitRecord> records;
	std::string line;
	size_t lineNo = 0;
	while (std::getline(in, line)) {
		++lineNo;
		const std::string t = trim(line);
		if (t.empty() || t[0] == '#') continue;

		SearchHitRecord rec;
		if (t[0] == '{') {
			const auto addr = extractJsonStringField(t, "address");
			const auto off = extractJsonStringField(t, "offset_hex");
			const auto pub = extractJsonStringField(t, "base_public_key");
			if (!addr || !off) {
				throw std::runtime_error("Malformed JSONL record at line " + std::to_string(lineNo) + " in " + path);
			}
			rec.address = *addr;
			rec.offsetHex = *off;
			if (pub) rec.basePublicKeyHex = *pub;
			if (auto h20 = extractJsonStringField(t, "hash20")) rec.hash20Hex = *h20;
			if (auto rule = extractJsonStringField(t, "rule")) rec.ruleDesc = *rule;
			if (auto dev = extractJsonStringField(t, "device")) rec.deviceLabel = *dev;
			if (auto ts = extractJsonStringField(t, "timestamp")) rec.hitTimestamp = *ts;
			if (auto ridx = extractJsonUintField(t, "rule_index")) rec.ruleIndex = static_cast<uint32_t>(*ridx);
			if (auto secs = extractJsonUintField(t, "elapsed_s")) rec.elapsedSeconds = static_cast<int64_t>(*secs);
			rec.cpuVerified = (t.find("\"cpu_verified\":true") != std::string::npos);
		} else {
			// Also accept simple CSV: offset_hex,address[,base_public_key]
			std::istringstream ss(t);
			std::string f1, f2, f3;
			if (!std::getline(ss, f1, ',') || !std::getline(ss, f2, ',')) {
				throw std::runtime_error("Malformed record at line " + std::to_string(lineNo) + " in " + path);
			}
			std::getline(ss, f3, ',');
			rec.offsetHex = trim(f1);
			rec.address = trim(f2);
			rec.basePublicKeyHex = trim(f3);
		}
		records.push_back(std::move(rec));
	}
	return records;
}

bool generateBaseKeypairToFiles(
	const std::string &keyOutPath,
	const std::string &pubOutPath,
	PublicKeyFileData *outPublicData,
	std::string *errorOut) {
	try {
		if (keyOutPath.empty() || pubOutPath.empty()) {
			if (errorOut) *errorOut = "必须同时指定基础私钥输出路径和基础公钥输出路径。";
			return false;
		}
		SecretKey32 baseKey = generatePrivateKey();
		const auto pubOpt = derivePublicKey(baseKey);
		if (!pubOpt) {
			if (errorOut) *errorOut = "无法从 CSPRNG 私钥派生 secp256k1 公钥。";
			return false;
		}
		const std::string pubHex = pubOpt->toHexUncompressed();
		const std::string baseAddr = publicKeyToTronAddress(*pubOpt);
		const auto valRes = validateTronAddress(baseAddr);
		if (!valRes.formatValid || !valRes.checksumValid) {
			if (errorOut) *errorOut = "生成的基础 TRON 地址自检失败。";
			return false;
		}

		{
			ScopedSecretString privHex(bytesToHexLower(baseKey.bytes.data(), baseKey.bytes.size()));
			ScopedSecretString keyJson;
			keyJson.str() =
				"{\n"
				"  \"version\": 1,\n"
				"  \"key_type\": \"tron_base_private_key\",\n"
				"  \"warning\": \"KEEP OFFLINE AND PRIVATE. NEVER TRANSFER TO GPU WORKER OR UPLOAD.\",\n"
				"  \"public_key\": \"" + pubHex + "\",\n"
				"  \"base_address\": \"" + baseAddr + "\",\n"
				"  \"private_key_hex\": \"" + privHex.str() + "\"\n"
				"}\n";
			writeSensitiveFileExclusive(keyOutPath, keyJson.str());
			keyJson.wipe();
			privHex.wipe();
		}

		const std::string pubJson =
			"{\n"
			"  \"version\": 1,\n"
			"  \"key_type\": \"tron_base_public_key\",\n"
			"  \"note\": \"Safe to copy to GPU search host. Contains NO private key material.\",\n"
			"  \"public_key\": \"" + pubHex + "\",\n"
			"  \"base_address\": \"" + baseAddr + "\"\n"
			"}\n";
		writePublicFile(pubOutPath, pubJson, false);

		baseKey.wipe();
		if (outPublicData != nullptr) {
			outPublicData->publicKey = *pubOpt;
			outPublicData->publicKeyHex = pubHex;
			outPublicData->baseAddress = baseAddr;
		}
		return true;
	} catch (const std::exception &e) {
		if (errorOut) *errorOut = e.what();
		return false;
	}
}

bool recoverSearchHitsOffline(
	const SecretKey32 &baseKey,
	const std::vector<SearchHitRecord> &targets,
	std::vector<RecoveredKeyRecord> &outRecovered,
	std::string *errorOut) {
	outRecovered.clear();
	if (targets.empty()) {
		if (errorOut) *errorOut = "没有可还原的命中记录。";
		return false;
	}
	const auto basePubOpt = derivePublicKey(baseKey);
	if (!basePubOpt) {
		if (errorOut) *errorOut = "基础私钥无效。";
		return false;
	}
	outRecovered.reserve(targets.size());

	for (size_t idx = 0; idx < targets.size(); ++idx) {
		const auto &t = targets[idx];
		if (!t.basePublicKeyHex.empty()) {
			std::string parseErr;
			const auto recPub = parsePublicKeyHex(t.basePublicKeyHex, &parseErr);
			if (!recPub || *recPub != *basePubOpt) {
				outRecovered.clear();
				if (errorOut) {
					*errorOut = "记录 #" + std::to_string(idx + 1) +
					            " 的基础公钥与提供的基础私钥不匹配，已拒绝还原。";
				}
				return false;
			}
		}

		const auto offsetOpt = Uint256::fromHex(t.offsetHex, true);
		if (!offsetOpt) {
			outRecovered.clear();
			if (errorOut) {
				*errorOut = "记录 #" + std::to_string(idx + 1) + " 包含非法 64 位十六进制偏移量。";
			}
			return false;
		}

		RecoveredKeyRecord rec;
		rec.offsetHex = offsetOpt->toHexLower();
		if (!combinePrivateKeyAndOffset(baseKey, *offsetOpt, rec.privateKey)) {
			outRecovered.clear();
			if (errorOut) {
				*errorOut = "记录 #" + std::to_string(idx + 1) + " 产生非法标量 (k0 + s == 0 mod n)，已拒绝导出。";
			}
			return false;
		}

		const auto finalPubFromPriv = derivePublicKey(rec.privateKey);
		const auto finalPubFromPub = deriveOffsetPublicKey(*basePubOpt, *offsetOpt);
		if (!finalPubFromPriv || !finalPubFromPub || *finalPubFromPriv != *finalPubFromPub) {
			outRecovered.clear();
			if (errorOut) {
				*errorOut = "记录 #" + std::to_string(idx + 1) + " 双路径验证失败 (k*G != P0 + s*G)！";
			}
			return false;
		}

		const std::string derivedAddr = publicKeyToTronAddress(*finalPubFromPriv);
		const auto check = validateTronAddress(derivedAddr);
		if (!check.formatValid || !check.checksumValid) {
			outRecovered.clear();
			if (errorOut) {
				*errorOut = "记录 #" + std::to_string(idx + 1) + " 派生出的 TRON 地址未通过 Base58Check 校验！";
			}
			return false;
		}

		if (!t.address.empty() && derivedAddr != t.address) {
			outRecovered.clear();
			if (errorOut) {
				*errorOut = "记录 #" + std::to_string(idx + 1) + " 地址不一致！预期=" + t.address +
				            "，还原派生=" + derivedAddr + "，已拒绝导出。";
			}
			return false;
		}

		rec.address = derivedAddr;
		rec.verified = true;
		outRecovered.push_back(std::move(rec));
	}
	return true;
}

int runKeygenWorkflow(
	const std::string &keyOutPath,
	const std::string &pubOutPath,
	bool showPrivateKey) {
	if (keyOutPath.empty() && !showPrivateKey) {
		std::cerr << "Error: --keygen requires --key-out <base_key.json> (or explicit --show-private-key).\n"
		          << "For safety, private keys are neither printed nor auto-saved without explicit user selection.\n";
		return 1;
	}

	SecretKey32 baseKey = generatePrivateKey();
	const auto pubOpt = derivePublicKey(baseKey);
	if (!pubOpt) {
		std::cerr << "Fatal: failed to derive secp256k1 public key from CSPRNG key.\n";
		return 1;
	}

	const std::string pubHex = pubOpt->toHexUncompressed();
	const std::string baseAddr = publicKeyToTronAddress(*pubOpt);
	const auto valRes = validateTronAddress(baseAddr);
	if (!valRes.formatValid || !valRes.checksumValid) {
		std::cerr << "Fatal: self-check on generated base TRON address failed.\n";
		return 1;
	}

	if (!keyOutPath.empty()) {
		ScopedSecretString privHex(bytesToHexLower(baseKey.bytes.data(), baseKey.bytes.size()));
		ScopedSecretString keyJson;
		keyJson.str() =
			"{\n"
			"  \"version\": 1,\n"
			"  \"key_type\": \"tron_base_private_key\",\n"
			"  \"warning\": \"KEEP OFFLINE AND PRIVATE. NEVER TRANSFER TO GPU WORKER OR UPLOAD.\",\n"
			"  \"public_key\": \"" + pubHex + "\",\n"
			"  \"base_address\": \"" + baseAddr + "\",\n"
			"  \"private_key_hex\": \"" + privHex.str() + "\"\n"
			"}\n";
		writeSensitiveFileExclusive(keyOutPath, keyJson.str());
		keyJson.wipe();
		privHex.wipe();
	}

	if (!pubOutPath.empty()) {
		const std::string pubJson =
			"{\n"
			"  \"version\": 1,\n"
			"  \"key_type\": \"tron_base_public_key\",\n"
			"  \"note\": \"Safe to copy to GPU search host. Contains NO private key material.\",\n"
			"  \"public_key\": \"" + pubHex + "\",\n"
			"  \"base_address\": \"" + baseAddr + "\"\n"
			"}\n";
		writePublicFile(pubOutPath, pubJson, false);
	}

	printPrivateKeySecurityWarning();
	std::cout << "阶段 1 完成：基础密钥已使用操作系统安全随机源 (" << csprngBackendName() << ") 生成。\n"
	          << "  基础公钥 (P0): " << pubHex << "\n"
	          << "  基础地址 (A0): " << baseAddr << "\n";
	if (!keyOutPath.empty()) {
		std::cout << "  基础私钥文件 : " << keyOutPath << " (权限 0600，禁止覆盖，仅保存在可信离线本地)\n";
	}
	if (!pubOutPath.empty()) {
		std::cout << "  基础公钥文件 : " << pubOutPath << " (可安全用于 GPU 搜索)\n";
	}
	if (showPrivateKey) {
		ScopedSecretString privHex(bytesToHexLower(baseKey.bytes.data(), baseKey.bytes.size()));
		std::cout << "  [已显式启用显示] 基础私钥 (k0): " << privHex.str() << "\n";
		privHex.wipe();
	} else {
		std::cout << "  基础私钥 (k0): " << redactSecretForLog(std::string(64, '*')) << " (默认隐藏)\n";
	}

	std::cout << "\n下一步（阶段 2 - GPU 公钥搜索，无私钥进入 GPU）：\n";
	if (!pubOutPath.empty()) {
		std::cout << "  ./TronAddressGen --pub-file " << pubOutPath
		          << " --suffix 888888 --quit-count 1 --output hits.jsonl\n";
	} else {
		std::cout << "  ./TronAddressGen --public-key " << pubHex
		          << " --suffix 888888 --quit-count 1 --output hits.jsonl\n";
	}
	std::cout << "\n命中后（阶段 3 - 本地离线还原并独立校验）：\n";
	std::cout << "  ./TronAddressGen --recover --key-file "
	          << (keyOutPath.empty() ? "<base_key.json>" : keyOutPath)
	          << " --results-file hits.jsonl --export-key final_keys.json\n";

	baseKey.wipe();
	return 0;
}

void exportRecoveredKeysExclusive(const std::string &exportPath, const std::vector<RecoveredKeyRecord> &records) {
	if (exportPath.empty()) {
		throw std::invalid_argument("Export path must not be empty");
	}
	if (records.empty()) {
		throw std::runtime_error("No verified recovered keys to export");
	}

	ScopedSecretString content;
	std::ostringstream ss;
	ss << "{\n"
	   << "  \"version\": 1,\n"
	   << "  \"key_type\": \"tron_recovered_private_keys\",\n"
	   << "  \"warning\": \"SENSITIVE PRIVATE KEYS. KEEP OFFLINE AND CONFIGURE MULTI-SIG BEFORE FUNDING.\",\n"
	   << "  \"keys\": [\n";

	for (size_t i = 0; i < records.size(); ++i) {
		if (!records[i].verified) {
			throw std::runtime_error("Refusing to export unverified key record for " + records[i].address);
		}
		ScopedSecretString privHex(bytesToHexLower(records[i].privateKey.bytes.data(), records[i].privateKey.bytes.size()));
		ss << "    {\n"
		   << "      \"address\": \"" << jsonEscape(records[i].address) << "\",\n"
		   << "      \"offset_hex\": \"" << jsonEscape(records[i].offsetHex) << "\",\n"
		   << "      \"private_key_hex\": \"" << privHex.str() << "\",\n"
		   << "      \"verified\": true\n"
		   << "    }" << (i + 1 < records.size() ? "," : "") << "\n";
		privHex.wipe();
	}
	ss << "  ]\n}\n";
	content.str() = ss.str();

	writeSensitiveFileExclusive(exportPath, content.str());
	content.wipe();
}

int runRecoverWorkflow(
	const std::string &keyFilePath,
	bool readKeyFromStdinFlag,
	const std::string &singleOffsetHex,
	const std::string &expectedAddress,
	const std::string &resultsFilePath,
	const std::string &exportKeyPath,
	bool showPrivateKey) {
	if (keyFilePath.empty() && !readKeyFromStdinFlag) {
		std::cerr << "Error: --recover requires either --key-file <base_key.json> or --key-stdin.\n";
		return 1;
	}
	if (!keyFilePath.empty() && readKeyFromStdinFlag) {
		std::cerr << "Error: specify only one of --key-file or --key-stdin.\n";
		return 1;
	}
	if (singleOffsetHex.empty() && resultsFilePath.empty()) {
		std::cerr << "Error: --recover requires either --offset <hex> or --results-file <hits.jsonl>.\n";
		return 1;
	}
	if (!singleOffsetHex.empty() && !resultsFilePath.empty()) {
		std::cerr << "Error: specify either --offset or --results-file, not both.\n";
		return 1;
	}

	SecretKey32 baseKey;
	std::string basePubHex;
	std::string err;
	bool loaded = false;
	if (readKeyFromStdinFlag) {
		loaded = readPrivateKeyFromStdin(baseKey, &err);
		if (loaded) {
			const auto pt = derivePublicKey(baseKey);
			if (!pt) {
				std::cerr << "Error: failed to derive public key from stdin private key.\n";
				return 1;
			}
			basePubHex = pt->toHexUncompressed();
		}
	} else {
		loaded = loadBasePrivateKeyFile(keyFilePath, baseKey, &basePubHex, &err);
	}

	if (!loaded) {
		std::cerr << "Error: " << err << "\n";
		return 1;
	}

	const auto basePubOpt = derivePublicKey(baseKey);
	if (!basePubOpt) {
		std::cerr << "Error: invalid base private key.\n";
		return 1;
	}

	std::vector<SearchHitRecord> targets;
	if (!singleOffsetHex.empty()) {
		SearchHitRecord rec;
		rec.offsetHex = singleOffsetHex;
		rec.address = expectedAddress;
		rec.basePublicKeyHex = basePubHex;
		targets.push_back(std::move(rec));
	} else {
		targets = loadSearchResultsJsonl(resultsFilePath);
		if (targets.empty()) {
			std::cerr << "Error: no search hit records found in " << resultsFilePath << "\n";
			return 1;
		}
	}

	std::vector<RecoveredKeyRecord> recovered;
	recovered.reserve(targets.size());

	for (size_t idx = 0; idx < targets.size(); ++idx) {
		const auto &t = targets[idx];
		if (!t.basePublicKeyHex.empty()) {
			std::string parseErr;
			const auto recPub = parsePublicKeyHex(t.basePublicKeyHex, &parseErr);
			if (!recPub || *recPub != *basePubOpt) {
				std::cerr << "Error: record #" << idx
				          << " base_public_key does not match the provided base private key! Refusing recovery.\n";
				return 1;
			}
		}

		const auto offsetOpt = Uint256::fromHex(t.offsetHex, true);
		if (!offsetOpt) {
			std::cerr << "Error: record #" << idx << " has invalid 64-hex offset: " << t.offsetHex << "\n";
			return 1;
		}

		RecoveredKeyRecord rec;
		rec.offsetHex = offsetOpt->toHexLower();
		if (!combinePrivateKeyAndOffset(baseKey, *offsetOpt, rec.privateKey)) {
			std::cerr << "Error: record #" << idx
			          << " produces an illegal scalar (k0 + offset == 0 mod n)! Refusing export.\n";
			return 1;
		}

		// Independent derivation #1: k * G -> TRON address
		const auto finalPubFromPriv = derivePublicKey(rec.privateKey);
		// Independent derivation #2: P0 + offset * G -> TRON address
		const auto finalPubFromPub = deriveOffsetPublicKey(*basePubOpt, *offsetOpt);
		if (!finalPubFromPriv || !finalPubFromPub || *finalPubFromPriv != *finalPubFromPub) {
			std::cerr << "Fatal: scalar addition and elliptic-curve point addition disagreed for record #" << idx << "!\n";
			return 1;
		}

		const std::string derivedAddr = publicKeyToTronAddress(*finalPubFromPriv);
		const auto check = validateTronAddress(derivedAddr);
		if (!check.formatValid || !check.checksumValid) {
			std::cerr << "Fatal: derived TRON address failed Base58Check validation!\n";
			return 1;
		}

		if (!t.address.empty() && derivedAddr != t.address) {
			std::cerr << "Fatal: ADDRESS MISMATCH on record #" << idx << "!\n"
			          << "  Expected (from GPU search): " << t.address << "\n"
			          << "  Derived  (from k0 + s)    : " << derivedAddr << "\n"
			          << "Refusing to export mismatched private key.\n";
			return 1;
		}

		rec.address = derivedAddr;
		rec.verified = true;
		recovered.push_back(std::move(rec));
	}

	std::cout << "离线还原与独立校验通过，共 " << recovered.size() << " 条记录：\n";
	for (size_t i = 0; i < recovered.size(); ++i) {
		std::cout << "  [" << (i + 1) << "] Address: " << recovered[i].address
		          << "  Offset: " << recovered[i].offsetHex
		          << "  [CPU独立复核: PASS]\n";
		if (showPrivateKey) {
			ScopedSecretString privHex(bytesToHexLower(recovered[i].privateKey.bytes.data(), recovered[i].privateKey.bytes.size()));
			std::cout << "      [显式输出] Private: " << privHex.str() << "\n";
			privHex.wipe();
		} else {
			std::cout << "      Private: " << redactSecretForLog(std::string(64, '*')) << " (默认隐藏)\n";
		}
	}

	if (!exportKeyPath.empty()) {
		exportRecoveredKeysExclusive(exportKeyPath, recovered);
		printPrivateKeySecurityWarning();
		std::cout << "已安全导出最终私钥至: " << exportKeyPath << " (权限 0600，未覆盖已有文件)\n";
	} else if (!showPrivateKey) {
		std::cout << "\n提示：出于安全考虑，默认不打印且不自动保存明文私钥。\n"
		          << "如需导出最终私钥文件，请显式附加参数：--export-key <final_keys.json>\n";
	} else {
		printPrivateKeySecurityWarning();
	}

	return 0;
}

} // namespace tron
