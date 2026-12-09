#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.1.1)
SET(CMAKE_CXX_STANDARD 11)

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME CookServerd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME CookServer)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -Wl,-rpath=. -O2")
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
PROJECT(${PROJECT_NAME})

#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/CookServer/CookServer"
SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)
#SET(LIBRARY_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../include/)

#添加库目录
LINK_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../lib/)

#获取代码，在项目中，将所有代码都放在src文件夹中
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/ DIR_SRCS)
#编译可执行程序
# The business target must exclude the independent HTTP entry and network host.
list(REMOVE_ITEM DIR_SRCS
    "${CMAKE_CURRENT_SOURCE_DIR}/CookHttpServer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CookVideoHttpServer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CookVideoHttpProtocol.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CookVideoHttpNetworkTask.cpp")
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
#如果要生成静态链接库
#ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS})
#如果要生成动态链接库
#ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS})

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PROJECT_SOURCE_DIR}/../../../lib/${EVERYLIBRARY})
endforeach ()

# 网关服务桥接显式链接公开库，STATIC_LIB不会替调用方自动选择NetInterface。
if(${DEBUGRELEASE} STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} NetInterfaced NetWorkd NetPeerd NetSenderd)
else()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} NetInterface NetWork NetPeer NetSender)
endif()

if (WIN32)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} bcrypt gdiplus)
else ()
    find_package(OpenSSL REQUIRED)
    INCLUDE_DIRECTORIES(${OPENSSL_INCLUDE_DIR})
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${OPENSSL_LIBRARIES} avformat avcodec avutil)
endif ()

# Server-only proof provider is never linked into the public client SDK.
target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../NetServerManager/NetServerManager/NetServerEnrollment.cpp")
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../NetServerManager/NetServerManager")
get_filename_component(netinterface_default_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(NET_INTERFACE_SDK_ROOT "${netinterface_default_sdk}" CACHE PATH "Native SDK prepared by before scripts")
target_include_directories(${PROJECT_NAME} BEFORE PRIVATE "${NET_INTERFACE_SDK_ROOT}/include/mbedtls" "${NET_INTERFACE_SDK_ROOT}/include")
target_compile_definitions(${PROJECT_NAME} PRIVATE MBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h")
target_link_libraries(${PROJECT_NAME} "${NET_INTERFACE_SDK_ROOT}/lib/libmbedtls.a")

# One build entry generates both executables; source lists remain explicit.
set(COOK_SERVER_VERSION "1.1")
if(${DEBUGRELEASE} STREQUAL "release")
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "CookServer${COOK_SERVER_VERSION}")
endif()
# Independent media executable: explicit shared sources, no business/database host.
add_executable(CookHttpServer
    CookHttpServer.cpp CookVideoHttpServer.cpp CookVideoHttpProtocol.cpp
    CookVideoHttpNetworkTask.cpp CookVoiceService.cpp CookVoiceServiceState.cpp
    CookWindowsVoiceSelector.cpp CookVoiceApi.cpp CookMediaTickets.cpp CookMediaLease.cpp CookMediaDiagnostics.cpp
    CookVoiceProcessManager.cpp CookVoiceProcessTask.cpp CookProcessMemory.cpp Config.cpp CookHelper.cpp
    CookResourcePaths.cpp CookServerText.cpp)
target_include_directories(CookHttpServer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../../include" "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/libuv/include")
target_compile_definitions(CookHttpServer PRIVATE STATIC_LIB WIN32_LEAN_AND_MEAN NOMINMAX)
set_target_properties(CookHttpServer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../../../lib")
if(DEBUGRELEASE STREQUAL "debug")
    set(COOK_MEDIA_SUFFIX d)
    set_target_properties(CookHttpServer PROPERTIES OUTPUT_NAME CookHttpServerd)
else()
    set(COOK_MEDIA_SUFFIX "")
    set_target_properties(CookHttpServer PROPERTIES OUTPUT_NAME "CookHttpServer${COOK_SERVER_VERSION}")
endif()
if(BIT STREQUAL "32" AND NOT MSVC)
    set_target_properties(CookHttpServer PROPERTIES COMPILE_FLAGS "-m32" LINK_FLAGS "-m32")
elseif(BIT STREQUAL "64" AND NOT MSVC)
    set_target_properties(CookHttpServer PROPERTIES COMPILE_FLAGS "-m64" LINK_FLAGS "-m64")
endif()
foreach(COOK_MEDIA_LIBRARY Cini CStringManager CSystem CTaskThreadManager Semaphore SharedMemory
    LockFreeQueue LockFreeMap LockFreeHashMap ProcessWork CorrespondParam Compress CDump IntDateTime
    LogManager RapidJsonCpp HttpService NetSender NetWork NetPeer NetInterface LibuvTcp)
    target_link_libraries(CookHttpServer "${COOK_MEDIA_LIBRARY}${COOK_MEDIA_SUFFIX}")
endforeach()
if(WIN32)
    target_compile_definitions(CookHttpServer PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(CookHttpServer ws2_32 advapi32 user32 userenv iphlpapi psapi dbghelp bcrypt ole32 sapi)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(CookHttpServer ${CMAKE_THREAD_LIBS_INIT})
endif()
get_filename_component(netinterface_default_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(NET_INTERFACE_SDK_ROOT "${netinterface_default_sdk}" CACHE PATH "Native SDK prepared by before scripts")
target_include_directories(CookHttpServer BEFORE PRIVATE "${NET_INTERFACE_SDK_ROOT}/include/mbedtls" "${NET_INTERFACE_SDK_ROOT}/include")
target_compile_definitions(CookHttpServer PRIVATE MBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h")
target_link_libraries(CookHttpServer "${NET_INTERFACE_SDK_ROOT}/lib/libmbedtls.a" "ProtoMessageManager${COOK_MEDIA_SUFFIX}")
foreach(COOK_MEDIA_LIBRARY ${LIBRARIESRELY})
    target_link_libraries(CookHttpServer "${CMAKE_CURRENT_SOURCE_DIR}/../../../lib/${COOK_MEDIA_LIBRARY}")
endforeach()
