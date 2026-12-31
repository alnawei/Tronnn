cmake_minimum_required(VERSION 3.16)
project(TronAddressGen VERSION 2.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TRON_ENABLE_OPENCL "Enable OpenCL GPU/CPU compute backend" ON)
option(TRON_BUILD_GUI "Build Qt 6 Widgets desktop GUI application" ON)
option(TRON_BUILD_TESTS "Build automated C++ and GUI test suites" ON)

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
	if(MSVC)
		# Delay-load OpenCL.dll on Windows so the desktop GUI launches cleanly even on
		# fresh machines lacking GPU drivers, showing a clear diagnostic instead of an OS DLL crash!
		target_link_libraries(tron_core PUBLIC delayimp)
		target_link_options(tron_core INTERFACE /DELAYLOAD:OpenCL.dll)
	endif()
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

# Detect Qt 6 Widgets (strictly Core/Gui/Widgets ONLY - NEVER Qt6::Network!)
set(TRON_GUI_AVAILABLE OFF)
if(TRON_BUILD_GUI)
	find_package(Qt6 COMPONENTS Widgets QUIET)
	if(Qt6Widgets_FOUND)
		set(TRON_GUI_AVAILABLE ON)
	else()
		message(STATUS "Qt6 Widgets not found; building CLI target only (set Qt6_DIR or CMAKE_PREFIX_PATH to enable GUI).")
	endif()
endif()

if(TRON_GUI_AVAILABLE)
	# Keep full CLI binary alongside GUI desktop app for automation, scripting, and advanced users
	add_executable(TronAddressGen-cli profanity.cpp)
	target_link_libraries(TronAddressGen-cli PRIVATE tron_core)
	set(TRON_CLI_TARGET TronAddressGen-cli)

	set(CMAKE_AUTOMOC ON)
	set(TRON_GUI_CORE_SOURCES
		gui/SearchController.hpp
		gui/SearchController.cpp
		gui/Dialogs.hpp
		gui/Dialogs.cpp
		gui/MainWindow.hpp
		gui/MainWindow.cpp
	)
	add_library(tron_gui_lib STATIC ${TRON_GUI_CORE_SOURCES})
	target_include_directories(tron_gui_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/gui")
	target_link_libraries(tron_gui_lib PUBLIC tron_core Qt6::Widgets)

	set(TRON_GUI_ENTRY_SOURCES gui/main_gui.cpp)
	if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/TronAddressGen.rc")
		list(APPEND TRON_GUI_ENTRY_SOURCES resources/TronAddressGen.rc)
	endif()
	if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/TronAddressGen.manifest")
		list(APPEND TRON_GUI_ENTRY_SOURCES resources/TronAddressGen.manifest)
	endif()

	add_executable(TronAddressGen WIN32 ${TRON_GUI_ENTRY_SOURCES})
	target_link_libraries(TronAddressGen PRIVATE tron_gui_lib)
	if(MSVC)
		# Keep standard int main() entry point for WIN32 GUI subsystem
		target_link_options(TronAddressGen PRIVATE /ENTRY:mainCRTStartup)
	endif()
else()
	add_executable(TronAddressGen profanity.cpp)
	target_link_libraries(TronAddressGen PRIVATE tron_core)
	set(TRON_CLI_TARGET TronAddressGen)
endif()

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
	add_test(NAME tron_cli_selftest COMMAND ${TRON_CLI_TARGET} --self-test --device-type all)

	if(TRON_GUI_AVAILABLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_gui.cpp")
		find_package(Qt6 COMPONENTS Test QUIET)
		if(Qt6Test_FOUND)
			add_executable(tron_gui_tests tests/test_gui.cpp)
			target_link_libraries(tron_gui_tests PRIVATE tron_gui_lib Qt6::Test)
			add_test(NAME tron_gui_automated_tests COMMAND tron_gui_tests)
			if(UNIX AND NOT APPLE)
				set_tests_properties(tron_gui_automated_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
			endif()
		endif()
	endif()
endif()
