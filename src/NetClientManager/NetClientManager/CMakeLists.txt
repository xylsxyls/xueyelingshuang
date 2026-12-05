cmake_minimum_required(VERSION 3.15)
if(BIT MATCHES "^wasm" OR DLLLIB STREQUAL "wasm" OR EMSCRIPTEN OR CMAKE_TOOLCHAIN_FILE MATCHES "Emscripten")
    message(FATAL_ERROR "Native desktop executable; build NetPeer for Wasm")
endif()

# version prepares dependencies; this CMake entry only builds the current executable targets.
if(NOT BIT MATCHES "^(32|64|arm32|arm64)$")
    message(FATAL_ERROR "Set BIT to 32, 64, arm32 or arm64")
endif()
if(DEBUGRELEASE STREQUAL "debug")
    set(native_configuration Debug)
elseif(DEBUGRELEASE STREQUAL "release")
    set(native_configuration Release)
else()
    message(FATAL_ERROR "Set DEBUGRELEASE to debug or release")
endif()
if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE STREQUAL native_configuration)
    message(FATAL_ERROR "CMAKE_BUILD_TYPE disagrees with DEBUGRELEASE; use a separate build directory")
endif()
set(CMAKE_BUILD_TYPE "${native_configuration}" CACHE STRING "Prepared SDK configuration" FORCE)
# Xcode also uses the one configuration of the separately prepared dependency SDK.
set(CMAKE_CONFIGURATION_TYPES "${native_configuration}" CACHE STRING "Prepared SDK configuration" FORCE)

set(NETSERVER_ABI_DEFINITIONS_ONLY TRUE)
include("${CMAKE_CURRENT_LIST_DIR}/../../NetServerManager/NetServerManager/CMakeLists.txt")
unset(NETSERVER_ABI_DEFINITIONS_ONLY)
netserver_select_desktop_abi()
if(CMAKE_HOST_WIN32 AND NOT CMAKE_TOOLCHAIN_FILE AND NOT CMAKE_SYSTEM_NAME)
    message(FATAL_ERROR "Windows uses before + rebuild or Visual Studio; native CMake is for other target platforms")
endif()
project(NetClientManager LANGUAGES C CXX)
set(NETSENDER_ABI_DEFINITIONS_ONLY TRUE)
include("${CMAKE_CURRENT_LIST_DIR}/../../NetSender/scripts/CMakeLists.txt")
unset(NETSENDER_ABI_DEFINITIONS_ONLY)
check_netsender_linux_arm_abi()
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|Darwin|iOS)$")
    message(FATAL_ERROR "Unsupported native CMake target; Windows uses rebuild or Visual Studio")
endif()
netserver_verify_desktop_abi()

get_filename_component(native_repository "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(native_default_sdk "${native_repository}")
if(DEFINED ENV{CLOUD_REBUILD_SDK_ROOT} AND NOT "$ENV{CLOUD_REBUILD_SDK_ROOT}" STREQUAL "")
    set(native_default_sdk "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
set(SDK_ROOT "${native_default_sdk}" CACHE PATH "Target SDK prepared by before/version")
get_filename_component(SDK_ROOT "${SDK_ROOT}" ABSOLUTE)

if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(FATAL_ERROR "Desktop gateway processes and IPC NetSender are not mobile targets; use NetWork or NetPeer")
endif()

add_executable(NetClientManager
    "NetClientManager.h"
    "NetClientManager.cpp"
    "NetClientGatewayConfiguration.cpp"
    "NetClientGatewayChild.cpp"
    "NetClientResourceConfig.cpp"
    "NetClientGateway.cpp"
    "NetClientGatewayTask.cpp"
    "NetClientOpaqueGateway.cpp"
    "NetClientOpaqueGatewayPeer.cpp"
    "NetClientGatewayLifetime.cpp"
)
set_target_properties(NetClientManager PROPERTIES OUTPUT_NAME NetClientManager1.1 RUNTIME_OUTPUT_DIRECTORY "${SDK_ROOT}/lib")
foreach(native_config DEBUG RELEASE)
    set_target_properties(NetClientManager PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${native_config} "${SDK_ROOT}/lib")
endforeach()
target_include_directories(NetClientManager PRIVATE "${SDK_ROOT}/include" "${SDK_ROOT}/include/libuv" "${SDK_ROOT}/include/protobuf" "${SDK_ROOT}/include/mbedtls")
target_compile_options(NetClientManager PRIVATE "$<$<CONFIG:Release>:-O2>" "$<$<CONFIG:Release>:-g>")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(NetClientManager PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
endif()
# CloudRebuild or the IDE supplies the existing dependency list; never build dependencies here.
# Standalone IDE builds resolve only libraries supplied by the selected SDK.
if(NOT LIBRARIESRELY)
    if(native_configuration STREQUAL "Debug")
        set(native_suffix d)
    else()
        set(native_suffix "")
    endif()
    set(native_packages NetWork NetSender NetPeer LibuvTcp NetInterface NetChannel ProcessWork SharedMemory
        CorrespondParam CTaskThreadManager Semaphore Compress ProtoMessageManager Variant CEncodeDecode
        CStringManager CSystem)
    if(DLLLIB STREQUAL "lib")
        set(native_prefix "${CMAKE_STATIC_LIBRARY_PREFIX}")
        set(native_extension "${CMAKE_STATIC_LIBRARY_SUFFIX}")
    elseif(DLLLIB STREQUAL "dll")
        set(native_prefix "${CMAKE_SHARED_LIBRARY_PREFIX}")
        set(native_extension "${CMAKE_SHARED_LIBRARY_SUFFIX}")
    else()
        message(FATAL_ERROR "Set DLLLIB to lib or dll for the prepared desktop SDK")
    endif()
    foreach(package IN LISTS native_packages)
        set(native_library "${SDK_ROOT}/lib/${native_prefix}${package}${native_suffix}${native_extension}")
        if(NOT EXISTS "${native_library}")
            message(FATAL_ERROR "Prepare ${native_library} for ${native_configuration}")
        endif()
        list(APPEND LIBRARIESRELY "${native_library}")
    endforeach()
    list(APPEND LIBRARIESRELY libuv.a libzstd.a libprotobuf-lite.a libmbedtls.a)
endif()
set(native_prepared_libraries)
foreach(native_dependency IN LISTS LIBRARIESRELY)
    if(NOT native_dependency)
        continue()
    endif()
    if(IS_ABSOLUTE "${native_dependency}")
        set(native_dependency_path "${native_dependency}")
    else()
        set(native_dependency_path "${SDK_ROOT}/lib/${native_dependency}")
    endif()
    if(NOT EXISTS "${native_dependency_path}" OR IS_DIRECTORY "${native_dependency_path}")
        message(FATAL_ERROR "Missing prepared dependency: ${native_dependency_path}; run before/version for this target first")
    endif()
    list(APPEND native_prepared_libraries "${native_dependency_path}")
endforeach()
if(native_prepared_libraries)
    if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
        target_link_libraries(NetClientManager PUBLIC "-Wl,--start-group" ${native_prepared_libraries} "-Wl,--end-group")
    else()
        target_link_libraries(NetClientManager PUBLIC ${native_prepared_libraries})
    endif()
endif()

find_package(Threads REQUIRED)
target_link_libraries(NetClientManager PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(NetClientManager PUBLIC rt)
    include("${CMAKE_CURRENT_LIST_DIR}/../../../common/linux/LinuxArmAtomics.cmake")
    target_linux_arm_atomics(NetClientManager PRIVATE)
endif()

if(APPLE)
    find_library(native_security Security)
    if(NOT native_security)
        message(FATAL_ERROR "Target Security framework is required")
    endif()
    target_link_libraries(NetClientManager PUBLIC "${native_security}")
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
        find_library(native_proc proc)
        if(NOT native_proc)
            message(FATAL_ERROR "Target macOS libproc is required")
        endif()
        target_link_libraries(NetClientManager PUBLIC "${native_proc}")
    endif()
endif()
# Guard owns the client process lifecycle on all desktop targets.
add_executable(NetClientManagerGuard
    "NetClientGuardEntry.cpp"
    "NetClientGuardCommand.cpp"
    "NetClientGatewaySupervisorProcess.cpp"
    "NetClientGatewayConfiguration.cpp"
    "NetClientResourceConfig.cpp"
    "NetClientGatewayLifetime.cpp"
)
set_target_properties(NetClientManagerGuard PROPERTIES OUTPUT_NAME NetClientManagerGuard1.1
    RUNTIME_OUTPUT_DIRECTORY "${SDK_ROOT}/lib")
foreach(native_config DEBUG RELEASE)
    set_target_properties(NetClientManagerGuard PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${native_config} "${SDK_ROOT}/lib")
endforeach()
target_include_directories(NetClientManagerGuard PRIVATE "${SDK_ROOT}/include" "${SDK_ROOT}/include/libuv"
    "${SDK_ROOT}/include/protobuf" "${SDK_ROOT}/include/mbedtls")
target_compile_options(NetClientManagerGuard PRIVATE "$<$<CONFIG:Release>:-O2>" "$<$<CONFIG:Release>:-g>")
get_target_property(native_guard_links NetClientManager LINK_LIBRARIES)
target_link_libraries(NetClientManagerGuard PRIVATE ${native_guard_links})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(NetClientManagerGuard PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    target_linux_arm_atomics(NetClientManagerGuard PRIVATE)
endif()
