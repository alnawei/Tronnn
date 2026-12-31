#ifndef HPP_CRYPTO_SECURE
#define HPP_CRYPTO_SECURE

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tron {

// Reliably zeroes sensitive memory so the compiler cannot optimize the wipe away.
void secureZero(void *ptr, size_t len) noexcept;

// Fills `out` with `len` cryptographically secure random bytes from the OS CSPRNG:
//   - Windows: BCryptGenRandom (BCRYPT_USE_SYSTEM_PREFERRED_RNG)
//   - Linux:   getrandom(2)
//   - macOS:   SecRandomCopyBytes
// Never falls back to insecure PRNGs, timestamps, or fixed seeds.
// Throws std::runtime_error if the OS CSPRNG fails.
void osRandomBytes(uint8_t *out, size_t len);

// Returns the name of the active OS CSPRNG backend for audit/diagnostic reporting.
const char *csprngBackendName() noexcept;

// RAII container for a 32-byte secret key that automatically wipes its storage on destruction.
class SecretKey32 {
public:
	SecretKey32() noexcept { bytes.fill(0); }
	~SecretKey32() noexcept { wipe(); }

	SecretKey32(const SecretKey32 &) = delete;
	SecretKey32 &operator=(const SecretKey32 &) = delete;

	SecretKey32(SecretKey32 &&other) noexcept {
		bytes = other.bytes;
		other.wipe();
	}

	SecretKey32 &operator=(SecretKey32 &&other) noexcept {
		if (this != &other) {
			wipe();
			bytes = other.bytes;
			other.wipe();
		}
		return *this;
	}

	void wipe() noexcept {
		secureZero(bytes.data(), bytes.size());
	}

	std::array<uint8_t, 32> bytes;
};

// RAII helper to wipe a std::string containing sensitive hex material on scope exit.
class ScopedSecretString {
public:
	explicit ScopedSecretString(std::string value = std::string()) noexcept : m_value(std::move(value)) {}
	~ScopedSecretString() noexcept { wipe(); }

	ScopedSecretString(const ScopedSecretString &) = delete;
	ScopedSecretString &operator=(const ScopedSecretString &) = delete;

	ScopedSecretString(ScopedSecretString &&other) noexcept : m_value(std::move(other.m_value)) {
		other.wipe();
	}

	ScopedSecretString &operator=(ScopedSecretString &&other) noexcept {
		if (this != &other) {
			wipe();
			m_value = std::move(other.m_value);
			other.wipe();
		}
		return *this;
	}

	std::string &str() noexcept { return m_value; }
	const std::string &str() const noexcept { return m_value; }

	void wipe() noexcept {
		if (!m_value.empty()) {
			secureZero(&m_value[0], m_value.size());
			m_value.clear();
		}
	}

private:
	std::string m_value;
};

// Writes a sensitive file exclusively (refuses to overwrite existing files by default)
// with owner-only permissions (0600 on POSIX; restricted handle creation on Windows).
// Throws std::runtime_error if the file already exists or cannot be safely written.
void writeSensitiveFileExclusive(const std::string &path, const std::string &content);

// Writes a non-sensitive public file (e.g. public key or public offset results).
// If `allowOverwrite` is false, refuses to overwrite an existing file.
void writePublicFile(const std::string &path, const std::string &content, bool allowOverwrite = false);

// Masks a sensitive hex string for safe console display (e.g. "abcd...1234" -> "****(redacted)****").
std::string redactSecretForLog(const std::string &secret);

} // namespace tron

#endif /* HPP_CRYPTO_SECURE */
