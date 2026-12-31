#ifndef HPP_CLMEMORY
#define HPP_CLMEMORY

#ifndef TRON_NO_OPENCL

#include "OpenCLUtils.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

template <typename T>
class CLMemory {
public:
	// Wraps an external (non-owning) host pointer and allocates a matching OpenCL device buffer.
	CLMemory(
		cl_context clContext,
		cl_command_queue clQueue,
		cl_mem_flags flags,
		size_t sizeBytes,
		T *pExternalData,
		const std::string &name = "buffer")
		: m_clQueue(clQueue),
		  m_size(sizeBytes),
		  m_pData(pExternalData),
		  m_name(name) {
		allocateDeviceBuffer(clContext, flags);
	}

	// Allocates an RAII-owned host vector (unless noHostAllocation == true) and an OpenCL device buffer.
	CLMemory(
		cl_context clContext,
		cl_command_queue clQueue,
		cl_mem_flags flags,
		size_t count,
		bool noHostAllocation = false,
		const std::string &name = "buffer")
		: m_clQueue(clQueue),
		  m_size(sizeof(T) * count),
		  m_ownedHost(noHostAllocation ? 0 : count),
		  m_pData(noHostAllocation ? nullptr : m_ownedHost.data()),
		  m_name(name) {
		allocateDeviceBuffer(clContext, flags);
	}

	~CLMemory() noexcept = default; // m_clMem (ocl::MemHandle) and m_ownedHost auto-release via RAII

	CLMemory(const CLMemory &) = delete;
	CLMemory &operator=(const CLMemory &) = delete;

	static void setKernelArg(cl_kernel clKernel, cl_uint argIndex, const T &t) {
		const cl_int ret = clSetKernelArg(clKernel, argIndex, sizeof(T), static_cast<const void *>(&t));
		ocl::OpenCLException::throwIfError(
			"clSetKernelArg(scalar arg " + std::to_string(argIndex) + ") failed", ret);
	}

	void setKernelArg(cl_kernel clKernel, cl_uint argIndex) const {
		cl_mem mem = m_clMem.get();
		const cl_int ret = clSetKernelArg(clKernel, argIndex, sizeof(cl_mem), static_cast<const void *>(&mem));
		ocl::OpenCLException::throwIfError(
			"clSetKernelArg(" + m_name + ", arg " + std::to_string(argIndex) + ") failed", ret);
	}

	void read(bool bBlock, cl_event *pEvent = nullptr) const {
		if (m_pData == nullptr) {
			throw std::logic_error("CLMemory::read called on host-unallocated buffer: " + m_name);
		}
		const cl_bool block = bBlock ? CL_TRUE : CL_FALSE;
		const cl_int res = clEnqueueReadBuffer(m_clQueue, m_clMem.get(), block, 0, m_size, m_pData, 0, nullptr, pEvent);
		ocl::OpenCLException::throwIfError("clEnqueueReadBuffer(" + m_name + ") failed", res);
	}

	void write(bool bBlock, cl_event *pEvent = nullptr) const {
		if (m_pData == nullptr) {
			throw std::logic_error("CLMemory::write called on host-unallocated buffer: " + m_name);
		}
		const cl_bool block = bBlock ? CL_TRUE : CL_FALSE;
		const cl_int res = clEnqueueWriteBuffer(m_clQueue, m_clMem.get(), block, 0, m_size, m_pData, 0, nullptr, pEvent);
		ocl::OpenCLException::throwIfError("clEnqueueWriteBuffer(" + m_name + ") failed", res);
	}

	void writePartial(const void *src, size_t offsetBytes, size_t sizeBytes, bool bBlock, cl_event *pEvent = nullptr) const {
		if (offsetBytes + sizeBytes > m_size) {
			throw std::out_of_range("CLMemory::writePartial out of bounds on " + m_name);
		}
		const cl_bool block = bBlock ? CL_TRUE : CL_FALSE;
		const cl_int res = clEnqueueWriteBuffer(m_clQueue, m_clMem.get(), block, offsetBytes, sizeBytes, src, 0, nullptr, pEvent);
		ocl::OpenCLException::throwIfError("clEnqueueWriteBuffer(" + m_name + " partial) failed", res);
	}

	T *data() const noexcept { return m_pData; }
	T &operator[](size_t x) const { return m_pData[x]; }
	T *operator->() const noexcept { return m_pData; }
	T &operator*() const noexcept { return *m_pData; }
	size_t size() const noexcept { return m_size; }
	cl_mem handle() const noexcept { return m_clMem.get(); }

private:
	void allocateDeviceBuffer(cl_context clContext, cl_mem_flags flags) {
		if (m_size == 0) {
			throw std::invalid_argument("CLMemory cannot allocate 0-byte buffer: " + m_name);
		}
		cl_int err = CL_SUCCESS;
		cl_mem raw = clCreateBuffer(clContext, flags, m_size, nullptr, &err);
		ocl::OpenCLException::throwIfError(
			"clCreateBuffer(" + m_name + ", " + std::to_string(m_size) + " bytes) failed", err);
		if (raw == nullptr) {
			throw std::runtime_error("clCreateBuffer returned null for " + m_name);
		}
		m_clMem.reset(raw);
	}

	cl_command_queue m_clQueue;
	size_t m_size;
	std::vector<T> m_ownedHost;
	T *m_pData;
	std::string m_name;
	ocl::MemHandle m_clMem;
};

#endif /* TRON_NO_OPENCL */
#endif /* HPP_CLMEMORY */