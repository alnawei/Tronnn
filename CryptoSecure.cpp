#include "CryptoSecure.hpp"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <stdexcept>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__) || defined(__MACH__)
#include <Security/SecRandom.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#error "Unsupported platform: OS-level CSPRNG (BCryptGenRandom / getrandom / SecRandomCopyBytes) is required."
#endif

namespace tron {

void secureZero(void *ptr, size_t len) noexcept {
	if (ptr == nullptr || len == 0) {
		return;
	}
#if defined(_WIN32)
	SecureZeroMemory(ptr, len);
#elif defined(__linux__) && (defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 25)))
	explicit_bzero(ptr, len);
#elif defined(__APPLE__) || defined(__MACH__)
	memset_s(ptr, len, 0, len);
#else
	volatile uint8_t *p = static_cast<volatile uint8_t *>(ptr);
	while (len--) {
		*p++ = 0;
	}
#endif
}

const char *csprngBackendName() noexcept {
#if defined(_WIN32)
	return "Windows BCryptGenRandom (BCRYPT_USE_SYSTEM_PREFERRED_RNG)";
#elif defined(__APPLE__) || defined(__MACH__)
	return "macOS SecRandomCopyBytes (kSecRandomDefault)";
#elif defined(__linux__)
	return "Linux getrandom(2)";
#else
	return "unsupported";
#endif
}

void osRandomBytes(uint8_t *out, size_t len) {
	if (len == 0) {
		return;
	}
	if (out == nullptr) {
		throw std::invalid_argument("osRandomBytes: null output buffer");
	}

#if defined(_WIN32)
	size_t offset = 0;
	while (offset < len) {
		const size_t remaining = len - offset;
		const ULONG chunk = (remaining > 0x7FFFFFFFUL) ? 0x7FFFFFFFUL : static_cast<ULONG>(remaining);
		const NTSTATUS status = BCryptGenRandom(
			nullptr,
			reinterpret_cast<PUCHAR>(out + offset),
			chunk,
			BCRYPT_USE_SYSTEM_PREFERRED_RNG);
		if (!BCRYPT_SUCCESS(status)) {
			secureZero(out, len);
			throw std::runtime_error("BCryptGenRandom failed (NTSTATUS=" + std::to_string(static_cast<long>(status)) + ")");
		}
		offset += chunk;
	}
#elif defined(__APPLE__) || defined(__MACH__)
	const int rc = SecRandomCopyBytes(kSecRandomDefault, len, out);
	if (rc != errSecSuccess) {
		secureZero(out, len);
		throw std::runtime_error("SecRandomCopyBytes failed (status=" + std::to_string(rc) + ")");
	}
#elif defined(__linux__)
	size_t offset = 0;
	while (offset < len) {
		const ssize_t n = getrandom(out + offset, len - offset, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			const int err = errno;
			secureZero(out, len);
			throw std::runtime_error("getrandom(2) failed: " + std::string(std::strerror(err)));
		}
		if (n == 0) {
			secureZero(out, len);
			throw std::runtime_error("getrandom(2) unexpectedly returned 0 bytes");
		}
		offset += static_cast<size_t>(n);
	}
#endif
}

void writeSensitiveFileExclusive(const std::string &path, const std::string &content) {
	if (path.empty()) {
		throw std::invalid_argument("Sensitive output file path must not be empty");
	}

#if defined(_WIN32)
	HANDLE hFile = CreateFileA(
		path.c_str(),
		GENERIC_WRITE,
		0, // No sharing while writing sensitive key file
		nullptr,
		CREATE_NEW, // Refuse to overwrite existing key file
		FILE_ATTRIBUTE_NORMAL,
		nullptr);
	if (hFile == INVALID_HANDLE_VALUE) {
		const DWORD err = GetLastError();
		if (err == ERROR_FILE_EXISTS) {
			throw std::runtime_error("Refusing to overwrite existing key file: " + path);
		}
		throw std::runtime_error("Failed to create sensitive key file '" + path + "' (Win32 error=" + std::to_string(err) + ")");
	}

	size_t offset = 0;
	while (offset < content.size()) {
		const size_t remaining = content.size() - offset;
		const DWORD toWrite = (remaining > 0x7FFFFFFFUL) ? 0x7FFFFFFFUL : static_cast<DWORD>(remaining);
		DWORD written = 0;
		if (!WriteFile(hFile, content.data() + offset, toWrite, &written, nullptr) || written == 0) {
			const DWORD err = GetLastError();
			CloseHandle(hFile);
			throw std::runtime_error("Failed writing sensitive key file '" + path + "' (Win32 error=" + std::to_string(err) + ")");
		}
		offset += written;
	}

	FlushFileBuffers(hFile);
	CloseHandle(hFile);
#else
	// O_CREAT | O_EXCL prevents overwriting an existing key file and avoids symlink TOCTOU.
	// Mode 0600 restricts access strictly to the current user (owner read/write only).
	int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
	flags |= O_NOFOLLOW;
#endif
	const int fd = ::open(path.c_str(), flags, S_IRUSR | S_IWUSR);
	if (fd < 0) {
		const int err = errno;
		if (err == EEXIST) {
			throw std::runtime_error("Refusing to overwrite existing key file: " + path);
		}
		throw std::runtime_error("Failed to create sensitive key file '" + path + "': " + std::string(std::strerror(err)));
	}

	// Enforce 0600 explicitly regardless of process umask edge cases.
	if (::fchmod(fd, S_IRUSR | S_IWUSR) != 0) {
		const int err = errno;
		::close(fd);
		::unlink(path.c_str());
		throw std::runtime_error("Failed to set 0600 permissions on '" + path + "': " + std::string(std::strerror(err)));
	}

	size_t offset = 0;
	while (offset < content.size()) {
		const ssize_t n = ::write(fd, content.data() + offset, content.size() - offset);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			const int err = errno;
			::close(fd);
			throw std::runtime_error("Failed writing sensitive key file '" + path + "': " + std::string(std::strerror(err)));
		}
		offset += static_cast<size_t>(n);
	}

	::fsync(fd);
	if (::close(fd) != 0) {
		const int err = errno;
		throw std::runtime_error("Failed closing sensitive key file '" + path + "': " + std::string(std::strerror(err)));
	}
#endif
}

void writePublicFile(const std::string &path, const std::string &content, bool allowOverwrite) {
	if (path.empty()) {
		throw std::invalid_argument("Output file path must not be empty");
	}
	if (!allowOverwrite) {
		std::ifstream existing(path, std::ios::binary);
		if (existing.good()) {
			throw std::runtime_error("Refusing to overwrite existing file: " + path);
		}
	}
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out.is_open()) {
		throw std::runtime_error("Failed to open output file for writing: " + path);
	}
	out.write(content.data(), static_cast<std::streamsize>(content.size()));
	out.flush();
	if (!out.good()) {
		throw std::runtime_error("Failed while writing output file: " + path);
	}
}

std::string redactSecretForLog(const std::string &secret) {
	if (secret.empty()) {
		return "<empty>";
	}
	return "<REDACTED:" + std::to_string(secret.size()) + " chars>";
}

} // namespace tron
