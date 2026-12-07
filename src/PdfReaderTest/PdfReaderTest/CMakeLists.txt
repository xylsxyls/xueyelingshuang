#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfReaderTestd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfReaderTest)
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
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/PdfReaderTest/PdfReaderTest"
SET(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)
#SET(LIBRARY_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/../../../lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../include/)
INCLUDE_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../PdfReaderCore/PdfReaderCore/src/)

#添加库目录
LINK_DIRECTORIES(${PROJECT_SOURCE_DIR}/../../../lib/)

SET(CMAKE_INCLUDE_CURRENT_DIR ON)

#添加QT库
SET(CMAKE_AUTOMOC ON)
SET(CMAKE_AUTORCC ON)
SET(CMAKE_AUTOUIC ON)

SET(Qt5_DIR "${QT5_GCC}/lib/cmake/Qt5")

INCLUDE_DIRECTORIES("${QT5_GCC}/include/")

#添加Qt依赖库
SET(QTRELY Widgets;Core;Gui;Qml;Quick)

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
SET(RCC_FILES "${PROJECT_SOURCE_DIR}/PdfReaderTest.qrc")

#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES}
    ../../PdfReader/PdfReader/PdfReader.cpp
    ../../PdfReader/PdfReader/PdfReaderEmptyState.cpp
    ../../PdfReader/PdfReader/PdfReaderCoreBridge.cpp
    ../../PdfReader/PdfReader/Config.cpp
    ../../PdfReader/PdfReader/Config.h
    ../../PdfReader/PdfReader/PdfReaderThumbnailList.cpp
    ../../PdfReader/PdfReader/PdfReaderThumbnailList.h
    ../../PdfReader/PdfReader/PdfReaderThumbnailDelegate.cpp
    ../../PdfReader/PdfReader/PdfReaderThumbnailDelegate.h
    ../../PdfReader/PdfReader/PdfReaderIconHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderIconHelper.h
    ../../PdfReader/PdfReader/PdfReaderFileHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderDialog.cpp
    ../../PdfReader/PdfReader/PdfReaderDialog.h
    ../../PdfReader/PdfReader/PdfReaderDialogView.cpp
    ../../PdfReader/PdfReader/PdfReaderDialogFactory.cpp
    ../../PdfReader/PdfReader/PdfReaderControlHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderDialogHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderDialogRuntime.cpp
    ../../PdfReader/PdfReader/PdfReader.h
    ../../PdfReader/PdfReader/PdfReaderEmptyState.h)
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}${PROJECT_VERSION}")
##如果要生成静态链接库
##ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
##如果要生成动态链接库
##ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
foreach (EVERYQTRELY ${QTRELYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} Qt5::${EVERYQTRELY})
endforeach ()

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${PROJECT_SOURCE_DIR}/../../../lib/${EVERYLIBRARY})
endforeach ()
IF(WIN32)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ole32 gdi32 uuid shell32)
ENDIF()
# Desktop UI uses the shared control and dialog libraries.
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} QtControlsd DialogManagerd QssStringd CStringManagerd CSystemd LogManagerd CTaskThreadManagerd Semaphored)
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} QtControls DialogManager QssString CStringManager CSystem LogManager CTaskThreadManager Semaphore)
ENDIF()

TARGET_SOURCES(${PROJECT_NAME} PRIVATE PdfReaderTestConfigGuard.cpp PdfReaderTestConfigGuard.h)

TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    ../../PdfReader/PdfReader/PdfReaderDialogParam.cpp
)

TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    ../../PdfReader/PdfReader/PdfReaderTask.h
    ../../PdfReader/PdfReader/PdfReaderTask.cpp
    ../../PdfReader/PdfReader/PdfReaderTaskManager.h
    ../../PdfReader/PdfReader/PdfReaderTaskManager.cpp
    ../../PdfReader/PdfReader/PdfReaderRequest.h
    ../../PdfReader/PdfReader/PdfReaderRequest.cpp
    ../../PdfReader/PdfReader/PdfReaderResult.h
    ../../PdfReader/PdfReader/PdfReaderResult.cpp
    ../../PdfReader/PdfReader/PdfReaderSessionState.h
    ../../PdfReader/PdfReader/PdfReaderSessionState.cpp
    ../../PdfReader/PdfReader/PdfReaderSession.h
    ../../PdfReader/PdfReader/PdfReaderSession.cpp
)

TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    PdfReaderTestWorkerGate.h
    PdfReaderTestWorkerGate.cpp
    PdfReaderTestModalGuard.h
    PdfReaderTestModalGuard.cpp
    PdfReaderReviewTests.h
    PdfReaderReviewTests.cpp
)

TARGET_SOURCES(${PROJECT_NAME} PRIVATE PdfReaderDragTests.cpp)
TARGET_SOURCES(${PROJECT_NAME} PRIVATE ../../PdfReader/PdfReader/PdfReaderLogHelper.cpp)

# Share the production account UI; test-only code is discovered above.
TARGET_SOURCES(${PROJECT_NAME} PRIVATE
    ../../PdfReader/PdfReader/PdfReaderAccountBridge.cpp
    ../../PdfReader/PdfReader/PdfReaderAccountBridge.h
    ../../PdfReader/PdfReader/PdfReaderAccountPlatformHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderAccountPlatformHelper.h
    ../../PdfReader/PdfReader/PdfReaderAccountUiHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderAccountUiHelper.h
    ../../PdfReader/PdfReader/PdfReaderAccountDialogParam.cpp
    ../../PdfReader/PdfReader/PdfReaderAccountDialogParam.h
    ../../PdfReader/PdfReader/PdfReaderAccountView.cpp
    ../../PdfReader/PdfReader/PdfReaderAccountView.h
    ../../PdfReader/PdfReader/PdfReaderTitleBar.cpp
    ../../PdfReader/PdfReader/PdfReaderTitleBar.h
    ../../PdfReader/PdfReader/PdfReaderWindowFrameHelper.cpp
    ../../PdfReader/PdfReader/PdfReaderWindowFrameHelper.h
)