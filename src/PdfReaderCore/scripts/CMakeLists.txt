#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.15)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfReaderCored)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfReaderCore)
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
PROJECT(${PROJECT_NAME})

#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/PdfReaderCore/scripts"
#SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/bin/)
if(NOT SDK_ROOT)
    get_filename_component(SDK_ROOT "${PROJECT_SOURCE_DIR}/../../.." ABSOLUTE)
endif()
SET(LIBRARY_OUTPUT_PATH "${SDK_ROOT}/lib")

#添加包含目录
INCLUDE_DIRECTORIES("${SDK_ROOT}/include")

#添加库目录
LINK_DIRECTORIES("${SDK_ROOT}/lib")

#获取代码，在项目中，将所有代码都放在src文件夹中
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/../PdfReaderCore/src/ DIR_SRCS)
#编译可执行程序
#ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})

if(${DLLLIB} STREQUAL "dll")
#如果要生成动态链接库
ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS})
elseif(${DLLLIB} STREQUAL "lib")
#如果要生成静态链接库
ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS})
endif()

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
IF(NOT EVERYLIBRARY MATCHES "^(lib)?(NetSender|NetWork|NetPeer|Account)d?[.](so|a|dylib|lib)([.].*)?$")
TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${SDK_ROOT}/lib/${EVERYLIBRARY}")
ENDIF()
endforeach ()

# The SDK/target owns the unified NetSender entry; consumers use matching Account.
SET(pdfreader_default_provider NetSender)
IF(NOT "$ENV{PDFREADER_SENDER_TARGET}" STREQUAL "")
    SET(pdfreader_default_provider "$ENV{PDFREADER_SENDER_TARGET}")
ENDIF()
SET(PDFREADER_SENDER_TARGET "${pdfreader_default_provider}" CACHE STRING "Prepared NetSender provider target")
IF(NOT PDFREADER_SENDER_TARGET MATCHES "^(NetSender|NetWork)$")
    MESSAGE(FATAL_ERROR "PdfReaderCore requires the prepared desktop or native threaded NetSender provider")
ENDIF()
IF(TARGET ${PDFREADER_SENDER_TARGET})
    TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} BEFORE PRIVATE
        $<TARGET_PROPERTY:${PDFREADER_SENDER_TARGET},INTERFACE_INCLUDE_DIRECTORIES>)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PDFREADER_SENDER_TARGET})
ELSEIF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PDFREADER_SENDER_TARGET}d)
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PDFREADER_SENDER_TARGET})
ENDIF()
IF(TARGET Account)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} Account)
ELSEIF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} Accountd)
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} Account)
ENDIF()