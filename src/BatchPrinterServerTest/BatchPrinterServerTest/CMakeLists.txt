cmake_minimum_required(VERSION 3.15)
if(DEBUGRELEASE STREQUAL "debug")
    set(configuration Debug)
    set(target_name BatchPrinterServerTestd)
else()
    set(configuration Release)
    set(target_name BatchPrinterServerTest)
endif()
set(CMAKE_BUILD_TYPE "${configuration}" CACHE STRING "Prepared SDK configuration")
if(NOT BIT MATCHES "^(32|64|arm32|arm64)$")
    message(FATAL_ERROR "Set BIT to the prepared target ABI")
endif()
if(CMAKE_HOST_APPLE AND NOT CMAKE_TOOLCHAIN_FILE AND NOT CMAKE_OSX_ARCHITECTURES)
    if(BIT STREQUAL "arm64")
        set(CMAKE_OSX_ARCHITECTURES arm64)
    elseif(BIT STREQUAL "64")
        set(CMAKE_OSX_ARCHITECTURES x86_64)
    endif()
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_TOOLCHAIN_FILE)
    cmake_host_system_information(RESULT host_cpu QUERY OS_PLATFORM)
    string(TOLOWER "${host_cpu}" host_cpu)
    if(BIT MATCHES "^(32|64)$" AND host_cpu MATCHES "^(x86_64|amd64|i[3-6]86|x86)$")
        string(APPEND CMAKE_CXX_FLAGS_INIT " -m${BIT}")
    elseif(BIT STREQUAL "arm64" AND host_cpu MATCHES "^(arm64|aarch64)$")
        # Use the native compiler.
    elseif(BIT STREQUAL "arm32" AND host_cpu MATCHES "^(arm|armv[5-8].*)$")
        # Use the native compiler.
    else()
        if(BIT STREQUAL "arm64")
            set(triplet aarch64-linux-gnu)
            set(CMAKE_SYSTEM_PROCESSOR aarch64)
        elseif(BIT STREQUAL "arm32")
            set(triplet arm-linux-gnueabihf)
            set(CMAKE_SYSTEM_PROCESSOR arm)
        elseif(BIT STREQUAL "64")
            set(triplet x86_64-linux-gnu)
            set(CMAKE_SYSTEM_PROCESSOR x86_64)
        else()
            set(triplet i686-linux-gnu)
            set(CMAKE_SYSTEM_PROCESSOR i686)
        endif()
        if(NOT CMAKE_CXX_COMPILER)
            set(CMAKE_CXX_COMPILER "${triplet}-g++")
        endif()
        set(CMAKE_SYSTEM_NAME Linux)
    endif()
endif()
project(${target_name} VERSION 1.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(default_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(NET_INTERFACE_SDK_ROOT "${default_sdk}" CACHE PATH "Prepared target SDK")
set(EXECUTABLE_OUTPUT_PATH "${NET_INTERFACE_SDK_ROOT}/lib")
include_directories("${NET_INTERFACE_SDK_ROOT}/include")
link_directories("${NET_INTERFACE_SDK_ROOT}/lib")

#获取代码，在项目中，将所有代码都放在src文件夹中
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/ DIR_SRCS)
#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}${PROJECT_VERSION}")
#如果要生成静态链接库
#ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS})
#如果要生成动态链接库
#ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS})

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
IF(NOT WIN32 AND DEBUGRELEASE STREQUAL "release" AND EVERYLIBRARY MATCHES "[.](so([.][0-9]+)*|dylib)$")
    MESSAGE(FATAL_ERROR "Prepare the Release static SDK before building BatchPrinterServerTest")
ENDIF()
if(IS_ABSOLUTE "${EVERYLIBRARY}")
    target_link_libraries(${PROJECT_NAME} "${EVERYLIBRARY}")
else()
    target_link_libraries(${PROJECT_NAME} "${NET_INTERFACE_SDK_ROOT}/lib/${EVERYLIBRARY}")
endif()
endforeach ()

TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerSignal.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerConfig.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerDispatcher.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerHelper.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerNetworkTask.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerPacket.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerCompletionSlot.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerState.cpp
    ../../BatchPrinterServer/BatchPrinterServer/BatchPrinterServerWorkTask.cpp
)
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE ../../BatchPrinterCore/BatchPrinterCore/src)
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} BatchPrinterCored Accountd)
ELSEIF(NOT WIN32)
    # Release archives are linked together below; never prefer a same-name .so.
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} BatchPrinterCore Account)
ENDIF()

# Service registration proof stays in the server application, never in the client.
TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager/NetServerEnrollment.cpp")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager")
target_include_directories(${PROJECT_NAME} BEFORE PRIVATE "${NET_INTERFACE_SDK_ROOT}/include/mbedtls" "${NET_INTERFACE_SDK_ROOT}/include")
target_compile_definitions(${PROJECT_NAME} PRIVATE MBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h")
TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${NET_INTERFACE_SDK_ROOT}/lib/libmbedtlsstatic${BIT}.a")

# Gateway transport dependencies.
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} NetSenderd NetInterfaced CorrespondParamd CSystemd CStringManagerd CTaskThreadManagerd Semaphored)
ELSEIF(NOT WIN32)
    TARGET_COMPILE_DEFINITIONS(${PROJECT_NAME} PRIVATE STATIC_LIB)
    IF(NOT APPLE)
        TARGET_LINK_LIBRARIES(${PROJECT_NAME} "-Wl,--start-group")
    ENDIF()
    FOREACH(BATCHPRINTER_STATIC_LIBRARY BatchPrinterCore Account LogManager IntDateTime NetSender NetInterface NetChannel ProtoMessageManager Variant ProcessWork SharedMemory LockFreeMap LockFreeHashMap LockFreeQueue CTaskThreadManager Semaphore CorrespondParam CEncodeDecode CStringManager CSystem Compress CDump)
        TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${NET_INTERFACE_SDK_ROOT}/lib/lib${BATCHPRINTER_STATIC_LIBRARY}.a")
    ENDFOREACH()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME}
        "${NET_INTERFACE_SDK_ROOT}/lib/libprotobuf-litestatic${BIT}.a"
        "${NET_INTERFACE_SDK_ROOT}/lib/libmbedtlsstatic${BIT}.a"
        "${NET_INTERFACE_SDK_ROOT}/lib/libzstdstatic${BIT}.a")
    IF(NOT APPLE)
        TARGET_LINK_LIBRARIES(${PROJECT_NAME} "-Wl,--end-group" pthread ${CMAKE_DL_LIBS} rt)
    ENDIF()
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} NetSender NetInterface CorrespondParam CSystem CStringManager CTaskThreadManager Semaphore)
ENDIF()