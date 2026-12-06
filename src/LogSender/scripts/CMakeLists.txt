#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.1.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME LogSenderd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME LogSender)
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
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/LogSender/scripts"
#SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/bin/)
set(SDK_ROOT "${PROJECT_SOURCE_DIR}/../../..")
if(DEFINED ENV{CLOUD_REBUILD_SDK_ROOT} AND NOT "$ENV{CLOUD_REBUILD_SDK_ROOT}" STREQUAL "")
    set(SDK_ROOT "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
SET(LIBRARY_OUTPUT_PATH "${SDK_ROOT}/lib")

#添加包含目录
INCLUDE_DIRECTORIES("${SDK_ROOT}/include")

#添加库目录


#获取代码，在项目中，将所有代码都放在src文件夹中
SET(DIR_SRCS ../LogSender/src/LogSender.cpp ../LogSender/src/LogTestMessage.pb.cc)
#编译可执行程序
#ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS})

if(${DLLLIB} STREQUAL "dll")
#如果要生成动态链接库
ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS})
elseif(${DLLLIB} STREQUAL "lib")
#如果要生成静态链接库
ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS})
endif()

if(NOT LIBRARIESRELY)
    if(DEBUGRELEASE STREQUAL "debug")
        set(native_suffix d)
    endif()
    if(DLLLIB STREQUAL "dll")
        set(native_extension "${CMAKE_SHARED_LIBRARY_SUFFIX}")
    else()
        set(native_extension "${CMAKE_STATIC_LIBRARY_SUFFIX}")
    endif()
    foreach(package ProcessWork ProtoMessageManager IntDateTime CorrespondParam CTaskThreadManager
        SharedMemory LockFreeMap LockFreeHashMap LockFreeQueue Semaphore Variant CStringManager CSystem)
        list(APPEND LIBRARIESRELY "lib${package}${native_suffix}${native_extension}")
    endforeach()
    list(APPEND LIBRARIESRELY libprotobuf-lite.a)
endif()
foreach(dependency IN LISTS LIBRARIESRELY)
    if(IS_ABSOLUTE "${dependency}")
        list(APPEND prepared_libraries "${dependency}")
    else()
        list(APPEND prepared_libraries "${SDK_ROOT}/lib/${dependency}")
    endif()
endforeach()
target_include_directories(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/include/protobuf")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${PROJECT_NAME} "-Wl,--start-group" ${prepared_libraries} "-Wl,--end-group" dl atomic)
else()
    target_link_libraries(${PROJECT_NAME} ${prepared_libraries})
endif()