cmake_minimum_required(VERSION 3.15)
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED QT_DEPLOY_PROJECT)
    file(WRITE "${QT_DEPLOY_PROJECT}" [==[
APP_SOURCE = $$(QT_APP_SOURCE)
TEMPLATE = app
TARGET = SplitViewer
VERSION = 1.1
QT += widgets xml
CONFIG += release c++11
CONFIG -= debug debug_and_release
DEFINES += STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF
work = $$(SPLITVIEWER_BUILD)
sdk = $$(SPLITVIEWER_VENDOR_SDK)
isEmpty(work)|isEmpty(sdk): error(Run common/SplitViewer/setup.sh to prepare dependencies)
INCLUDEPATH += "$$work/components/include" "$$sdk/include" "$$sdk/include/protobuf" "$$sdk/include/mbedtls"
# Qt 5.5 generates the platform launcher, bundle and deployment metadata.
SOURCES += "$$APP_SOURCE/main.cpp"
archive = "$$work/kit-lib/libSplitViewerObjects.a"
macx: LIBS += -Wl,-force_load,$$shell_quote($$archive)
else: LIBS += -Wl,--whole-archive "$$archive" -Wl,--no-whole-archive
include("$$work/components/dependencies.pri")
LIBS += -L"$$sdk/lib" -lprotobuf-lite -lzstd -lmbedtls
for(component, $$list(mbedx509 mbedcrypto everest p256m)) {
    exists($$sdk/lib/lib$${component}.a): LIBS += -l$$component
}
unix:!macx {
    for(module, $$list(Core Gui Widgets Xml)) {
        QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get]/Qt$$module)
    }
    QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get])
    LIBS += -ldl -latomic
}
linux:!android {
    equals(QT_ARCH, i386) {
        QMAKE_CXXFLAGS *= -m32
        QMAKE_CFLAGS *= -m32
        QMAKE_LFLAGS *= -m32
    }
    # The Qt 5.5 desktop kit also runs on installations with only the GL runtime.
    QMAKE_LIBS_OPENGL ~= s/^-lGL$/-l:libGL.so.1/
    LIBS += -lpthread -lrt -lxcb
}
macx:!ios {
    ICON = $$work/SplitViewer.icns
    LIBS += -lproc
}
macx {
    QMAKE_INFO_PLIST = $$work/Info.plist.in
    QMAKE_TARGET_BUNDLE_PREFIX = org.splitviewer
    LIBS += -framework CoreFoundation -framework Security
}
android|ios {
    DEFINES += SPLITVIEWER_MOBILE_ACCOUNT SPLITVIEWER_IN_PROCESS_GATEWAY
}
android {
    ANDROID_PACKAGE_SOURCE_DIR = $$work/android-source
    LIBS += -landroid -llog
}
ios {
    payload.files = $$work/assets/res $$work/assets/licenses
    payload.path = .
    QMAKE_BUNDLE_DATA += payload
}
]==])
    return()
endif()

# Compile the client with the target CMake toolchain. The Qt 5.5 deployment
# generator links this archive and main.cpp to create the platform launcher.
if(QT_KIT_OBJECTS)
    project(SplitViewerKit LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml)
    file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.ui")
    list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
    add_library(SplitViewerObjects STATIC ${sources} SplitViewer.qrc)
    set_target_properties(SplitViewerObjects PROPERTIES AUTOMOC ON AUTORCC ON AUTOUIC ON
        ARCHIVE_OUTPUT_DIRECTORY "${WORK}/kit-lib")
    target_include_directories(SplitViewerObjects PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${WORK}/components/include" "${SDK}/include" "${SDK}/include/protobuf" "${SDK}/include/mbedtls")
    target_compile_definitions(SplitViewerObjects PRIVATE STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF)
    target_link_libraries(SplitViewerObjects PRIVATE Qt5::Widgets Qt5::Xml)
    if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        target_compile_definitions(SplitViewerObjects PRIVATE SPLITVIEWER_MOBILE_ACCOUNT SPLITVIEWER_IN_PROCESS_GATEWAY)
    endif()
    return()
endif()

if(CMAKE_SCRIPT_MODE_FILE AND DEFINED VENDOR_SOURCE)
    set(patch_file "${VENDOR_SOURCE}/upstream.patch")
    file(WRITE "${patch_file}" [==[
--- a/zstandard/lib/legacy/zstd_v01.c
+++ b/zstandard/lib/legacy/zstd_v01.c
@@ -1486,7 +1486,7 @@
     const BYTE* ip = istart;
     BYTE* const ostart = (BYTE* const)dst;
     BYTE* const oend = ostart + maxDstSize;
-    blockProperties_t litbp;
+    blockProperties_t litbp = {0};

     size_t litcSize = ZSTDv01_getcBlockSize(src, srcSize, &litbp);
     if (ZSTDv01_isError(litcSize)) return litcSize;
@@ -1823,11 +1823,11 @@
     BYTE* const ostart = (BYTE* const)dst;
     BYTE* op = ostart;
     BYTE* const oend = ostart + maxDstSize;
-    size_t errorCode, dumpsLength;
+    size_t errorCode, dumpsLength = 0;
     const BYTE* litPtr = litStart;
     const BYTE* const litEnd = litStart + litSize;
-    int nbSeq;
-    const BYTE* dumps;
+    int nbSeq = 0;
+    const BYTE* dumps = NULL;
     U32* DTableLL = dctx->LLTable;
     U32* DTableML = dctx->MLTable;
     U32* DTableOffb = dctx->OffTable;
@@ -1915,7 +1915,7 @@
     size_t remainingSize = srcSize;
     U32 magicNumber;
     size_t errorCode=0;
-    blockProperties_t blockProperties;
+    blockProperties_t blockProperties = {0};

     /* Frame Header */
     if (srcSize < ZSTD_frameHeaderSize+ZSTD_blockHeaderSize) return ERROR(srcSize_wrong);
@@ -1983,7 +1983,7 @@
     size_t remainingSize = srcSize;
     size_t nbBlocks = 0;
     U32 magicNumber;
-    blockProperties_t blockProperties;
+    blockProperties_t blockProperties = {0};

     /* Frame Header */
     if (srcSize < ZSTD_frameHeaderSize+ZSTD_blockHeaderSize) {
--- a/protobuf-3.3.0/cmake/CMakeLists.txt
+++ b/protobuf-3.3.0/cmake/CMakeLists.txt
@@ -1,5 +1,5 @@
 # Minimum CMake required
-cmake_minimum_required(VERSION 2.8.12)
+cmake_minimum_required(VERSION 2.8.12...3.5)

 if(protobuf_VERBOSE)
   message(STATUS "Protocol Buffers Configuring...")
]==])
    execute_process(COMMAND patch -p1 --batch -i "${patch_file}"
        WORKING_DIRECTORY "${VENDOR_SOURCE}" RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Could not apply compatibility changes to the extracted vendor sources")
    endif()
    return()
endif()
if(SPLITVIEWER_VENDOR_SOURCES)
    cmake_minimum_required(VERSION 3.15)
    project(SplitViewerVendor LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(BUILD_SHARED_LIBS OFF)
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "")
    set(ZSTD_BUILD_TESTS OFF CACHE BOOL "")
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "")
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "")
    set(ENABLE_PROGRAMS OFF CACHE BOOL "")
    set(ENABLE_TESTING OFF CACHE BOOL "")
    add_subdirectory("${SPLITVIEWER_VENDOR_SOURCES}/protobuf-3.3.0/cmake" protobuf EXCLUDE_FROM_ALL)
    add_subdirectory("${SPLITVIEWER_VENDOR_SOURCES}/zstandard/build/cmake" zstd EXCLUDE_FROM_ALL)
    add_subdirectory("${SPLITVIEWER_VENDOR_SOURCES}/mbedtls" mbed EXCLUDE_FROM_ALL)
    # Upstream controls where its libraries are produced. Export just the archives we link.
    foreach(pair "libprotobuf-lite:protobuf-lite" "libzstd_static:zstd" "mbedtls:mbedtls"
            "mbedx509:mbedx509" "mbedcrypto:mbedcrypto" "everest:everest" "p256m:p256m")
        string(REPLACE ":" ";" pair "${pair}")
        list(GET pair 0 component)
        list(GET pair 1 archive)
        if(TARGET ${component})
            add_custom_target(export_${component} ALL
                COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${component}>" "${SDK}/lib/lib${archive}.a"
                DEPENDS ${component} VERBATIM)
        endif()
    endforeach()
    return()
endif()
if(SPLITVIEWER_RELEASE_SDK)
    cmake_minimum_required(VERSION 3.15)
    project(SplitViewerRelease LANGUAGES C CXX)
    include("${CMAKE_CURRENT_LIST_DIR}/../../../props/SplitViewerLinux.cmake")
    splitviewer_check_linux_abi()

    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(DEBUGRELEASE release)
    set(DLLLIB lib)
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml)
    add_compile_definitions(STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF)
    add_compile_options(-Wall -Wextra)
    include_directories("${CMAKE_BINARY_DIR}/include" "${SDK_ROOT}/include"
        "${SDK_ROOT}/include/protobuf" "${SDK_ROOT}/include/mbedtls")

    # Each dependency keeps its own native CMake build and header publication rules.
    function(component name)
        set(entry "${src}/${name}/scripts")
        set(headers "${src}/${name}/${name}/src")
        if(name STREQUAL "ProtoMessageManager")
            set(entry "${CMAKE_BINARY_DIR}/generated/ProtoMessageManager/scripts")
            set(headers "${CMAKE_BINARY_DIR}/generated/ProtoMessageManager/ProtoMessageManager/src")
        endif()
        if(NOT IS_SYMLINK "${CMAKE_BINARY_DIR}/include/${name}")
            file(CREATE_LINK "${headers}" "${CMAKE_BINARY_DIR}/include/${name}" SYMBOLIC)
        endif()
        # Older component entries use AUX_SOURCE_DIRECTORY and do not notice added or removed files.
        if(name MATCHES "^(QtControls|DialogManager|QssString|EO_XmlSax2Parser|SplitViewerCore)$")
            file(GLOB component_inputs CONFIGURE_DEPENDS "${headers}/*.cpp" "${headers}/*.h" "${headers}/*.ui")
        endif()
        add_subdirectory("${entry}" "components/${name}")
        set_property(GLOBAL APPEND PROPERTY splitviewer_components ${name})
        if(ARGN)
            # Some legacy Qt projects use CMake's plain target_link_libraries signature.
            set_property(TARGET ${name} APPEND PROPERTY INTERFACE_LINK_LIBRARIES "${ARGN}")
            add_dependencies(${name} ${ARGN})
        endif()
    endfunction()
    component(CStringManager)
    component(CSystem)
    component(CDump)
    component(IntDateTime CStringManager)
    component(LogManager CStringManager CSystem IntDateTime)
    component(LockFreeHashMap)
    component(LockFreeMap)
    component(LockFreeQueue)
    component(Semaphore)
    component(CTaskThreadManager LockFreeHashMap LockFreeMap LockFreeQueue Semaphore)
    component(Variant)
    component(ProtoMessageManager Variant)
    component(CEncodeDecode)
    component(Compress)
    component(CorrespondParam)
    component(NetChannel)
    component(NetInterface CEncodeDecode CStringManager Compress LockFreeHashMap LockFreeQueue NetChannel ProtoMessageManager)
    if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        add_compile_definitions(SPLITVIEWER_MOBILE_ACCOUNT SPLITVIEWER_IN_PROCESS_GATEWAY)
        # Both providers export a compatibility header. Select NetWork for this application.
        set(CLOUD_REBUILD_DEFER_AFTER ON CACHE BOOL "Use this build's selected NetSender provider")
        configure_file("${src}/NetWork/NetWork/src/NetSenderAPI.h" "${CMAKE_BINARY_DIR}/include/NetSender/NetSenderAPI.h" COPYONLY)
        component(NetPeer NetInterface CStringManager CSystem LockFreeHashMap LockFreeQueue Semaphore)
        component(NetWork NetPeer NetInterface CTaskThreadManager)
        set(SPLITVIEWER_GATEWAY_TARGET NetWork)
    else()
        component(SharedMemory)
        component(ProcessWork CStringManager CSystem CTaskThreadManager CorrespondParam LockFreeMap LockFreeQueue Semaphore SharedMemory)
        component(NetSender CEncodeDecode CStringManager CSystem CorrespondParam LockFreeHashMap LockFreeQueue NetInterface ProcessWork ProtoMessageManager Semaphore)
        set(SPLITVIEWER_GATEWAY_TARGET NetSender)
    endif()
    component(Account CorrespondParam NetInterface)
    component(EO_XmlSax2Parser)
    component(QssString CStringManager)
    component(QtControls CStringManager CSystem EO_XmlSax2Parser QssString)
    component(ManagerBase)
    component(DialogManager CSystem ManagerBase QtControls)
    component(SplitViewerCore Account CStringManager CSystem CorrespondParam LockFreeQueue LogManager NetInterface ${SPLITVIEWER_GATEWAY_TARGET})

    # Qt 5.5's Android deployment JSON and Apple bundles are generated by qmake.
    # Give that final application link the archives produced by the component projects.
    if(APPLE OR ANDROID)
        get_property(components GLOBAL PROPERTY splitviewer_components)
        list(REVERSE components)
        foreach(name IN LISTS components)
            string(APPEND pri "LIBS += \"$<TARGET_FILE:${name}>\"\n")
        endforeach()
        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/dependencies.pri" CONTENT "${pri}")
        return()
    endif()

    set(app "${CMAKE_CURRENT_SOURCE_DIR}")
    file(GLOB sources CONFIGURE_DEPENDS "${app}/*.cpp" "${app}/*.h")
    add_executable(SplitViewer ${sources} "${app}/SplitViewer.qrc")
    set_target_properties(SplitViewer PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)
    target_link_libraries(SplitViewer PRIVATE SplitViewerCore DialogManager QtControls CDump
        CTaskThreadManager Qt5::Widgets Qt5::Xml xcb)

    set_property(TARGET SplitViewer APPEND PROPERTY LINK_DEPENDS "${app}/setup.sh")
    add_custom_command(TARGET SplitViewer POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${app}/setup.sh" "$<TARGET_FILE_DIR:SplitViewer>/setup.sh" VERBATIM)
    return()
endif()
#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME SplitViewerd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME SplitViewer)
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
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/SplitViewer/SplitViewer"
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
SET(QTRELY Widgets;Core;Gui)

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
SET(RCC_FILES "${PROJECT_SOURCE_DIR}/SplitViewer.qrc")

#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES})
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

# One PNG source; native resources are generated in the build tree, as in LumaPlayer.
FIND_PROGRAM(SPLITVIEWER_ICON_SHELL sh HINTS "$ENV{ProgramW6432}/Git/bin")
if(NOT SPLITVIEWER_ICON_SHELL)
    MESSAGE(FATAL_ERROR "sh is required to generate application icons")
endif()
SET(SPLITVIEWER_ICON_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/res/SplitViewer.png")
SET(SPLITVIEWER_ICON_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/SplitViewerIcon.sh")
SET(SPLITVIEWER_ICON_DIR "${CMAKE_CURRENT_BINARY_DIR}/native-icons")
if(WIN32)
    ENABLE_LANGUAGE(RC)
    SET(SPLITVIEWER_ICON_FORMAT ICO)
    SET(SPLITVIEWER_NATIVE_ICON "${SPLITVIEWER_ICON_DIR}/SplitViewer.ico")
    SET(SPLITVIEWER_NATIVE_RC "${SPLITVIEWER_ICON_DIR}/SplitViewer.rc")
    SET(SPLITVIEWER_ICON_OUTPUTS "${SPLITVIEWER_NATIVE_ICON}" "${SPLITVIEWER_NATIVE_RC}")
    if(BIT STREQUAL "64")
        SET(SPLITVIEWER_ICON_ARCH x64)
    else()
        SET(SPLITVIEWER_ICON_ARCH Win32)
    endif()
    SET(SPLITVIEWER_ICON_OPTIONS --resource "${SPLITVIEWER_NATIVE_RC}"
        --qt-dir "${QT5_GCC}" --vcvars "$ENV{VS120COMNTOOLS}/../../VC/vcvarsall.bat"
        --arch "${SPLITVIEWER_ICON_ARCH}")
elseif(APPLE)
    SET(SPLITVIEWER_ICON_FORMAT ICNS)
    SET(SPLITVIEWER_NATIVE_ICON "${SPLITVIEWER_ICON_DIR}/SplitViewer.icns")
    SET(SPLITVIEWER_ICON_OUTPUTS "${SPLITVIEWER_NATIVE_ICON}")
else()
    SET(SPLITVIEWER_ICON_OPTIONS --executable "${PROJECT_NAME}1.1")
    SET(SPLITVIEWER_ICON_FORMAT PNG)
    SET(SPLITVIEWER_NATIVE_ICON "${SPLITVIEWER_ICON_DIR}/${PROJECT_NAME}.png")
    SET(SPLITVIEWER_ICON_OUTPUTS "${SPLITVIEWER_NATIVE_ICON}"
        "${SPLITVIEWER_ICON_DIR}/${PROJECT_NAME}.desktop")
endif()
ADD_CUSTOM_COMMAND(OUTPUT ${SPLITVIEWER_ICON_OUTPUTS}
    COMMAND "${SPLITVIEWER_ICON_SHELL}" "${SPLITVIEWER_ICON_SCRIPT}"
        --source "${SPLITVIEWER_ICON_SOURCE}" --output "${SPLITVIEWER_NATIVE_ICON}"
        --format ${SPLITVIEWER_ICON_FORMAT} --name "${PROJECT_NAME}" ${SPLITVIEWER_ICON_OPTIONS}
    DEPENDS "${SPLITVIEWER_ICON_SOURCE}" "${SPLITVIEWER_ICON_SCRIPT}"
    VERBATIM)
ADD_CUSTOM_TARGET(${PROJECT_NAME}_icon DEPENDS ${SPLITVIEWER_ICON_OUTPUTS})
ADD_DEPENDENCIES(${PROJECT_NAME} ${PROJECT_NAME}_icon)
if(WIN32)
    SET_SOURCE_FILES_PROPERTIES("${SPLITVIEWER_NATIVE_RC}" PROPERTIES GENERATED TRUE)
    TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${SPLITVIEWER_ICON_DIR}")
    TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${SPLITVIEWER_NATIVE_RC}")
elseif(APPLE)
    SET_SOURCE_FILES_PROPERTIES("${SPLITVIEWER_NATIVE_ICON}" PROPERTIES
        GENERATED TRUE MACOSX_PACKAGE_LOCATION Resources)
    TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${SPLITVIEWER_NATIVE_ICON}")
    SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES
        MACOSX_BUNDLE TRUE MACOSX_BUNDLE_ICON_FILE SplitViewer.icns)
else()
    INSTALL(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
    INSTALL(FILES "${SPLITVIEWER_NATIVE_ICON}" DESTINATION share/pixmaps)
    INSTALL(FILES "${SPLITVIEWER_ICON_DIR}/${PROJECT_NAME}.desktop" DESTINATION share/applications)
endif()

# Packaging inputs follow the successfully built product; this does not package or publish.
SET(SPLITVIEWER_PACKAGE_DIR "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
IF(APPLE)
    SET(SPLITVIEWER_PACKAGE_DIR "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}>/..")
ENDIF()
SET_PROPERTY(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
    "${PROJECT_SOURCE_DIR}/setup.sh" "${PROJECT_SOURCE_DIR}/SplitViewer.iss")
ADD_CUSTOM_COMMAND(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PROJECT_SOURCE_DIR}/setup.sh" "${SPLITVIEWER_PACKAGE_DIR}/setup.sh"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PROJECT_SOURCE_DIR}/SplitViewer.iss" "${SPLITVIEWER_PACKAGE_DIR}/SplitViewer.iss"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${PROJECT_SOURCE_DIR}/../../../common/SplitViewer/res"
        "${SPLITVIEWER_PACKAGE_DIR}/res"
    COMMENT "Copying SplitViewer packaging inputs to the output directory"
    VERBATIM)
IF(UNIX AND NOT APPLE)
    ADD_CUSTOM_COMMAND(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SPLITVIEWER_NATIVE_ICON}" "${SPLITVIEWER_PACKAGE_DIR}/SplitViewer.png"
        VERBATIM)
ENDIF()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${PROJECT_NAME} xcb)
endif()
