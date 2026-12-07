#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.1.1)
SET(CMAKE_CXX_STANDARD 11)

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfReaderServerTestd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfReaderServerTest)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -Wl,-rpath=. -O0")
SET(CMAKE_BUILD_TYPE "Release")
endif()

if(${BIT} STREQUAL "32")
    MESSAGE(STATUS "using 32bits (x86)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
elseif(${BIT} STREQUAL "64")
    MESSAGE(STATUS "using 64bits (x86_64)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m64")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m64")
elseif(${BIT} STREQUAL "arm32")
    MESSAGE(STATUS "using arm32 (armhf)")
    SET(CMAKE_C_COMPILER "arm-linux-gnueabihf-gcc")
    SET(CMAKE_CXX_COMPILER "arm-linux-gnueabihf-g++")
elseif(${BIT} STREQUAL "arm64")
    MESSAGE(STATUS "using arm64 (aarch64)")
    SET(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
    SET(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
else()
    MESSAGE(FATAL_ERROR "Unknown BIT value: ${BIT}. Please set BIT to '32', '64', 'arm32', or 'arm64'")
endif()

#建立项目
PROJECT(${PROJECT_NAME} VERSION 1.1)

#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/PdfReaderServerTest/PdfReaderServerTest"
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
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}${PROJECT_VERSION}")
#如果要生成静态链接库
#ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS})
#如果要生成动态链接库
#ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS})

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
IF(NOT WIN32 AND DEBUGRELEASE STREQUAL "release" AND EVERYLIBRARY MATCHES "[.](so([.][0-9]+)*|dylib)$")
    MESSAGE(FATAL_ERROR "Prepare the Release static SDK before building PdfReaderServerTest")
ENDIF()
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PROJECT_SOURCE_DIR}/../../../lib/${EVERYLIBRARY})
endforeach ()

TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerSignal.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerConfig.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerDispatcher.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerHelper.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerNetworkTask.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerPacket.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerCompletionSlot.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerState.cpp
    ../../PdfReaderServer/PdfReaderServer/PdfReaderServerWorkTask.cpp
)
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE ../../PdfReaderCore/PdfReaderCore/src)
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PdfReaderCored Accountd)
ELSEIF(NOT WIN32)
    # Release archives are linked together below; never prefer a same-name .so.
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PdfReaderCore Account)
ENDIF()

# Service registration proof stays in the server application, never in the client.
TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager/NetServerEnrollment.cpp")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager")
get_filename_component(netinterface_default_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(NET_INTERFACE_SDK_ROOT "${netinterface_default_sdk}" CACHE PATH "Native SDK prepared by before scripts")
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
    FOREACH(PDFREADER_STATIC_LIBRARY PdfReaderCore Account LogManager IntDateTime NetSender NetInterface NetChannel ProtoMessageManager Variant ProcessWork SharedMemory LockFreeMap LockFreeHashMap LockFreeQueue CTaskThreadManager Semaphore CorrespondParam CEncodeDecode CStringManager CSystem Compress CDump)
        TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${NET_INTERFACE_SDK_ROOT}/lib/lib${PDFREADER_STATIC_LIBRARY}.a")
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