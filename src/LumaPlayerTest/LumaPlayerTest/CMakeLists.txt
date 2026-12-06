#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME LumaPlayerTestd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME LumaPlayerTest)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -Wl,-rpath=. -O0")
SET(CMAKE_BUILD_TYPE "Release")
endif()

if(${BIT} STREQUAL "32")
    MESSAGE(STATUS "using 32bits (x86)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
    SET(QT5_GCC "$ENV{QT5GCC32}")
elseif(${BIT} STREQUAL "64")
    MESSAGE(STATUS "using 64bits (x86_64)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m64")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m64")
    SET(QT5_GCC "$ENV{QT5GCC64}")
elseif(${BIT} STREQUAL "arm32")
    MESSAGE(STATUS "using arm32 (armhf)")
    SET(QT5_GCC "$ENV{QT5GCCARM32}")
    SET(CMAKE_C_COMPILER "arm-linux-gnueabihf-gcc")
    SET(CMAKE_CXX_COMPILER "arm-linux-gnueabihf-g++")
elseif(${BIT} STREQUAL "arm64")
    MESSAGE(STATUS "using arm64 (aarch64)")
    SET(QT5_GCC "$ENV{QT5GCCARM64}")
    SET(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
    SET(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
else()
    MESSAGE(FATAL_ERROR "Unknown BIT value: ${BIT}. Please set BIT to '32', '64', 'arm32', or 'arm64'")
endif()

#建立项目
PROJECT(${PROJECT_NAME})

if(NOT SDK_ROOT)
    set(SDK_ROOT "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
if(NOT SDK_ROOT)
    get_filename_component(SDK_ROOT "${PROJECT_SOURCE_DIR}/../../.." ABSOLUTE)
endif()
get_filename_component(SDK_ROOT "${SDK_ROOT}" ABSOLUTE)


#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/LumaPlayerTest/LumaPlayerTest"
SET(EXECUTABLE_OUTPUT_PATH ${SDK_ROOT}/lib/)
#SET(LIBRARY_OUTPUT_PATH ${SDK_ROOT}/lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${SDK_ROOT}/include/)

#添加库目录
LINK_DIRECTORIES(${SDK_ROOT}/lib/)

SET(CMAKE_INCLUDE_CURRENT_DIR ON)

#添加QT库
SET(CMAKE_AUTOMOC ON)
SET(CMAKE_AUTORCC ON)
SET(CMAKE_AUTOUIC ON)

SET(Qt5_DIR "${QT5_GCC}/lib/cmake/Qt5")

INCLUDE_DIRECTORIES("${QT5_GCC}/include/")

#添加Qt依赖库
SET(QTRELY Widgets;Core;Gui;Multimedia;Qml;Quick)

list(APPEND QTRELYLIST ${QTRELY})
foreach (EVERYQTRELY ${QTRELYLIST})
SET(Qt5${EVERYQTRELY}_DIR "${QT5_GCC}/lib/cmake/Qt5${EVERYQTRELY}")
FIND_PACKAGE(Qt5${EVERYQTRELY})
INCLUDE_DIRECTORIES("${QT5_GCC}/include/Qt${EVERYQTRELY}/")
endforeach ()

#查找当前文件夹中的所有源代码文件，也可以通过Set命令将所有文件设置为一个变量
AUX_SOURCE_DIRECTORY("${PROJECT_SOURCE_DIR}/" DIR_SRCS)
#查找当前文件夹中所有的ui文件
FILE(GLOB UI_FILES "${PROJECT_SOURCE_DIR}/*.ui")
#转换UI文件
QT5_WRAP_UI(WRAP_FILES ${UI_FILES})
#设置qrc
SET(RCC_FILES "${PROJECT_SOURCE_DIR}/LumaPlayerTest.qrc")

#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES})
SET(LUMA_OUTPUT_NAME "${PROJECT_NAME}1.1")
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${LUMA_OUTPUT_NAME}")
##如果要生成静态链接库
##ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
##如果要生成动态链接库
##ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
foreach (EVERYQTRELY ${QTRELYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${QT5_GCC}/lib/libQt5${EVERYQTRELY}.so")
endforeach ()

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
IF(UNIX)
    SET(LUMAPLAYER_ACCOUNT_SUFFIX "")
    IF(DEBUGRELEASE STREQUAL "debug")
        SET(LUMAPLAYER_ACCOUNT_SUFFIX "d")
    ENDIF()
    IF(APPLE)
        LIST(APPEND LIBRARYLIST "libAccount${LUMAPLAYER_ACCOUNT_SUFFIX}.dylib" "libNetSender${LUMAPLAYER_ACCOUNT_SUFFIX}.dylib" "libNetInterface${LUMAPLAYER_ACCOUNT_SUFFIX}.dylib")
    ELSE()
        LIST(APPEND LIBRARYLIST "libAccount${LUMAPLAYER_ACCOUNT_SUFFIX}.so" "libNetSender${LUMAPLAYER_ACCOUNT_SUFFIX}.so" "libNetInterface${LUMAPLAYER_ACCOUNT_SUFFIX}.so")
    ENDIF()
    LIST(REMOVE_DUPLICATES LIBRARYLIST)
ENDIF()
foreach (EVERYLIBRARY ${LIBRARYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${SDK_ROOT}/lib/${EVERYLIBRARY})
endforeach ()

# Match the VS test target: exercise real player code, excluding its entry point.
GET_FILENAME_COMPONENT(LUMAPLAYER_SOURCE_DIR "${PROJECT_SOURCE_DIR}/../../LumaPlayer/LumaPlayer" ABSOLUTE)
FILE(GLOB LUMAPLAYER_TEST_SOURCES "${LUMAPLAYER_SOURCE_DIR}/*.cpp")
LIST(REMOVE_ITEM LUMAPLAYER_TEST_SOURCES "${LUMAPLAYER_SOURCE_DIR}/main.cpp")
TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${LUMAPLAYER_SOURCE_DIR}")
TARGET_SOURCES(${PROJECT_NAME} PRIVATE ${LUMAPLAYER_TEST_SOURCES}
    "${LUMAPLAYER_SOURCE_DIR}/LumaPlayer.h"
    "${LUMAPLAYER_SOURCE_DIR}/LumaPlayerLogicController.h"
    "${LUMAPLAYER_SOURCE_DIR}/LumaPlayer.qrc"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/MediaClock.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/PlayerEngineHelper.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokeTimeline.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokePcmTimeline.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokeRecordingTracks.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokeStorage.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokePcmProcessor.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokeMicrophoneControls.cpp"
    "${PROJECT_SOURCE_DIR}/../../LumaPlayerCore/LumaPlayerCore/src/KaraokeSpectrum.cpp")
TARGET_COMPILE_OPTIONS(${PROJECT_NAME} PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:-include>"
    "$<$<COMPILE_LANGUAGE:CXX>:${PROJECT_SOURCE_DIR}/TestGuiAccess.h>")

# 32-bit ARM may implement 64-bit atomics through the target libatomic.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND
    (BIT MATCHES "^arm" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|ARM|aarch64|AARCH64)"))
    target_link_libraries(${PROJECT_NAME} atomic)
endif()