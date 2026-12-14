#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME SplitViewerServerTestd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME SplitViewerServerTest)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O2 -g")
SET(CMAKE_BUILD_TYPE "Release")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../../props/SplitViewerLinux.cmake")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
        (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_SYSTEM_NAME AND NOT ANDROID))
    # An explicit toolchain selects its compiler when project() loads it.
    splitviewer_select_linux_compiler()
elseif(${BIT} STREQUAL "32")
    MESSAGE(STATUS "using 32bits (x86)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
elseif(${BIT} STREQUAL "64")
    MESSAGE(STATUS "using 64bits (x86_64)")
    if(NOT APPLE AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m64")
        SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m64")
    endif()
elseif(${BIT} STREQUAL "arm32")
    MESSAGE(STATUS "using arm32 (armhf)")
    if(NOT CMAKE_TOOLCHAIN_FILE)
        SET(CMAKE_C_COMPILER "arm-linux-gnueabihf-gcc")
        SET(CMAKE_CXX_COMPILER "arm-linux-gnueabihf-g++")
    endif()
elseif(${BIT} STREQUAL "arm64")
    MESSAGE(STATUS "using arm64 (aarch64)")
    if(NOT CMAKE_TOOLCHAIN_FILE)
        SET(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
        SET(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
    endif()
else()
    MESSAGE(FATAL_ERROR "Unknown BIT value: ${BIT}. Please set BIT to '32', '64', 'arm32', or 'arm64'")
endif()

#建立项目
PROJECT(${PROJECT_NAME})
splitviewer_check_linux_abi()

#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/SplitViewerServerTest/SplitViewerServerTest"
SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)
#SET(LIBRARY_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../include/)

#添加库目录
LINK_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../lib/)

#获取代码，在项目中，将所有代码都放在src文件夹中
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/ DIR_SRCS)
#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}1.1")
SET(SPLITVIEWER_SERVICE_SOURCE "${PROJECT_SOURCE_DIR}/../../SplitViewerServer/SplitViewerServer")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${SPLITVIEWER_SERVICE_SOURCE}")
TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    "${SPLITVIEWER_SERVICE_SOURCE}/Config.cpp"
    "${SPLITVIEWER_SERVICE_SOURCE}/SplitViewerServerRequest.cpp"
    "${SPLITVIEWER_SERVICE_SOURCE}/SplitViewerServerDispatchHelper.cpp"
    "${SPLITVIEWER_SERVICE_SOURCE}/SplitViewerServerDispatchTask.cpp")
TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager/NetServerEnrollment.cpp")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager")
# Consume the prepared static SDK; this application never compiles dependency projects.
if(NOT NETWORK_NATIVE_SDK_ROOT)
    SET(NETWORK_NATIVE_SDK_ROOT "${PROJECT_SOURCE_DIR}/../../..")
endif()
if(IS_DIRECTORY "${NETWORK_NATIVE_SDK_ROOT}/libs")
    SET(SPLITVIEWER_SERVICE_LIBRARY_DIR "${NETWORK_NATIVE_SDK_ROOT}/libs")
else()
    SET(SPLITVIEWER_SERVICE_LIBRARY_DIR "${NETWORK_NATIVE_SDK_ROOT}/lib")
endif()
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} BEFORE PRIVATE
    "${NETWORK_NATIVE_SDK_ROOT}/include/protobuf"
    "${NETWORK_NATIVE_SDK_ROOT}/include/mbedtls"
    "${NETWORK_NATIVE_SDK_ROOT}/include")
TARGET_COMPILE_DEFINITIONS(${PROJECT_NAME} PRIVATE STATIC_LIB MBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h")
if(DEBUGRELEASE STREQUAL "debug")
    SET(SPLITVIEWER_SERVICE_SUFFIX d)
else()
    SET(SPLITVIEWER_SERVICE_SUFFIX "")
endif()
# 选取同一 SDK、配置和位数的库，Linux 组链接处理静态库间的循环依赖。
set(service_archives)
if(LIBRARIESRELY)
    foreach(archive IN LISTS LIBRARIESRELY)
        if(NOT IS_ABSOLUTE "${archive}")
            set(archive "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/${archive}")
        endif()
        list(APPEND service_archives "${archive}")
    endforeach()
else()
    set(service_libraries NetSender NetInterface ProtoMessageManager Variant NetChannel
        Compress ProcessWork CTaskThreadManager SharedMemory LockFreeQueue LockFreeHashMap
        LockFreeMap Semaphore CEncodeDecode CSystem CStringManager CorrespondParam CDump)
    foreach(library IN LISTS service_libraries)
        list(APPEND service_archives "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}${library}${SPLITVIEWER_SERVICE_SUFFIX}${CMAKE_STATIC_LIBRARY_SUFFIX}")
    endforeach()
    if(MSVC)
        foreach(vendor libprotobuf-lite mbedtls zstd)
            list(APPEND service_archives "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/${vendor}${SPLITVIEWER_SERVICE_SUFFIX}.lib")
        endforeach()
    else()
        foreach(vendor protobuf-lite mbedtls zstd)
            set(archive "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/lib${vendor}.a")
            if(SPLITVIEWER_SERVICE_SUFFIX AND EXISTS "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/lib${vendor}d.a")
                set(archive "${SPLITVIEWER_SERVICE_LIBRARY_DIR}/lib${vendor}d.a")
            endif()
            list(APPEND service_archives "${archive}")
        endforeach()
    endif()
endif()
foreach(archive IN LISTS service_archives)
    if(NOT EXISTS "${archive}")
        message(FATAL_ERROR "Missing prepared dependency: ${archive}")
    endif()
endforeach()
find_package(Threads REQUIRED)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${PROJECT_NAME} -Wl,--start-group ${service_archives} -Wl,--end-group
        ${CMAKE_THREAD_LIBS_INIT} ${CMAKE_DL_LIBS} rt uuid atomic)
else()
    target_link_libraries(${PROJECT_NAME} ${service_archives} ${CMAKE_THREAD_LIBS_INIT} ${CMAKE_DL_LIBS})
    if(WIN32)
        target_link_libraries(${PROJECT_NAME} ws2_32 userenv iphlpapi psapi advapi32 bcrypt dbghelp crypt32 user32)
    endif()
endif()
