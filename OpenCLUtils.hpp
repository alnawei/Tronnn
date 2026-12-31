#ifndef HPP_OPENCL_UTILS
#define HPP_OPENCL_UTILS

#ifndef TRON_NO_OPENCL

#if defined(__APPLE__) || defined(__MACOSX)
#include <OpenCL/cl.h>
#include <OpenCL/cl_ext.h>
#else
#include <CL/cl.h>
#include <CL/cl_ext.h>
#endif

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ocl {

// Human-readable OpenCL error code name
std::string errorToString(cl_int err);

class OpenCLException : public std::runtime_error {
public:
	OpenCLException(const std::string &msg, cl_int res);

	static void throwIfError(const std::string &msg, cl_int res);

	cl_int code() const noexcept { return m_res; }

private:
	cl_int m_res;
};

// Generic RAII wrapper for OpenCL reference-counted handles
template <typename Handle, cl_int (*ReleaseFn)(Handle)>
class UniqueHandle {
public:
	UniqueHandle() noexcept : m_handle(nullptr) {}
	explicit UniqueHandle(Handle h) noexcept : m_handle(h) {}
	~UniqueHandle() noexcept { reset(); }

	UniqueHandle(const UniqueHandle &) = delete;
	UniqueHandle &operator=(const UniqueHandle &) = delete;

	UniqueHandle(UniqueHandle &&other) noexcept : m_handle(other.m_handle) {
		other.m_handle = nullptr;
	}

	UniqueHandle &operator=(UniqueHandle &&other) noexcept {
		if (this != &other) {
			reset();
			m_handle = other.m_handle;
			other.m_handle = nullptr;
		}
		return *this;
	}

	void reset(Handle newHandle = nullptr) noexcept {
		if (m_handle != nullptr) {
			ReleaseFn(m_handle);
			m_handle = nullptr;
		}
		m_handle = newHandle;
	}

	Handle get() const noexcept { return m_handle; }
	Handle *ptr() noexcept { return &m_handle; }
	explicit operator bool() const noexcept { return m_handle != nullptr; }

private:
	Handle m_handle;
};

using ContextHandle = UniqueHandle<cl_context, clReleaseContext>;
using ProgramHandle = UniqueHandle<cl_program, clReleaseProgram>;
using KernelHandle = UniqueHandle<cl_kernel, clReleaseKernel>;
using CommandQueueHandle = UniqueHandle<cl_command_queue, clReleaseCommandQueue>;
using MemHandle = UniqueHandle<cl_mem, clReleaseMemObject>;
using EventHandle = UniqueHandle<cl_event, clReleaseEvent>;

struct DeviceInfo {
	size_t index = 0;
	cl_platform_id platformId = nullptr;
	cl_device_id deviceId = nullptr;
	std::string platformName;
	std::string platformVendor;
	std::string deviceName;
	std::string deviceVendor;
	std::string driverVersion;
	std::string deviceVersion;
	cl_device_type deviceType = 0;
	cl_uint computeUnits = 0;
	cl_ulong globalMemBytes = 0;
	cl_ulong maxMemAllocBytes = 0;
	cl_ulong localMemBytes = 0;
	size_t maxWorkGroupSize = 0;
	cl_uint maxClockFreqMHz = 0;
	bool hasPciTopology = false;
	cl_int pciBusId = -1;
	cl_int pciSlotId = -1;
};

struct RuntimeStatus {
	bool dllAvailable = false;
	bool hasPlatforms = false;
	size_t platformCount = 0;
	std::string summary;
	std::string diagnostic;
};

// Probes whether the host OS has a loadable OpenCL runtime (and how many platforms exist)
// without crashing when OpenCL.dll is absent on fresh Windows systems (with /DELAYLOAD:OpenCL.dll).
RuntimeStatus probeRuntimeStatus();

// Enumerates OpenCL devices matching `deviceType` safely (handles missing OpenCL.dll, 0 platforms, and CL_DEVICE_NOT_FOUND).
std::vector<DeviceInfo> enumerateDevices(cl_device_type deviceType);

// Formats a device type bitmask (e.g., "GPU", "CPU", "ACCELERATOR").
std::string deviceTypeToString(cl_device_type type);

// Creates a single-device OpenCL context with checked error handling.
ContextHandle createDeviceContext(cl_device_id deviceId);

// Creates an OpenCL command queue compatible with both OpenCL 1.2 and OpenCL 2.0/3.0.
CommandQueueHandle createCommandQueue(cl_context ctx, cl_device_id deviceId, bool enableProfiling = false);

// Creates a kernel handle with checked error handling.
KernelHandle createKernel(cl_program program, const std::string &kernelName);

// Computes a deterministic content-addressed cache key covering vendor, model, driver, OpenCL version,
// kernel version, build options, and full kernel source.
std::string computeKernelCacheKey(
	const DeviceInfo &dev,
	const std::string &kernelVersion,
	const std::string &buildOptions,
	const std::string &source);

// Builds an OpenCL program from cached binary if valid, automatically falling back to source build
// if the cache is missing, corrupt, or incompatible with the current driver/options.
ProgramHandle buildProgramWithCache(
	cl_context ctx,
	const DeviceInfo &dev,
	const std::string &kernelVersion,
	const std::string &source,
	const std::string &buildOptions,
	bool useCache,
	const std::string &cacheDir,
	bool *usedCacheOut = nullptr,
	std::string *cacheWarningOut = nullptr);

// Reads event profiling duration in microseconds (queue must have profiling enabled and event completed).
uint64_t getEventDurationMicros(cl_event ev);

} // namespace ocl

#endif /* TRON_NO_OPENCL */
#endif /* HPP_OPENCL_UTILS */
