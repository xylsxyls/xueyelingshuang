cmake_minimum_required(VERSION 3.15)
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED QT_DEPLOY_PROJECT)
    file(WRITE "${QT_DEPLOY_PROJECT}" [==[
APP_SOURCE = $$(QT_APP_SOURCE)
TEMPLATE = app
TARGET = PdfReader
VERSION = 1.1
QT += widgets xml
CONFIG += release c++11
CONFIG -= debug debug_and_release
DEFINES += STATIC_LIB
WORK = $$(PDFREADER_WORK)
isEmpty(WORK): error(Run common/PdfReader/setup.sh)
APP = $$APP_SOURCE
INCLUDEPATH += "$$WORK/include" "$$APP"
# Qt 5.5 generates the platform launcher, bundle and deployment metadata.
SOURCES += "$$APP_SOURCE/main.cpp"
archive = "$$WORK/kit-lib/libPdfReaderObjects.a"
macx: LIBS += -Wl,-force_load,$$shell_quote($$archive)
else: LIBS += -Wl,--whole-archive "$$archive" -Wl,--no-whole-archive
LIBS += -L"$$WORK/lib" -lPdfDependencies -lprotobuf-lite -lzstd -lmbedtls -lmbedx509 -lmbedcrypto
for(component, $$list(everest p256m)) {
    exists($$WORK/lib/lib$${component}.a): LIBS += -l$$component
}
linux {
    for(module, $$list(Core Gui Widgets Xml)) {
        QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get]/Qt$$module)
    }
    QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get])
    LIBS += -ldl -latomic
}
linux:!android {
    LIBS += -lpthread -lrt
    equals(QT_ARCH, i386) {
        QMAKE_CXXFLAGS *= -m32
        QMAKE_LFLAGS *= -m32
    }
}
!ios: LIBS += -L"$$WORK/lib" -lPdfEngine
android {
    LIBS += -llog -landroid -ldl -latomic
    ANDROID_EXTRA_LIBS += $$files($$WORK/lib/*.so)
    ANDROID_PACKAGE_SOURCE_DIR = $$WORK/android-source
}
macx {
    LIBS += -framework CoreFoundation -framework Security
    QMAKE_TARGET_BUNDLE_PREFIX = org.xueyelingshuang
}
macx:!ios {
    LIBS += -lproc
    ICON = $$WORK/PdfReader.icns
}
ios {
    LIBS += -F"$$WORK/Frameworks" -framework PdfEngine
    QMAKE_LFLAGS += -Wl,-rpath,@executable_path/Frameworks
    framework.files = $$files($$WORK/Frameworks/*.framework)
    framework.path = Frameworks
    assets.files = $$files($$WORK/assets/*)
    assets.path = .
    QMAKE_BUNDLE_DATA += framework assets
}

]==])
    return()
endif()

# Compile the client with the target CMake toolchain. The Qt 5.5 deployment
# generator links this archive and main.cpp to create the platform launcher.
if(QT_KIT_OBJECTS)
    project(PdfReaderKit LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml)
    file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.ui")
    list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
    set(modules DialogManager EO_XmlSax2Parser QssString QtControls)
    foreach(module IN LISTS modules)
        set(directory "${WORK}/include/${module}")
        file(GLOB module_sources CONFIGURE_DEPENDS "${directory}/*.cpp" "${directory}/*.cc"
            "${directory}/*.c" "${directory}/*.h" "${directory}/*.ui")
        list(APPEND sources ${module_sources})
    endforeach()
    list(FILTER sources EXCLUDE REGEX "/QtControls/(WebViewEx|COriginalWebView)[.](cpp|h)$")
    add_library(PdfReaderObjects STATIC ${sources} PdfReader.qrc)
    set_target_properties(PdfReaderObjects PROPERTIES AUTOMOC ON AUTORCC ON AUTOUIC ON
        ARCHIVE_OUTPUT_DIRECTORY "${WORK}/kit-lib")
    target_include_directories(PdfReaderObjects PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${WORK}/include" "${SDK}/include" "${SDK}/include/protobuf" "${SDK}/include/mbedtls")
    target_compile_definitions(PdfReaderObjects PRIVATE STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF)
    target_link_libraries(PdfReaderObjects PRIVATE Qt5::Widgets Qt5::Xml)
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
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED DEPLOY_ROOT)
    file(GLOB_RECURSE deployed "${DEPLOY_ROOT}/lib/*.so*" "${DEPLOY_ROOT}/plugins/*.so")
    foreach(binary IN ITEMS "${DEPLOY_ROOT}/bin/PdfReader" ${deployed})
        file(RPATH_REMOVE FILE "${binary}")
    endforeach()
    return()
endif()
if(PDFREADER_CROSS_DEPENDENCIES)
    cmake_minimum_required(VERSION 3.16)
    project(PdfReaderDependencies LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${WORK}/lib")
    set(BUILD_SHARED_LIBS OFF)
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "")
    set(protobuf_WITH_ZLIB OFF CACHE BOOL "")
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "")
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "")
    set(ZSTD_BUILD_TESTS OFF CACHE BOOL "")
    set(ENABLE_PROGRAMS OFF CACHE BOOL "")
    set(ENABLE_TESTING OFF CACHE BOOL "")
    set(MBEDTLS_CONFIG_FILE "${WORK}/include/mbedtls_sdk_config.h" CACHE FILEPATH "")
    set(vendor "${WORK}/vendor")
    add_subdirectory("${vendor}/protobuf-3.3.0/cmake" protobuf EXCLUDE_FROM_ALL)
    add_subdirectory("${vendor}/zstandard/build/cmake" zstd EXCLUDE_FROM_ALL)
    add_subdirectory("${vendor}/mbedtls" mbed EXCLUDE_FROM_ALL)

    set(modules Account CDump CEncodeDecode CStringManager CSystem CTaskThreadManager
        Compress CorrespondParam IntDateTime LockFreeHashMap LockFreeMap LockFreeQueue
        LogManager ManagerBase NetChannel NetInterface PdfReaderCore
        ProtoMessageManager Semaphore Variant)
    if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        list(APPEND modules NetPeer NetWork)
    else()
        list(APPEND modules NetSender ProcessWork SharedMemory)
    endif()
    foreach(module IN LISTS modules)
        file(GLOB sources CONFIGURE_DEPENDS "${WORK}/include/${module}/*.cpp"
            "${WORK}/include/${module}/*.cc" "${WORK}/include/${module}/*.c")
        list(APPEND all_sources ${sources})
    endforeach()
    add_library(PdfDependencies STATIC ${all_sources})
    target_compile_definitions(PdfDependencies PRIVATE STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF)
    target_include_directories(PdfDependencies PRIVATE "${WORK}/include")
    target_link_libraries(PdfDependencies PRIVATE libprotobuf-lite libzstd_static mbedtls)
    # Upstream subprojects choose different output directories. Export exactly the
    # archives needed by the final qmake link, including the Mbed TLS private libs.
    foreach(component libprotobuf-lite libzstd_static mbedtls mbedx509 mbedcrypto everest p256m)
        if(TARGET ${component})
            set_target_properties(${component} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${WORK}/lib")
        endif()
    endforeach()
    return()
endif()

# The desktop build consumes the SDK produced by version_release.sh.
include("${CMAKE_CURRENT_LIST_DIR}/../../PdfReaderCore/scripts/PdfReaderLinux.cmake")
if(BIT AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    netserver_select_desktop_abi()
endif()
project(PdfReader VERSION 1.1 LANGUAGES CXX)
pdfreader_check_linux_abi()
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
get_filename_component(repository "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT SDK_ROOT)
    set(SDK_ROOT "${repository}")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${repository}/lib")
    set(versioned_output ON)
endif()
if(DEBUGRELEASE STREQUAL "debug" OR CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(suffix d)
endif()
if(BIT MATCHES "^(32|64|arm32|arm64)$")
    math(EXPR compiler_bits "${CMAKE_SIZEOF_VOID_P} * 8")
    if(NOT BIT MATCHES "${compiler_bits}$")
        message(FATAL_ERROR "Requested ${BIT}, but the selected compiler produces ${compiler_bits}-bit objects")
    endif()
endif()

set(PROJECT_NAME "PdfReader${suffix}")
if(NOT Qt5_DIR)
    if(BIT STREQUAL "arm32")
        set(kit "$ENV{QT5GCCARM32}")
    elseif(BIT STREQUAL "arm64")
        set(kit "$ENV{QT5GCCARM64}")
    elseif(BIT STREQUAL "32")
        set(kit "$ENV{QT5GCC32}")
    else()
        set(kit "$ENV{QT5GCC64}")
    endif()
    if(kit)
        list(PREPEND CMAKE_PREFIX_PATH "${kit}")
    endif()
endif()
find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml)
file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.ui")
add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${sources} PdfReader.qrc)
if(versioned_output)
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}${PROJECT_VERSION}")
endif()
target_include_directories(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/include")
target_link_directories(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/lib")
target_link_libraries(${PROJECT_NAME} Qt5::Widgets Qt5::Xml PdfReaderCore${suffix})
foreach(dependency IN LISTS LIBRARIESRELY)
    if(IS_ABSOLUTE "${dependency}")
        target_link_libraries(${PROJECT_NAME} "${dependency}")
    else()
        target_link_libraries(${PROJECT_NAME} "${SDK_ROOT}/lib/${dependency}")
    endif()
endforeach()

IF(WIN32 OR APPLE)
    FIND_PROGRAM(PDFREADER_SHELL NAMES bash sh HINTS "$ENV{ProgramW6432}/Git/bin" "$ENV{ProgramFiles}/Git/bin")
    IF(NOT PDFREADER_SHELL)
        MESSAGE(FATAL_ERROR "Bash is required for PNG icon generation; use Git Bash on Windows")
    ENDIF()
    SET(ICON_DIR "${PROJECT_SOURCE_DIR}/../../temp/PdfReader/CMake/${CMAKE_SYSTEM_NAME}-${BIT}-${DEBUGRELEASE}/res")
ENDIF()
IF(WIN32)
    ADD_CUSTOM_COMMAND(OUTPUT "${ICON_DIR}/PdfReader.ico" "${ICON_DIR}/PdfReader.rc"
        COMMAND "${PDFREADER_SHELL}" "${PROJECT_SOURCE_DIR}/PdfReaderIcon.sh" icon
            "${PROJECT_SOURCE_DIR}/res/PdfReader.png" "${ICON_DIR}/PdfReader.ico"
        DEPENDS "${PROJECT_SOURCE_DIR}/res/PdfReader.png" "${PROJECT_SOURCE_DIR}/PdfReaderIcon.sh"
        VERBATIM)
    SET_SOURCE_FILES_PROPERTIES("${ICON_DIR}/PdfReader.rc" PROPERTIES
        GENERATED TRUE OBJECT_DEPENDS "${ICON_DIR}/PdfReader.ico")
    TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PRIVATE "${ICON_DIR}")
    TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${ICON_DIR}/PdfReader.rc")
ELSEIF(APPLE)
    ADD_CUSTOM_COMMAND(OUTPUT "${ICON_DIR}/PdfReader.icns"
        COMMAND "${PDFREADER_SHELL}" "${PROJECT_SOURCE_DIR}/PdfReaderIcon.sh" icon
            "${PROJECT_SOURCE_DIR}/res/PdfReader.png" "${ICON_DIR}/PdfReader.icns"
        DEPENDS "${PROJECT_SOURCE_DIR}/res/PdfReader.png" "${PROJECT_SOURCE_DIR}/PdfReaderIcon.sh"
        VERBATIM)
    SET_SOURCE_FILES_PROPERTIES("${ICON_DIR}/PdfReader.icns" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${ICON_DIR}/PdfReader.icns")
    SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES MACOSX_BUNDLE TRUE MACOSX_BUNDLE_ICON_FILE PdfReader.icns)
ENDIF()

# Desktop UI uses the shared control and dialog libraries.
SET_PROPERTY(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
    "${PROJECT_SOURCE_DIR}/setup.sh" "${PROJECT_SOURCE_DIR}/PdfReader.iss")
IF(APPLE)
    SET(PDFREADER_PACKAGE_DIR "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}>/..")
ELSE()
    SET(PDFREADER_PACKAGE_DIR "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
ENDIF()
ADD_CUSTOM_COMMAND(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/setup.sh" "${PDFREADER_PACKAGE_DIR}/setup.sh"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/PdfReader.iss" "${PDFREADER_PACKAGE_DIR}/PdfReader.iss"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PDFREADER_PACKAGE_DIR}/res"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/res/PdfReader.png" "${PDFREADER_PACKAGE_DIR}/res/PdfReader.png"
    VERBATIM)
IF(DEBUGRELEASE STREQUAL "debug")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} QtControlsd DialogManagerd QssStringd CStringManagerd CSystemd LogManagerd CTaskThreadManagerd Semaphored CDumpd)
ELSE()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} QtControls DialogManager QssString CStringManager CSystem LogManager CTaskThreadManager Semaphore CDump)
ENDIF()