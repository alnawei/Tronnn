cmake_minimum_required(VERSION 3.16)
project(TronAddressGen VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TRON_ENABLE_OPENCL "Enable OpenCL GPU/CPU compute backend" ON)
option(TRON_BUILD_TESTS "Build automated C++ test suite" ON)

find_package(Threads REQUIRED)

set(TRON_CORE_SOURCES
	CryptoSecure.cpp
	Secp256k1.cpp
	TronAddress.cpp
	KeyWorkflow.cpp
	Mode.cpp
	SpeedSample.cpp
	CpuSearcher.cpp
	SelfTest.cpp
	precomp.cpp
)

set(TRON_OPENCL_AVAILABLE OFF)
if(TRON_ENABLE_OPENCL)
	if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/opencl_x64-windows/include/CL/cl.h")
		set(TRON_OPENCL_AVAILABLE ON)
		set(TRON_OPENCL_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/opencl_x64-windows/include")
		set(TRON_OPENCL_LIBRARIES "${CMAKE_CURRENT_SOURCE_DIR}/opencl_x64-windows/lib/OpenCL.lib")
	else()
		find_package(OpenCL QUIET)
		if(OpenCL_FOUND)
			set(TRON_OPENCL_AVAILABLE ON)
		else()
			message(WARNING "OpenCL SDK not found; falling back to CPU-only build (TRON_NO_OPENCL).")
		endif()
	endif()
endif()

if(TRON_OPENCL_AVAILABLE)
	list(APPEND TRON_CORE_SOURCES OpenCLUtils.cpp Dispatcher.cpp)
endif()

add_library(tron_core STATIC ${TRON_CORE_SOURCES})
target_include_directories(tron_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tron_core PUBLIC Threads::Threads)

if(TRON_OPENCL_AVAILABLE)
	if(DEFINED TRON_OPENCL_INCLUDE_DIRS)
		target_include_directories(tron_core PUBLIC "${TRON_OPENCL_INCLUDE_DIRS}")
		target_link_libraries(tron_core PUBLIC "${TRON_OPENCL_LIBRARIES}")
	else()
		target_link_libraries(tron_core PUBLIC OpenCL::OpenCL)
	endif()
	target_compile_definitions(tron_core PUBLIC CL_TARGET_OPENCL_VERSION=300)
else()
	target_compile_definitions(tron_core PUBLIC TRON_NO_OPENCL)
endif()

if(WIN32)
	target_link_libraries(tron_core PUBLIC bcrypt)
	if(MSVC)
		target_compile_options(tron_core PUBLIC /utf-8 /W4 /wd4996)
	endif()
elseif(APPLE)
	find_library(SECURITY_FRAMEWORK Security REQUIRED)
	target_link_libraries(tron_core PUBLIC "${SECURITY_FRAMEWORK}")
	target_compile_options(tron_core PUBLIC -Wall -Wextra)
else()
	target_compile_options(tron_core PUBLIC -Wall -Wextra)
endif()

add_executable(TronAddressGen profanity.cpp)
target_link_libraries(TronAddressGen PRIVATE tron_core)

if(TRON_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_suite.cpp")
	enable_testing()
	add_executable(tron_tests tests/test_suite.cpp)
	target_link_libraries(tron_tests PRIVATE tron_core)

	# Optional third-party reference crypto libraries for independent cross-verification in tests
	find_package(PkgConfig QUIET)
	if(PkgConfig_FOUND)
		pkg_check_modules(SECP256K1 QUIET libsecp256k1)
		if(SECP256K1_FOUND)
			target_compile_definitions(tron_tests PRIVATE TRON_HAVE_LIBSECP256K1=1)
			target_include_directories(tron_tests PRIVATE ${SECP256K1_INCLUDE_DIRS})
			target_link_libraries(tron_tests PRIVATE ${SECP256K1_LIBRARIES})
		endif()
	endif()

	find_package(OpenSSL QUIET)
	if(OpenSSL_FOUND)
		target_compile_definitions(tron_tests PRIVATE TRON_HAVE_OPENSSL=1)
		target_link_libraries(tron_tests PRIVATE OpenSSL::Crypto)
	endif()

	add_test(NAME tron_cpp_unit_and_cross_verify COMMAND tron_tests)
	add_test(NAME tron_cli_selftest COMMAND TronAddressGen --self-test --device-type all)
endif()
