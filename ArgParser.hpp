#ifndef HPP_ARGPARSER
#define HPP_ARGPARSER

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

class ArgParser {
private:
	template <typename T>
	static T parseValueStrict(const std::string &s, const std::string &optName) {
		if constexpr (std::is_same<T, bool>::value) {
			if (s == "1" || s == "true") return true;
			if (s == "0" || s == "false") return false;
			throw std::invalid_argument("Invalid boolean value '" + s + "' for " + optName);
		} else if constexpr (std::is_same<T, std::string>::value) {
			return s;
		} else if constexpr (std::is_unsigned<T>::value) {
			if (s.empty()) {
				throw std::invalid_argument("Empty numeric value for " + optName);
			}
			if (s[0] == '-' || s[0] == '+') {
				throw std::invalid_argument("Unsigned option " + optName + " does not accept signed value '" + s + "'");
			}
			errno = 0;
			char *end = nullptr;
			const unsigned long long val = std::strtoull(s.c_str(), &end, 10);
			if (errno == ERANGE || end != s.c_str() + s.size() ||
			    val > static_cast<unsigned long long>(std::numeric_limits<T>::max())) {
				throw std::invalid_argument("Invalid or out-of-range unsigned integer '" + s + "' for " + optName);
			}
			return static_cast<T>(val);
		} else if constexpr (std::is_signed<T>::value && std::is_integral<T>::value) {
			if (s.empty()) {
				throw std::invalid_argument("Empty numeric value for " + optName);
			}
			errno = 0;
			char *end = nullptr;
			const long long val = std::strtoll(s.c_str(), &end, 10);
			if (errno == ERANGE || end != s.c_str() + s.size() ||
			    val < static_cast<long long>(std::numeric_limits<T>::min()) ||
			    val > static_cast<long long>(std::numeric_limits<T>::max())) {
				throw std::invalid_argument("Invalid or out-of-range integer '" + s + "' for " + optName);
			}
			return static_cast<T>(val);
		} else if constexpr (std::is_floating_point<T>::value) {
			if (s.empty()) {
				throw std::invalid_argument("Empty numeric value for " + optName);
			}
			errno = 0;
			char *end = nullptr;
			const double val = std::strtod(s.c_str(), &end);
			if (errno == ERANGE || end != s.c_str() + s.size()) {
				throw std::invalid_argument("Invalid floating-point number '" + s + "' for " + optName);
			}
			return static_cast<T>(val);
		} else {
			static_assert(!std::is_same<T, T>::value, "Unsupported ArgParser type");
		}
	}

	struct OptionEntry {
		std::string canonicalName;
		bool isBool = false;
		bool isMulti = false;
		int seenCount = 0;
		virtual ~OptionEntry() = default;
		virtual void apply(const std::string &value, const std::string &usedFlag) = 0;
	};

	template <typename T>
	struct SingleOption : OptionEntry {
		T &target;
		SingleOption(std::string name, T &t) : target(t) {
			canonicalName = std::move(name);
			isBool = std::is_same<T, bool>::value;
			isMulti = false;
		}
		void apply(const std::string &value, const std::string &usedFlag) override {
			target = parseValueStrict<T>(value, usedFlag);
		}
	};

	template <typename T>
	struct MultiOption : OptionEntry {
		std::vector<T> &target;
		MultiOption(std::string name, std::vector<T> &t) : target(t) {
			canonicalName = std::move(name);
			isBool = false;
			isMulti = true;
		}
		void apply(const std::string &value, const std::string &usedFlag) override {
			target.push_back(parseValueStrict<T>(value, usedFlag));
		}
	};

public:
	ArgParser(int argc, char **argv) {
		for (int i = 1; i < argc; ++i) {
			m_args.emplace_back(argv[i]);
		}
	}

	ArgParser(const ArgParser &) = delete;
	ArgParser &operator=(const ArgParser &) = delete;

	template <typename T>
	void addSwitch(const char switchShort, const std::string &switchLong, T &t) {
		auto entry = std::make_shared<SingleOption<T>>(switchLong, t);
		registerOption(switchShort, switchLong, std::move(entry));
	}

	template <typename T>
	void addMultiSwitch(const char switchShort, const std::string &switchLong, std::vector<T> &t) {
		auto entry = std::make_shared<MultiOption<T>>(switchLong, t);
		registerOption(switchShort, switchLong, std::move(entry));
	}

	bool parse() {
		m_error.clear();
		m_provided.clear();
		for (auto &kv : m_flagMap) {
			kv.second->seenCount = 0;
		}

		try {
			size_t i = 0;
			while (i < m_args.size()) {
				const std::string &token = m_args[i];
				std::string flag = token;
				bool hasInlineValue = false;
				std::string inlineValue;

				if (token.size() > 2 && token[0] == '-' && token[1] == '-') {
					const size_t eqPos = token.find('=');
					if (eqPos != std::string::npos) {
						flag = token.substr(0, eqPos);
						inlineValue = token.substr(eqPos + 1);
						hasInlineValue = true;
					}
				}

				const auto it = m_flagMap.find(flag);
				if (it == m_flagMap.end()) {
					m_error = "Unknown argument: " + flag;
					return false;
				}

				OptionEntry &opt = *it->second;
				if (!opt.isMulti && opt.seenCount > 0) {
					m_error = "Duplicate option specified: --" + opt.canonicalName + " (via " + flag + ")";
					return false;
				}

				if (opt.isBool) {
					if (hasInlineValue) {
						opt.apply(inlineValue, flag);
					} else {
						opt.apply("1", flag);
					}
					++opt.seenCount;
					m_provided.insert(opt.canonicalName);
					++i;
				} else {
					std::string val;
					if (hasInlineValue) {
						val = inlineValue;
						++i;
					} else {
						if (i + 1 >= m_args.size()) {
							m_error = "Missing required value for option: " + flag;
							return false;
						}
						val = m_args[i + 1];
						i += 2;
					}
					opt.apply(val, flag);
					++opt.seenCount;
					m_provided.insert(opt.canonicalName);
				}
			}
		} catch (const std::exception &e) {
			m_error = e.what();
			return false;
		}

		return true;
	}

	bool wasProvided(const std::string &longName) const {
		return m_provided.find(longName) != m_provided.end();
	}

	const std::string &lastError() const noexcept {
		return m_error;
	}

private:
	void registerOption(char switchShort, const std::string &switchLong, std::shared_ptr<OptionEntry> entry) {
		if (!switchLong.empty()) {
			const std::string strLong = "--" + switchLong;
			if (m_flagMap.count(strLong)) {
				throw std::logic_error("Duplicate option registration: " + strLong);
			}
			m_flagMap[strLong] = entry;
		}
		if (switchShort != '\0') {
			const std::string strShort = std::string("-") + switchShort;
			if (m_flagMap.count(strShort)) {
				throw std::logic_error("Duplicate short option registration: " + strShort);
			}
			m_flagMap[strShort] = entry;
		}
	}

	std::vector<std::string> m_args;
	std::map<std::string, std::shared_ptr<OptionEntry>> m_flagMap;
	std::set<std::string> m_provided;
	std::string m_error;
};

#endif /* HPP_ARGPARSER */