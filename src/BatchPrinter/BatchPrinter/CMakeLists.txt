cmake_minimum_required(VERSION 3.15)
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED QT_DEPLOY_PROJECT)
    file(WRITE "${QT_DEPLOY_PROJECT}" [==[
APP_SOURCE = $$(QT_APP_SOURCE)
TEMPLATE = app
TARGET = BatchPrinter
VERSION = 1.1
QT += core gui widgets network xml
CONFIG += release c++11
CONFIG -= debug debug_and_release
DEFINES += STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF
WORK = $$(BATCHPRINTER_WORK)
isEmpty(WORK): error(Run common/BatchPrinter/setup.sh to prepare the target dependencies)
INCLUDEPATH += "$$WORK/include" "$$WORK/include/protobuf" "$$WORK/include/mbedtls"
# Qt 5.5 generates the platform launcher, bundle and deployment metadata.
SOURCES += "$$APP_SOURCE/main.cpp"
archive = "$$WORK/kit-lib/libBatchPrinterObjects.a"
macx: LIBS += -Wl,-force_load,$$shell_quote($$archive)
else: LIBS += -Wl,--whole-archive "$$archive" -Wl,--no-whole-archive
LIBS += -L"$$WORK/lib" -lprotobuf-lite -lzstd -lmbedtls
for(component, $$list(mbedx509 mbedcrypto everest p256m)) {
    exists($$WORK/lib/lib$${component}.a): LIBS += -l$$component
}
LIBS += -lz
linux:!android {
    CONFIG += link_pkgconfig
    PKGCONFIG += pangocairo gdk-pixbuf-2.0 cairo-pdf gio-2.0
    LIBS += -lcups -ldl -lpthread -lrt -latomic
    for(module, $$list(Core Gui Widgets Network Xml)) {
        QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get]/Qt$$module)
    }
    QMAKE_CXXFLAGS += -isystem $$shell_quote($$[QT_INSTALL_HEADERS/get])
    equals(QT_ARCH, i386) {
        QMAKE_CFLAGS *= -m32
        QMAKE_CXXFLAGS *= -m32
        QMAKE_LFLAGS *= -m32
    }
}
android {
    LIBS += -landroid -llog -ldl -latomic
    ANDROID_PACKAGE_SOURCE_DIR = $$WORK/android-source
    ANDROID_EXTRA_LIBS += $$files($$WORK/lib/*.so)
}
macx {
    QMAKE_TARGET_BUNDLE_PREFIX = org.batchprinter
    LIBS += -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework ImageIO -framework Security
}
macx:!ios: LIBS += -lcups -lproc -framework CoreServices
ios {
    QMAKE_LFLAGS += -Wl,-rpath,@executable_path/Frameworks
    engine.files = $$files($$WORK/Frameworks/*.framework)
    engine.path = Frameworks
    QMAKE_BUNDLE_DATA += engine
    payload.files = $$files($$WORK/assets/*)
    payload.path = .
    QMAKE_BUNDLE_DATA += payload
}

!ios: LIBS += -lPdfEngine
ios: LIBS += -F"$$WORK/Frameworks" -framework PdfEngine

]==])
    return()
endif()

# Compile the client with the target CMake toolchain. The Qt 5.5 deployment
# generator links this archive and main.cpp to create the platform launcher.
if(QT_KIT_OBJECTS)
    project(BatchPrinterKit LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml Network)
    file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.ui")
    list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
    set(modules BatchPrinterCore Account CDump CEncodeDecode CStringManager CSystem
        CTaskThreadManager Compress CorrespondParam DialogManager EO_XmlSax2Parser IntDateTime
        LockFreeHashMap LockFreeMap LockFreeQueue LogManager ManagerBase NetChannel
        NetInterface ProcessWork ProtoMessageManager QssString QtControls Semaphore
        SharedMemory Variant)
    if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        list(APPEND modules NetWork NetPeer)
    else()
        list(APPEND modules NetSender)
    endif()
    foreach(module IN LISTS modules)
        set(directory "${WORK}/include/${module}")
        file(GLOB module_sources CONFIGURE_DEPENDS "${directory}/*.cpp" "${directory}/*.cc"
            "${directory}/*.c" "${directory}/*.h" "${directory}/*.ui")
        list(APPEND sources ${module_sources})
    endforeach()
    list(FILTER sources EXCLUDE REGEX "/QtControls/(WebViewEx|COriginalWebView)[.](cpp|h)$")
    add_library(BatchPrinterObjects STATIC ${sources} BatchPrinter.qrc)
    set_target_properties(BatchPrinterObjects PROPERTIES AUTOMOC ON AUTORCC ON AUTOUIC ON
        ARCHIVE_OUTPUT_DIRECTORY "${WORK}/kit-lib")
    target_include_directories(BatchPrinterObjects PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${WORK}/include" "${SDK}/include" "${SDK}/include/protobuf" "${SDK}/include/mbedtls")
    target_compile_definitions(BatchPrinterObjects PRIVATE STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF)
    target_link_libraries(BatchPrinterObjects PRIVATE Qt5::Widgets Qt5::Xml Qt5::Network)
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
+cmake_minimum_required(VERSION 3.15)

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
    foreach(binary IN ITEMS "${DEPLOY_ROOT}/BatchPrinter" ${deployed})
        file(RPATH_REMOVE FILE "${binary}")
    endforeach()
    return()
endif()

cmake_minimum_required(VERSION 3.15)
project(BatchPrinter VERSION 1.1 LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(repository "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(SDK_ROOT "${repository}" CACHE PATH "Prepared target-architecture SDK")
if(DEBUGRELEASE STREQUAL "debug" OR CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(suffix d)
endif()
if(BIT STREQUAL "arm32" OR BIT STREQUAL "arm64")
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "(arm|aarch64|ARM)")
        message(FATAL_ERROR "Use an ARM target toolchain or native ARM compiler")
    endif()
endif()
if(DEFINED Qt5_DIR)
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets)
    set(QT_VERSION_MAJOR 5)
else()
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
endif()
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
if(QT_VERSION_MAJOR EQUAL 6)
    set(CMAKE_CXX_STANDARD 17)
endif()
file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

add_executable(BatchPrinter MACOSX_BUNDLE ${sources} BatchPrinter.qrc)
target_include_directories(BatchPrinter PRIVATE "${SDK_ROOT}/include")
target_link_directories(BatchPrinter PRIVATE "${SDK_ROOT}/lib")
target_link_libraries(BatchPrinter PRIVATE Qt${QT_VERSION_MAJOR}::Widgets BatchPrinterCore${suffix}
    QtControls${suffix} DialogManager${suffix} QssString${suffix} CDump${suffix} LogManager${suffix} CStringManager${suffix} CSystem${suffix})
foreach(dep IN LISTS LIBRARIESRELY)
    if(IS_ABSOLUTE "${dep}")
        target_link_libraries(BatchPrinter PRIVATE "${dep}")
    else()
        target_link_libraries(BatchPrinter PRIVATE "${SDK_ROOT}/lib/${dep}")
    endif()
endforeach()
set_target_properties(BatchPrinter PROPERTIES BUILD_RPATH "${SDK_ROOT}/lib")
set_target_properties(BatchPrinter PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER "com.batchprinter.desktop"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")

set(package_dir "$<TARGET_FILE_DIR:BatchPrinter>")
if(APPLE)
    set(package_dir "$<TARGET_BUNDLE_DIR:BatchPrinter>/..")
endif()
set(package_inputs "${CMAKE_CURRENT_SOURCE_DIR}/setup.sh")
if(WIN32)
    list(APPEND package_inputs "${CMAKE_CURRENT_SOURCE_DIR}/BatchPrinter.iss")
endif()
# Stage repository runtimes from the target SDK. setup.sh packages the linked dependencies.
if(UNIX)
    foreach(name BatchPrinterCore PdfEngine pdfium Account NetSender NetInterface NetChannel ProcessWork
            SharedMemory CEncodeDecode Compress CorrespondParam ProtoMessageManager Variant CStringManager
            CSystem CTaskThreadManager Semaphore LockFreeMap LockFreeHashMap LockFreeQueue ReadWriteMutex
            IntDateTime LogManager CDump QssString QtControls DialogManager ManagerBase EO_XmlSax2Parser)
        if(APPLE)
            file(GLOB runtime CONFIGURE_DEPENDS "${SDK_ROOT}/lib/lib${name}.dylib" "${SDK_ROOT}/lib/lib${name}.[0-9]*.dylib")
        else()
            file(GLOB runtime CONFIGURE_DEPENDS "${SDK_ROOT}/lib/lib${name}.so" "${SDK_ROOT}/lib/lib${name}.so.[0-9]*")
        endif()
        list(APPEND package_inputs ${runtime})
    endforeach()
endif()
set_property(TARGET BatchPrinter APPEND PROPERTY LINK_DEPENDS ${package_inputs})
add_custom_command(TARGET BatchPrinter POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${package_inputs} "${package_dir}"
    COMMENT "Copying BatchPrinter packaging inputs to the output directory"
    VERBATIM)

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    option(BATCHPRINTER_BUILD_TESTS "Build the desktop regression tests alongside the app" ON)
    if(BATCHPRINTER_BUILD_TESTS)
        enable_testing()
        add_subdirectory("${repository}/src/BatchPrinterTest/BatchPrinterTest" tests)
        set_target_properties(BatchPrinterTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        add_dependencies(BatchPrinterTest BatchPrinter)
        add_test(NAME BatchPrinterMacInstant COMMAND BatchPrinterTest --mode instant
            --release-dir "${package_dir}" --report-root "${CMAKE_CURRENT_BINARY_DIR}/test-reports")
    endif()
endif()
