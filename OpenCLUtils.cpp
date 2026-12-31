#ifndef TRON_NO_OPENCL

#include "OpenCLUtils.hpp"
#include "TronAddress.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifndef CL_DEVICE_PCI_BUS_ID_NV
#define CL_DEVICE_PCI_BUS_ID_NV 0x4008
#endif
#ifndef CL_DEVICE_PCI_SLOT_ID_NV
#define CL_DEVICE_PCI_SLOT_ID_NV 0x4009
#endif

namespace ocl {

namespace {

std::string getPlatformString(cl_platform_id pid, cl_platform_info param) {
	size_t len = 0;
	if (clGetPlatformInfo(pid, param, 0, nullptr, &len) != CL_SUCCESS || len == 0) {
		return "";
	}
	std::string out(len, '\0');
	if (clGetPlatformInfo(pid, param, len, &out[0], nullptr) != CL_SUCCESS) {
		return "";
	}
	while (!out.empty() && out.back() == '\0') out.pop_back();
	return out;
}

std::string getDeviceString(cl_device_id did, cl_device_info param) {
	size_t len = 0;
	if (clGetDeviceInfo(did, param, 0, nullptr, &len) != CL_SUCCESS || len == 0) {
		return "";
	}
	std::string out(len, '\0');
	if (clGetDeviceInfo(did, param, len, &out[0], nullptr) != CL_SUCCESS) {
		return "";
	}
	while (!out.empty() && out.back() == '\0') out.pop_back();
	return out;
}

template <typename T>
T getDeviceScalar(cl_device_id did, cl_device_info param, T fallback = T{}) {
	T val = fallback;
	if (clGetDeviceInfo(did, param, sizeof(T), &val, nullptr) != CL_SUCCESS) {
		return fallback;
	}
	return val;
}

std::string getBuildLog(cl_program program, cl_device_id deviceId) {
	size_t len = 0;
	if (clGetProgramBuildInfo(program, deviceId, CL_PROGRAM_BUILD_LOG, 0, nullptr, &len) != CL_SUCCESS || len <= 1) {
		return "";
	}
	std::string log(len, '\0');
	if (clGetProgramBuildInfo(program, deviceId, CL_PROGRAM_BUILD_LOG, len, &log[0], nullptr) != CL_SUCCESS) {
		return "";
	}
	while (!log.empty() && log.back() == '\0') log.pop_back();
	return log;
}

bool deviceSupportsOpenCL2(const std::string &versionStr) {
	// Format: "OpenCL <major>.<minor> ..."
	const size_t pos = versionStr.find("OpenCL ");
	if (pos == std::string::npos) return false;
	const size_t numStart = pos + 7;
	if (numStart >= versionStr.size()) return false;
	const int major = versionStr[numStart] - '0';
	return major >= 2;
}

} // namespace

std::string errorToString(cl_int err) {
	switch (err) {
		case CL_SUCCESS: return "CL_SUCCESS";
		case CL_DEVICE_NOT_FOUND: return "CL_DEVICE_NOT_FOUND";
		case CL_DEVICE_NOT_AVAILABLE: return "CL_DEVICE_NOT_AVAILABLE";
		case CL_COMPILER_NOT_AVAILABLE: return "CL_COMPILER_NOT_AVAILABLE";
		case CL_MEM_OBJECT_ALLOCATION_FAILURE: return "CL_MEM_OBJECT_ALLOCATION_FAILURE";
		case CL_OUT_OF_RESOURCES: return "CL_OUT_OF_RESOURCES";
		case CL_OUT_OF_HOST_MEMORY: return "CL_OUT_OF_HOST_MEMORY";
		case CL_PROFILING_INFO_NOT_AVAILABLE: return "CL_PROFILING_INFO_NOT_AVAILABLE";
		case CL_MEM_COPY_OVERLAP: return "CL_MEM_COPY_OVERLAP";
		case CL_BUILD_PROGRAM_FAILURE: return "CL_BUILD_PROGRAM_FAILURE";
		case CL_INVALID_VALUE: return "CL_INVALID_VALUE";
		case CL_INVALID_DEVICE_TYPE: return "CL_INVALID_DEVICE_TYPE";
		case CL_INVALID_PLATFORM: return "CL_INVALID_PLATFORM";
		case CL_INVALID_DEVICE: return "CL_INVALID_DEVICE";
		case CL_INVALID_CONTEXT: return "CL_INVALID_CONTEXT";
		case CL_INVALID_QUEUE_PROPERTIES: return "CL_INVALID_QUEUE_PROPERTIES";
		case CL_INVALID_COMMAND_QUEUE: return "CL_INVALID_COMMAND_QUEUE";
		case CL_INVALID_HOST_PTR: return "CL_INVALID_HOST_PTR";
		case CL_INVALID_MEM_OBJECT: return "CL_INVALID_MEM_OBJECT";
		case CL_INVALID_BINARY: return "CL_INVALID_BINARY";
		case CL_INVALID_BUILD_OPTIONS: return "CL_INVALID_BUILD_OPTIONS";
		case CL_INVALID_PROGRAM: return "CL_INVALID_PROGRAM";
		case CL_INVALID_PROGRAM_EXECUTABLE: return "CL_INVALID_PROGRAM_EXECUTABLE";
		case CL_INVALID_KERNEL_NAME: return "CL_INVALID_KERNEL_NAME";
		case CL_INVALID_KERNEL_DEFINITION: return "CL_INVALID_KERNEL_DEFINITION";
		case CL_INVALID_KERNEL: return "CL_INVALID_KERNEL";
		case CL_INVALID_ARG_INDEX: return "CL_INVALID_ARG_INDEX";
		case CL_INVALID_ARG_VALUE: return "CL_INVALID_ARG_VALUE";
		case CL_INVALID_ARG_SIZE: return "CL_INVALID_ARG_SIZE";
		case CL_INVALID_KERNEL_ARGS: return "CL_INVALID_KERNEL_ARGS";
		case CL_INVALID_WORK_DIMENSION: return "CL_INVALID_WORK_DIMENSION";
		case CL_INVALID_WORK_GROUP_SIZE: return "CL_INVALID_WORK_GROUP_SIZE";
		case CL_INVALID_WORK_ITEM_SIZE: return "CL_INVALID_WORK_ITEM_SIZE";
		case CL_INVALID_GLOBAL_OFFSET: return "CL_INVALID_GLOBAL_OFFSET";
		case CL_INVALID_EVENT: return "CL_INVALID_EVENT";
		case CL_INVALID_BUFFER_SIZE: return "CL_INVALID_BUFFER_SIZE";
		case CL_INVALID_GLOBAL_WORK_SIZE: return "CL_INVALID_GLOBAL_WORK_SIZE";
		default: return "CL_ERROR(" + std::to_string(err) + ")";
	}
}

OpenCLException::OpenCLException(const std::string &msg, cl_int res)
	: std::runtime_error(msg + " [" + errorToString(res) + " (" + std::to_string(res) + ")]"),
	  m_res(res) {
}

void OpenCLException::throwIfError(const std::string &msg, cl_int res) {
	if (res != CL_SUCCESS) {
		throw OpenCLException(msg, res);
	}
}

std::string deviceTypeToString(cl_device_type type) {
	if (type & CL_DEVICE_TYPE_GPU) return "GPU";
	if (type & CL_DEVICE_TYPE_CPU) return "CPU";
	if (type & CL_DEVICE_TYPE_ACCELERATOR) return "ACCELERATOR";
	return "OTHER";
}

RuntimeStatus probeRuntimeStatus() {
	RuntimeStatus st;
#if defined(_WIN32)
	HMODULE hMod = LoadLibraryW(L"OpenCL.dll");
	if (hMod == nullptr) {
		st.dllAvailable = false;
		st.hasPlatforms = false;
		st.platformCount = 0;
		st.summary = "未检测到 OpenCL.dll 运行时";
		st.diagnostic = "当前系统缺少 OpenCL.dll（尚未安装兼容的 NVIDIA / AMD / Intel 显卡驱动）。请安装官方显卡驱动以启用 GPU 加速，或切换至 CPU 后端运行。";
		return st;
	}
	FreeLibrary(hMod);
#endif
	st.dllAvailable = true;

	cl_uint platformCount = 0;
	const cl_int res = clGetPlatformIDs(0, nullptr, &platformCount);
	if (res == CL_PLATFORM_NOT_FOUND_KHR || res == CL_DEVICE_NOT_FOUND || platformCount == 0) {
		st.hasPlatforms = false;
		st.platformCount = 0;
		st.summary = "OpenCL 运行时存在，但未检测到可用平台";
		st.diagnostic = "已检测到 OpenCL 运行库，但未注册任何 OpenCL 计算平台。请确认已安装支持 OpenCL 的 GPU 驱动程序。";
		return st;
	}
	if (res != CL_SUCCESS) {
		st.hasPlatforms = false;
		st.platformCount = 0;
		st.summary = "OpenCL 平台探测异常 (" + errorToString(res) + ")";
		st.diagnostic = "调用 clGetPlatformIDs 返回错误 " + errorToString(res) + "，请检查显卡驱动状态。";
		return st;
	}

	st.hasPlatforms = true;
	st.platformCount = static_cast<size_t>(platformCount);
	st.summary = "OpenCL 正常（检测到 " + std::to_string(st.platformCount) + " 个平台）";
	return st;
}

std::vector<DeviceInfo> enumerateDevices(cl_device_type deviceType) {
	std::vector<DeviceInfo> out;

	const RuntimeStatus rt = probeRuntimeStatus();
	if (!rt.dllAvailable || !rt.hasPlatforms) {
		return out;
	}

	cl_uint platformCount = 0;
	const cl_int platCountRes = clGetPlatformIDs(0, nullptr, &platformCount);
	if (platCountRes == CL_PLATFORM_NOT_FOUND_KHR || platCountRes == CL_DEVICE_NOT_FOUND || platformCount == 0) {
		return out;
	}
	if (platCountRes != CL_SUCCESS) {
		throw OpenCLException("clGetPlatformIDs(count) failed", platCountRes);
	}

	std::vector<cl_platform_id> platforms(platformCount, nullptr);
	cl_uint actualPlatforms = 0;
	OpenCLException::throwIfError(
		"clGetPlatformIDs(list) failed",
		clGetPlatformIDs(platformCount, platforms.data(), &actualPlatforms));
	platforms.resize(actualPlatforms);

	size_t globalIndex = 0;
	for (cl_platform_id pid : platforms) {
		cl_uint devCount = 0; // Explicitly zero-initialized to prevent UB on CL_DEVICE_NOT_FOUND
		const cl_int devCountRes = clGetDeviceIDs(pid, deviceType, 0, nullptr, &devCount);
		if (devCountRes == CL_DEVICE_NOT_FOUND || devCount == 0) {
			continue;
		}
		if (devCountRes != CL_SUCCESS) {
			// Skip misbehaving platform cleanly instead of crashing entire enumeration
			continue;
		}

		std::vector<cl_device_id> devices(devCount, nullptr);
		cl_uint actualDevs = 0;
		const cl_int devListRes = clGetDeviceIDs(pid, deviceType, devCount, devices.data(), &actualDevs);
		if (devListRes != CL_SUCCESS) {
			continue;
		}
		devices.resize(actualDevs);

		const std::string platName = getPlatformString(pid, CL_PLATFORM_NAME);
		const std::string platVendor = getPlatformString(pid, CL_PLATFORM_VENDOR);

		for (cl_device_id did : devices) {
			DeviceInfo info;
			info.index = globalIndex++;
			info.platformId = pid;
			info.deviceId = did;
			info.platformName = platName;
			info.platformVendor = platVendor;
			info.deviceName = getDeviceString(did, CL_DEVICE_NAME);
			info.deviceVendor = getDeviceString(did, CL_DEVICE_VENDOR);
			info.driverVersion = getDeviceString(did, CL_DRIVER_VERSION);
			info.deviceVersion = getDeviceString(did, CL_DEVICE_VERSION);
			info.deviceType = getDeviceScalar<cl_device_type>(did, CL_DEVICE_TYPE, 0);
			info.computeUnits = getDeviceScalar<cl_uint>(did, CL_DEVICE_MAX_COMPUTE_UNITS, 0);
			info.globalMemBytes = getDeviceScalar<cl_ulong>(did, CL_DEVICE_GLOBAL_MEM_SIZE, 0);
			info.maxMemAllocBytes = getDeviceScalar<cl_ulong>(did, CL_DEVICE_MAX_MEM_ALLOC_SIZE, 0);
			info.localMemBytes = getDeviceScalar<cl_ulong>(did, CL_DEVICE_LOCAL_MEM_SIZE, 0);
			info.maxWorkGroupSize = getDeviceScalar<size_t>(did, CL_DEVICE_MAX_WORK_GROUP_SIZE, 64);
			info.maxClockFreqMHz = getDeviceScalar<cl_uint>(did, CL_DEVICE_MAX_CLOCK_FREQUENCY, 0);

			// Query NVIDIA PCI bus/slot only if the extension actually succeeds
			cl_int bus = -1, slot = -1;
			if (clGetDeviceInfo(did, CL_DEVICE_PCI_BUS_ID_NV, sizeof(bus), &bus, nullptr) == CL_SUCCESS &&
			    clGetDeviceInfo(did, CL_DEVICE_PCI_SLOT_ID_NV, sizeof(slot), &slot, nullptr) == CL_SUCCESS) {
				info.hasPciTopology = true;
				info.pciBusId = bus;
				info.pciSlotId = slot;
			}

			out.push_back(std::move(info));
		}
	}

	return out;
}

ContextHandle createDeviceContext(cl_device_id deviceId) {
	cl_int err = CL_SUCCESS;
	cl_context raw = clCreateContext(nullptr, 1, &deviceId, nullptr, nullptr, &err);
	OpenCLException::throwIfError("clCreateContext failed", err);
	if (raw == nullptr) {
		throw std::runtime_error("clCreateContext returned null without error code");
	}
	return ContextHandle(raw);
}

CommandQueueHandle createCommandQueue(cl_context ctx, cl_device_id deviceId, bool enableProfiling) {
	cl_int err = CL_SUCCESS;
	cl_command_queue raw = nullptr;
	const std::string ver = getDeviceString(deviceId, CL_DEVICE_VERSION);

#if defined(CL_VERSION_2_0) && !defined(__APPLE__) && !defined(__MACOSX)
	if (deviceSupportsOpenCL2(ver)) {
		const cl_queue_properties props[] = {
			CL_QUEUE_PROPERTIES,
			enableProfiling ? static_cast<cl_queue_properties>(CL_QUEUE_PROFILING_ENABLE) : static_cast<cl_queue_properties>(0),
			0
		};
		raw = clCreateCommandQueueWithProperties(ctx, deviceId, enableProfiling ? props : nullptr, &err);
		if (err == CL_SUCCESS && raw != nullptr) {
			return CommandQueueHandle(raw);
		}
	}
#endif

	// OpenCL 1.2 / Apple fallback
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
	const cl_command_queue_properties legacyProps = enableProfiling ? CL_QUEUE_PROFILING_ENABLE : 0;
	raw = clCreateCommandQueue(ctx, deviceId, legacyProps, &err);
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
	OpenCLException::throwIfError("clCreateCommandQueue failed", err);
	if (raw == nullptr) {
		throw std::runtime_error("clCreateCommandQueue returned null without error code");
	}
	return CommandQueueHandle(raw);
}

KernelHandle createKernel(cl_program program, const std::string &kernelName) {
	cl_int err = CL_SUCCESS;
	cl_kernel raw = clCreateKernel(program, kernelName.c_str(), &err);
	OpenCLException::throwIfError("clCreateKernel(\"" + kernelName + "\") failed", err);
	if (raw == nullptr) {
		throw std::runtime_error("clCreateKernel returned null for \"" + kernelName + "\"");
	}
	return KernelHandle(raw);
}

std::string computeKernelCacheKey(
	const DeviceInfo &dev,
	const std::string &kernelVersion,
	const std::string &buildOptions,
	const std::string &source) {
	std::ostringstream ss;
	ss << "v2" << '\0'
	   << kernelVersion << '\0'
	   << dev.platformName << '\0'
	   << dev.deviceVendor << '\0'
	   << dev.deviceName << '\0'
	   << dev.driverVersion << '\0'
	   << dev.deviceVersion << '\0'
	   << buildOptions << '\0'
	   << source;
	const std::string material = ss.str();
	const auto digest = tron::sha256(reinterpret_cast<const uint8_t *>(material.data()), material.size());
	return tron::bytesToHexLower(digest.data(), 16); // 32 hex chars (128 bits)
}

ProgramHandle buildProgramWithCache(
	cl_context ctx,
	const DeviceInfo &dev,
	const std::string &kernelVersion,
	const std::string &source,
	const std::string &buildOptions,
	bool useCache,
	const std::string &cacheDir,
	bool *usedCacheOut,
	std::string *cacheWarningOut) {
	if (usedCacheOut) *usedCacheOut = false;

	std::filesystem::path cachePath;
	if (useCache) {
		const std::string key = computeKernelCacheKey(dev, kernelVersion, buildOptions, source);
		std::filesystem::path dir = cacheDir.empty() ? std::filesystem::path(".tronaddressgen_cache") : std::filesystem::path(cacheDir);
		cachePath = dir / ("cache-opencl." + key + ".bin");

		// Attempt safe load from cache; ANY failure cleanly falls back to source compilation
		std::ifstream in(cachePath, std::ios::binary);
		if (in.is_open()) {
			const std::string binData((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (!binData.empty()) {
				const unsigned char *bins[1] = {reinterpret_cast<const unsigned char *>(binData.data())};
				const size_t sizes[1] = {binData.size()};
				cl_int binStatus[1] = {CL_SUCCESS};
				cl_int err = CL_SUCCESS;
				ProgramHandle prog(clCreateProgramWithBinary(ctx, 1, &dev.deviceId, sizes, bins, binStatus, &err));
				if (err == CL_SUCCESS && binStatus[0] == CL_SUCCESS && prog) {
					const cl_int buildRes = clBuildProgram(prog.get(), 1, &dev.deviceId, buildOptions.c_str(), nullptr, nullptr);
					if (buildRes == CL_SUCCESS) {
						if (usedCacheOut) *usedCacheOut = true;
						return prog;
					}
				}
			}
			if (cacheWarningOut) {
				*cacheWarningOut = "OpenCL 缓存加载失效，已自动回退为从源码重新编译: " + cachePath.string();
			}
		}
	}

	// Compile from source
	const char *srcPtr = source.c_str();
	const size_t srcLen = source.size();
	cl_int err = CL_SUCCESS;
	ProgramHandle program(clCreateProgramWithSource(ctx, 1, &srcPtr, &srcLen, &err));
	OpenCLException::throwIfError("clCreateProgramWithSource failed", err);

	const cl_int buildRes = clBuildProgram(program.get(), 1, &dev.deviceId, buildOptions.c_str(), nullptr, nullptr);
	if (buildRes != CL_SUCCESS) {
		const std::string log = getBuildLog(program.get(), dev.deviceId);
		throw OpenCLException("clBuildProgram failed:\n" + log, buildRes);
	}

	// Best-effort cache write (never fail the run if cache directory is read-only)
	if (useCache && !cachePath.empty()) {
		try {
			size_t binSize = 0;
			if (clGetProgramInfo(program.get(), CL_PROGRAM_BINARY_SIZES, sizeof(size_t), &binSize, nullptr) == CL_SUCCESS &&
			    binSize > 0) {
				std::vector<unsigned char> buf(binSize);
				unsigned char *ptrs[1] = {buf.data()};
				if (clGetProgramInfo(program.get(), CL_PROGRAM_BINARIES, sizeof(ptrs), ptrs, nullptr) == CL_SUCCESS) {
					std::error_code ec;
					if (cachePath.has_parent_path()) {
						std::filesystem::create_directories(cachePath.parent_path(), ec);
					}
					const std::filesystem::path tmpPath = cachePath.string() + ".tmp";
					std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
					if (out.is_open()) {
						out.write(reinterpret_cast<const char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
						out.close();
						if (out.good()) {
							std::filesystem::rename(tmpPath, cachePath, ec);
							if (ec) {
								std::filesystem::remove(tmpPath, ec);
							}
						}
					}
				}
			}
		} catch (...) {
			// Cache persistence is best-effort only
		}
	}

	return program;
}

uint64_t getEventDurationMicros(cl_event ev) {
	if (ev == nullptr) return 0;
	cl_ulong tStart = 0, tEnd = 0;
	if (clGetEventProfilingInfo(ev, CL_PROFILING_COMMAND_START, sizeof(tStart), &tStart, nullptr) != CL_SUCCESS ||
	    clGetEventProfilingInfo(ev, CL_PROFILING_COMMAND_END, sizeof(tEnd), &tEnd, nullptr) != CL_SUCCESS ||
	    tEnd < tStart) {
		return 0;
	}
	return static_cast<uint64_t>((tEnd - tStart) / 1000ULL);
}

} // namespace ocl

#endif /* TRON_NO_OPENCL */
