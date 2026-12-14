#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.15)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfReaderTestd)
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfReaderTest)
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
set(SDK_ROOT "${default_sdk}" CACHE PATH "Prepared target SDK")
set(EXECUTABLE_OUTPUT_PATH "${SDK_ROOT}/lib")
include_directories("${SDK_ROOT}/include")
link_directories("${SDK_ROOT}/lib")
include_directories("${PROJECT_SOURCE_DIR}/../../PdfReaderCore/PdfReaderCore/src")

SET(CMAKE_INCLUDE_CURRENT_DIR ON)

#添加QT库
SET(CMAKE_AUTOMOC ON)
SET(CMAKE_AUTORCC ON)
SET(CMAKE_AUTOUIC ON)

if(NOT Qt5_DIR)
    string(TOUPPER "${BIT}" kit_arch)
    list(PREPEND CMAKE_PREFIX_PATH "$ENV{QT5GCC${kit_arch}}")
endif()
find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml)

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
target_link_libraries(${PROJECT_NAME} Qt5::Widgets Qt5::Xml)

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
if(IS_ABSOLUTE "${EVERYLIBRARY}")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${EVERYLIBRARY}")
else()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${SDK_ROOT}/lib/${EVERYLIBRARY}")
endif()
endforeach ()
IF(WIN32)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} ole32 gdi32 uuid shell32)
ENDIF()
# Desktop UI uses the shared control and dialog libraries.
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PdfReaderCored QtControlsd DialogManagerd QssStringd CStringManagerd CSystemd LogManagerd CTaskThreadManagerd Semaphored)
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PdfReaderCore QtControls DialogManager QssString CStringManager CSystem LogManager CTaskThreadManager Semaphore)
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