#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.1.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfEngined)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfEngine)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -Wl,-rpath=. -O0")
SET(CMAKE_BUILD_TYPE "Release")
endif()

if(CMAKE_TOOLCHAIN_FILE)
    # The supplied NDK, Apple or Linux toolchain owns the target compiler and flags.
elseif(CMAKE_HOST_APPLE OR CMAKE_SYSTEM_NAME MATCHES "^(Darwin|iOS)$")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        if(BIT STREQUAL "arm64")
            set(CMAKE_OSX_ARCHITECTURES arm64)
        else()
            set(CMAKE_OSX_ARCHITECTURES x86_64)
        endif()
    endif()
elseif(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|arm|ARM)" AND BIT MATCHES "^arm")
    # Use the compiler installed on the native Linux ARM host.
elseif(${BIT} STREQUAL "32")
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
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/PdfEngine/scripts"
#SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/bin/)
get_filename_component(pdfengine_repository "${PROJECT_SOURCE_DIR}/../../.." ABSOLUTE)
set(SDK_ROOT "${pdfengine_repository}" CACHE PATH "Prepared target SDK")
SET(LIBRARY_OUTPUT_PATH "${SDK_ROOT}/lib")

#添加包含目录
INCLUDE_DIRECTORIES("${SDK_ROOT}/include")

#添加库目录
LINK_DIRECTORIES("${SDK_ROOT}/lib")

#获取代码，在项目中，将所有代码都放在src文件夹中
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/../PdfEngine/src/ DIR_SRCS)
AUX_SOURCE_DIRECTORY(${PROJECT_SOURCE_DIR}/../PdfEngine/internal/ DIR_INTERNAL_SRCS)
#编译可执行程序
#ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})

if(${DLLLIB} STREQUAL "dll")
#如果要生成动态链接库
ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS} ${DIR_INTERNAL_SRCS})
elseif(${DLLLIB} STREQUAL "lib")
#如果要生成静态链接库
ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS} ${DIR_INTERNAL_SRCS})
endif()

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
if(IS_ABSOLUTE "${EVERYLIBRARY}")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${EVERYLIBRARY}")
else()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${SDK_ROOT}/lib/${EVERYLIBRARY}")
endif()
endforeach ()

# Windows packaging keeps using tools/thirdparty.sh. Other ABIs can provide their own PDFium build.
set(PDFIUM_LIBRARY "$ENV{PDFIUM_LIBRARY}" CACHE FILEPATH "Target-architecture PDFium library")
if(PDFIUM_LIBRARY)
    if(NOT EXISTS "${PDFIUM_LIBRARY}")
        message(FATAL_ERROR "PDFIUM_LIBRARY does not exist: ${PDFIUM_LIBRARY}")
    endif()
    target_link_libraries(${PROJECT_NAME} "${PDFIUM_LIBRARY}")
elseif(EXISTS "${SDK_ROOT}/lib/libpdfiumstatic${BIT}.a")
    target_link_libraries(${PROJECT_NAME} "${SDK_ROOT}/lib/libpdfiumstatic${BIT}.a")
elseif(EXISTS "${SDK_ROOT}/lib/libpdfium.so")
    target_link_libraries(${PROJECT_NAME} "${SDK_ROOT}/lib/libpdfium.so")
elseif(EXISTS "${SDK_ROOT}/lib/libpdfium.dylib")
    target_link_libraries(${PROJECT_NAME} "${SDK_ROOT}/lib/libpdfium.dylib")
endif()
