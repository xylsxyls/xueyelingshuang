#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME SplitViewerTestd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME SplitViewerTest)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O2 -g")
SET(CMAKE_BUILD_TYPE "Release")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../../props/SplitViewerLinux.cmake")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
        (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_SYSTEM_NAME AND NOT ANDROID))
    # An explicit toolchain selects its compiler when project() loads it.
    splitviewer_select_linux_compiler()
    if(NOT QT5_GCC)
        string(TOUPPER "${BIT}" sv_qt_bit)
        set(QT5_GCC "$ENV{QT5GCC${sv_qt_bit}}")
    endif()
elseif(${BIT} STREQUAL "32")
    MESSAGE(STATUS "using 32bits (x86)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
    SET(QT5_GCC "$ENV{QT5GCC32}")
elseif(${BIT} STREQUAL "64")
    MESSAGE(STATUS "using 64bits (x86_64)")
    if(NOT APPLE AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m64")
        SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m64")
    endif()
    SET(QT5_GCC "$ENV{QT5GCC64}")
elseif(${BIT} STREQUAL "arm32")
    MESSAGE(STATUS "using arm32 (armhf)")
    if(NOT CMAKE_TOOLCHAIN_FILE AND NOT APPLE AND NOT ANDROID)
    SET(CMAKE_C_COMPILER "arm-linux-gnueabihf-gcc")
    SET(CMAKE_CXX_COMPILER "arm-linux-gnueabihf-g++")
    endif()
elseif(${BIT} STREQUAL "arm64")
    MESSAGE(STATUS "using arm64 (aarch64)")
    if(NOT CMAKE_TOOLCHAIN_FILE AND NOT APPLE AND NOT ANDROID)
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
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/SplitViewerTest/SplitViewerTest"
SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)
#SET(LIBRARY_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../include/)
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../SplitViewerCore/SplitViewerCore/src/)

#添加库目录
LINK_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../lib/)

SET(CMAKE_INCLUDE_CURRENT_DIR ON)

#添加QT库
SET(CMAKE_AUTOMOC ON)
SET(CMAKE_AUTORCC ON)
SET(CMAKE_AUTOUIC ON)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
SET(Qt5_DIR "${QT5_GCC}/lib/cmake/Qt5")

INCLUDE_DIRECTORIES("${QT5_GCC}/include/")
endif()

#添加Qt依赖库
SET(QTRELY Widgets;Core;Gui;Test)
if(WIN32)
    list(APPEND QTRELY Network)
endif()

list(APPEND QTRELYLIST ${QTRELY})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(QT5_GCC)
        list(INSERT CMAKE_PREFIX_PATH 0 "${QT5_GCC}")
    endif()
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS ${QTRELYLIST})
else()
foreach (EVERYQTRELY ${QTRELYLIST})
SET(Qt5${EVERYQTRELY}_DIR "${QT5_GCC}/lib/cmake/Qt5${EVERYQTRELY}")
FIND_PACKAGE(Qt5${EVERYQTRELY} REQUIRED)
INCLUDE_DIRECTORIES("${QT5_GCC}/include/Qt${EVERYQTRELY}/")
endforeach ()
endif()

if(NOT DEFINED LIBRARIESRELY OR "${LIBRARIESRELY}" STREQUAL "")
if(DEBUGRELEASE STREQUAL "debug")
SET(CORE_SUFFIX d)
else()
SET(CORE_SUFFIX "")
endif()
SET(LIBRARIESRELY "${CMAKE_SHARED_LIBRARY_PREFIX}SplitViewerCore${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}LogManager${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}QtControls${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}DialogManager${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}QssString${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}CStringManager${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX};${CMAKE_SHARED_LIBRARY_PREFIX}CSystem${CORE_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX}")
endif()

#查找当前文件夹中的所有源代码文件，也可以通过Set命令将所有文件设置为一个变量
AUX_SOURCE_DIRECTORY("${PROJECT_SOURCE_DIR}/" DIR_SRCS)
#查找当前文件夹中所有的ui文件
FILE(GLOB UI_FILES "${PROJECT_SOURCE_DIR}/*.ui")
#转换UI文件
QT5_WRAP_UI(WRAP_FILES ${UI_FILES})
#设置qrc
SET(RCC_FILES "${PROJECT_SOURCE_DIR}/SplitViewerTest.qrc")

#编译可执行程序
SET(PRODUCT_UI ${PROJECT_SOURCE_DIR}/../../SplitViewer/SplitViewer)
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES}
    ${PRODUCT_UI}/SplitViewer.cpp ${PRODUCT_UI}/SplitViewer.h
    ${PRODUCT_UI}/SplitViewerAccountController.cpp
    ${PRODUCT_UI}/SplitViewerAccountTask.cpp
    ${PRODUCT_UI}/SplitViewerDeviceHelper.cpp
    ${PRODUCT_UI}/SplitViewerAccountDialogFactory.cpp
    ${PRODUCT_UI}/SplitViewerAccountDialogParam.cpp
    ${PRODUCT_UI}/SplitViewerAccountView.cpp
    ${PRODUCT_UI}/SplitViewerVideoLaunch.cpp
    ${PRODUCT_UI}/SplitViewerVideoRequest.cpp
    ${PRODUCT_UI}/SplitViewerVideoTarget.cpp
    ${PRODUCT_UI}/SplitViewerDocumentSnapshot.cpp
    ${PRODUCT_UI}/SplitViewerLogicTask.cpp
    ${PRODUCT_UI}/SplitViewerNativeClick.cpp
    ${PRODUCT_UI}/SplitViewerRetireTask.cpp
    ${PRODUCT_UI}/SplitViewerTaskContext.cpp
    ${PRODUCT_UI}/SplitViewerTaskLifecycleManager.cpp
    ${PRODUCT_UI}/SplitViewerTaskManager.cpp
    ${PRODUCT_UI}/SplitViewerWorkTask.cpp
    ${PRODUCT_UI}/SplitViewerCanvas.cpp
    ${PRODUCT_UI}/SplitViewerMediaManager.cpp ${PRODUCT_UI}/SplitViewerMediaManager.h
    ${PRODUCT_UI}/SplitViewerVideoSession.cpp ${PRODUCT_UI}/SplitViewerVideoSession.h
    ${PRODUCT_UI}/SplitViewerFileAssociationHelper.cpp
    ${PRODUCT_UI}/SplitViewerForeignWindowIdentity.cpp
    ${PRODUCT_UI}/SplitViewerForeignWindowHelper.cpp
    ${PRODUCT_UI}/SplitViewerX11.cpp
    ${PRODUCT_UI}/SplitViewerHitTestHelper.cpp
    ${PRODUCT_UI}/SplitViewerHit.cpp
    ${PRODUCT_UI}/SplitViewerIconHelper.cpp
    ${PRODUCT_UI}/SplitViewerImageHelper.cpp
    ${PRODUCT_UI}/SplitViewerLayoutHelper.cpp
    ${PRODUCT_UI}/SplitViewerNativeMouseManager.cpp
    ${PRODUCT_UI}/SplitViewerNativeHookTask.cpp
    ${PRODUCT_UI}/SplitViewerNativeMouseHelper.cpp
    ${PRODUCT_UI}/SplitViewerPlatform.cpp
    ${PRODUCT_UI}/SplitViewerProfileStore.cpp
    ${PRODUCT_UI}/SplitViewerRenderCache.cpp
    ${PRODUCT_UI}/SplitViewerRenderer.cpp
    ${PRODUCT_UI}/Config.cpp
    ${PRODUCT_UI}/SplitViewerFileDialogParam.cpp
    ${PRODUCT_UI}/SplitViewerFileDialogView.cpp
    ${PRODUCT_UI}/SplitViewerFileDialogFactory.cpp
    ${PRODUCT_UI}/SplitViewerAboutDialogParam.cpp
    ${PRODUCT_UI}/SplitViewerAboutDialogParam.h
    ${PRODUCT_UI}/SplitViewerAboutDialogView.cpp
    ${PRODUCT_UI}/SplitViewerAboutDialogView.h
    ${PRODUCT_UI}/SplitViewerAboutDialogFactory.cpp
    ${PRODUCT_UI}/SplitViewerAboutDialogFactory.h
    ${PRODUCT_UI}/SplitViewerAboutDialog.cpp
    ${PRODUCT_UI}/SplitViewerAboutDialog.h
    ${PRODUCT_UI}/SplitViewerDialogSession.cpp
    ${PRODUCT_UI}/SplitViewerDialogHelper.cpp)
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}1.1")
##如果要生成静态链接库
##ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
##如果要生成动态链接库
##ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
foreach (EVERYQTRELY ${QTRELYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} Qt5::${EVERYQTRELY})
endforeach ()

# Task dispatch is a direct dependency, including when callers override the older library list.
if(DEBUGRELEASE STREQUAL "debug")
    SET(SPLITVIEWER_TASK_SUFFIX d)
else()
    SET(SPLITVIEWER_TASK_SUFFIX "")
endif()
if(WIN32)
    LIST(APPEND LIBRARIESRELY "CTaskThreadManager${SPLITVIEWER_TASK_SUFFIX}.lib")
else()
    LIST(APPEND LIBRARIESRELY "${CMAKE_SHARED_LIBRARY_PREFIX}CTaskThreadManager${SPLITVIEWER_TASK_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX}")
endif()
LIST(REMOVE_DUPLICATES LIBRARIESRELY)
if(WIN32)
    LIST(APPEND LIBRARIESRELY "Semaphore${SPLITVIEWER_TASK_SUFFIX}.lib")
else()
    LIST(APPEND LIBRARIESRELY "${CMAKE_SHARED_LIBRARY_PREFIX}Semaphore${SPLITVIEWER_TASK_SUFFIX}${CMAKE_SHARED_LIBRARY_SUFFIX}")
endif()
FIND_PACKAGE(Threads REQUIRED)
TARGET_LINK_LIBRARIES(${PROJECT_NAME} Threads::Threads)

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PROJECT_SOURCE_DIR}/../../../lib/${EVERYLIBRARY})
endforeach ()

if(APPLE)
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "@loader_path")
elseif(UNIX)
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${PROJECT_NAME} xcb)
endif()
