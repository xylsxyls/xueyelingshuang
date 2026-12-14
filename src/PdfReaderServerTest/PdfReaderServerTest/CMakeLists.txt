#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.15)
SET(CMAKE_CXX_STANDARD 11)

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfReaderServerTestd)
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfReaderServerTest)
SET(CMAKE_BUILD_TYPE "Release")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../PdfReaderCore/scripts/PdfReaderLinux.cmake")
if(NOT BIT MATCHES "^(32|64|arm32|arm64)$")
    message(FATAL_ERROR "Set BIT to 32, 64, arm32 or arm64")
endif()
netserver_select_desktop_abi()

#建立项目
PROJECT(${PROJECT_NAME} VERSION 1.1)
pdfreader_check_linux_abi()

get_filename_component(default_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
if(DEFINED ENV{CLOUD_REBUILD_SDK_ROOT} AND NOT "$ENV{CLOUD_REBUILD_SDK_ROOT}" STREQUAL "")
    set(default_sdk "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
if(NET_INTERFACE_SDK_ROOT AND NOT SDK_ROOT)
    set(default_sdk "${NET_INTERFACE_SDK_ROOT}")
endif()
set(SDK_ROOT "${default_sdk}" CACHE PATH "Prepared target SDK")
set(EXECUTABLE_OUTPUT_PATH "${SDK_ROOT}/lib")
include_directories("${SDK_ROOT}/include" "${SDK_ROOT}/include/protobuf")
link_directories("${SDK_ROOT}/lib")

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
IF(NOT WIN32 AND DEBUGRELEASE STREQUAL "release" AND NOT EVERYLIBRARY MATCHES "(^|/)libpdfium[.]so$" AND EVERYLIBRARY MATCHES "[.](so([.][0-9]+)*|dylib)$")
    MESSAGE(FATAL_ERROR "Prepare the Release static SDK before building PdfReaderServerTest")
ENDIF()
if(IS_ABSOLUTE "${EVERYLIBRARY}")
    target_link_libraries(${PROJECT_NAME} PRIVATE "${EVERYLIBRARY}")
else()
    target_link_libraries(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/lib/${EVERYLIBRARY}")
endif()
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
    target_link_libraries(${PROJECT_NAME} PRIVATE PdfReaderCored Accountd)
ELSEIF(NOT WIN32)
    # Release archives are linked together below; never prefer a same-name .so.
ELSE()
    target_link_libraries(${PROJECT_NAME} PRIVATE PdfReaderCore Account)
ENDIF()

# Service registration proof stays in the server application, never in the client.
TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager/NetServerEnrollment.cpp")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/../../NetServerManager/NetServerManager")
# Gateway transport dependencies.
IF(DEBUGRELEASE STREQUAL "debug")
    target_link_libraries(${PROJECT_NAME} PRIVATE NetSenderd NetInterfaced CorrespondParamd CSystemd CStringManagerd CTaskThreadManagerd Semaphored)
ELSEIF(NOT WIN32)
    TARGET_COMPILE_DEFINITIONS(${PROJECT_NAME} PRIVATE STATIC_LIB)
    IF(NOT APPLE)
        target_link_libraries(${PROJECT_NAME} PRIVATE "-Wl,--start-group")
    ENDIF()
    FOREACH(PDFREADER_STATIC_LIBRARY PdfReaderCore PdfEngine Account LogManager IntDateTime NetSender NetInterface NetChannel ProtoMessageManager Variant ProcessWork SharedMemory LockFreeMap LockFreeHashMap LockFreeQueue CTaskThreadManager Semaphore CorrespondParam CEncodeDecode CStringManager CSystem Compress CDump)
        target_link_libraries(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/lib/lib${PDFREADER_STATIC_LIBRARY}.a")
    ENDFOREACH()
    target_link_libraries(${PROJECT_NAME} PRIVATE
        "${SDK_ROOT}/lib/libprotobuf-lite.a"
        "${SDK_ROOT}/lib/libmbedtls.a"
        "${SDK_ROOT}/lib/libzstd.a")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/lib/libpdfium.so")
    endif()
    IF(NOT APPLE)
        target_link_libraries(${PROJECT_NAME} PRIVATE "-Wl,--end-group" pthread ${CMAKE_DL_LIBS} rt)
    ENDIF()
ELSE()
    target_link_libraries(${PROJECT_NAME} PRIVATE NetSender NetInterface CorrespondParam CSystem CStringManager CTaskThreadManager Semaphore)
ENDIF()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(DEBUGRELEASE STREQUAL "debug")
        target_link_libraries(${PROJECT_NAME} PRIVATE ProcessWorkd CEncodeDecoded LockFreeQueued)
    endif()
    set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
    netsender_link_arm_atomics(${PROJECT_NAME} PRIVATE)
endif()
