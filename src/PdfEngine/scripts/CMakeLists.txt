#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.15)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

# Packaging kits without a native CloudRebuild backend build in a private SDK.
# Export only the consumer ABI and the runtime files through cmake --install.
if(PDFENGINE_PRIVATE_SDK)
    project(PdfEngineKit LANGUAGES C CXX)
    set(SDK_ROOT "${CMAKE_BINARY_DIR}/sdk" CACHE PATH "Private build inputs" FORCE)
    if(NOT PDFENGINE_KIT_TARGET)
        message(FATAL_ERROR "PDFENGINE_KIT_TARGET is required for a private SDK")
    endif()
    get_filename_component(repository "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "XUEYELINGSHUANG=${repository}/" "CLOUD_REBUILD_SDK_ROOT=${SDK_ROOT}"
        bash "${CMAKE_CURRENT_LIST_DIR}/before_PdfEngine.sh" "${PDFENGINE_KIT_TARGET}" dll release only
        RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Could not prepare PDFium for ${PDFENGINE_KIT_TARGET}")
    endif()
    if(APPLE)
        set(pdfium_input "$ENV{PDFIUM_LIBRARY}")
        if(NOT pdfium_input)
            set(pdfium_input "${SDK_ROOT}/lib/libpdfium.dylib")
        endif()
        execute_process(COMMAND xcrun lipo "${pdfium_input}" -verify_arch "${CMAKE_OSX_ARCHITECTURES}"
            RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "PDFium does not contain the requested Apple architecture")
        endif()
        execute_process(COMMAND xcrun otool -l "${pdfium_input}" OUTPUT_VARIABLE load_commands RESULT_VARIABLE status)
        string(REGEX MATCH "minos +([0-9.]+)" minimum "${load_commands}")
        if(NOT minimum)
            string(REGEX MATCH "LC_VERSION_MIN_[A-Z]+[\r\n]+[ \t]*cmdsize [0-9]+[\r\n]+[ \t]*version ([0-9.]+)" minimum "${load_commands}")
        endif()
        if(NOT status EQUAL 0 OR NOT minimum)
            message(FATAL_ERROR "Could not read the PDFium minimum OS version")
        endif()
        set(CMAKE_OSX_DEPLOYMENT_TARGET "${CMAKE_MATCH_1}" CACHE STRING "PDFium minimum OS" FORCE)
        file(WRITE "${CMAKE_BINARY_DIR}/apple-min.txt" "${CMAKE_OSX_DEPLOYMENT_TARGET}\n")
    endif()
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(DEBUGRELEASE release)
    set(DLLLIB lib)
    foreach(dep CStringManager CSystem)
        add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../${dep}/scripts" "${dep}")
    endforeach()
    set(DLLLIB dll)
    set(DEBUGRELEASE release)
endif()
if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME PdfEngined)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME PdfEngine)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -O2")
SET(CMAKE_BUILD_TYPE "Release")
endif()

if(CMAKE_TOOLCHAIN_FILE OR PDFENGINE_PRIVATE_SDK)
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

# Only the wrapper implementation includes the vendor headers.
set(pdfium_headers "${SDK_ROOT}/include/pdfium")
if(NOT "$ENV{PDFIUM_LIBRARY}" STREQUAL "")
    if(NOT "$ENV{PDFIUM_HEADERS}" STREQUAL "")
        set(pdfium_headers "$ENV{PDFIUM_HEADERS}")
    elseif(NOT "$ENV{PDFIUM_TOOLS_DIR}" STREQUAL "")
        set(pdfium_headers "$ENV{PDFIUM_TOOLS_DIR}/pdfium/include")
    else()
        set(pdfium_headers "${pdfengine_repository}/tools/pdfium/include")
    endif()
endif()
target_include_directories(${PROJECT_NAME} BEFORE PRIVATE "${pdfium_headers}")

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
foreach (EVERYLIBRARY ${LIBRARYLIST})
if(IS_ABSOLUTE "${EVERYLIBRARY}")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PRIVATE "${EVERYLIBRARY}")
else()
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PRIVATE "${SDK_ROOT}/lib/${EVERYLIBRARY}")
endif()
endforeach ()

if(PDFENGINE_PRIVATE_SDK)
    target_link_libraries(${PROJECT_NAME} PRIVATE CStringManager CSystem)
endif()

set(PDFIUM_LIBRARY "$ENV{PDFIUM_LIBRARY}" CACHE FILEPATH "Prepared PDFium library")
if(NOT PDFIUM_LIBRARY)
    find_library(pdfium_runtime NAMES pdfium "pdfiumstatic${BIT}"
        PATHS "${SDK_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    set(PDFIUM_LIBRARY "${pdfium_runtime}")
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE "${PDFIUM_LIBRARY}")

if(PDFENGINE_PRIVATE_SDK)
    set_target_properties(PdfEngine PROPERTIES INSTALL_RPATH "$ORIGIN")
    if(APPLE)
        set_target_properties(PdfEngine PROPERTIES INSTALL_RPATH "@loader_path" INSTALL_NAME_DIR "@rpath")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set_target_properties(PdfEngine PROPERTIES FRAMEWORK TRUE
            MACOSX_FRAMEWORK_IDENTIFIER org.xueyelingshuang.PdfEngine)
    endif()
    install(TARGETS PdfEngine LIBRARY DESTINATION lib FRAMEWORK DESTINATION Frameworks)
    get_filename_component(pdfium_name "${PDFIUM_LIBRARY}" NAME)
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT pdfium_name MATCHES "[.]a$")
        set(framework "${CMAKE_BINARY_DIR}/Frameworks/pdfium.framework")
        file(MAKE_DIRECTORY "${framework}")
        configure_file("${PDFIUM_LIBRARY}" "${framework}/pdfium" COPYONLY)
        string(TOLOWER "${CMAKE_OSX_SYSROOT}" sysroot)
        if(sysroot MATCHES "iphonesimulator")
            set(bundle_platform iPhoneSimulator)
        else()
            set(bundle_platform iPhoneOS)
        endif()
        string(CONFIGURE [=[<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
    <key>CFBundleIdentifier</key><string>org.xueyelingshuang.pdfium</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>CFBundlePackageType</key><string>FMWK</string>
    <key>CFBundleExecutable</key><string>pdfium</string>
    <key>CFBundleVersion</key><string>8035</string>
    <key>CFBundleShortVersionString</key><string>8035.0</string>
    <key>CFBundleSupportedPlatforms</key><array><string>@bundle_platform@</string></array>
    <key>MinimumOSVersion</key><string>@CMAKE_OSX_DEPLOYMENT_TARGET@</string>
</dict></plist>
]=] framework_plist @ONLY)
        file(WRITE "${framework}/Info.plist" "${framework_plist}")
        execute_process(COMMAND install_name_tool -id "@rpath/pdfium.framework/pdfium" "${framework}/pdfium" RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "Could not set the embedded PDFium framework install name")
        endif()
        set_property(TARGET PdfEngine PROPERTY LINK_LIBRARIES "CStringManager;CSystem;${framework}/pdfium")
        install(DIRECTORY "${framework}" DESTINATION Frameworks)
    elseif(APPLE AND NOT pdfium_name MATCHES "[.]a$")
        set(dylib "${CMAKE_BINARY_DIR}/runtime/libpdfium.dylib")
        configure_file("${PDFIUM_LIBRARY}" "${dylib}" COPYONLY)
        execute_process(COMMAND install_name_tool -id "@rpath/libpdfium.dylib" "${dylib}" RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "Could not set the bundled PDFium install name")
        endif()
        set_property(TARGET PdfEngine PROPERTY LINK_LIBRARIES "CStringManager;CSystem;${dylib}")
        install(FILES "${dylib}" DESTINATION lib)
    elseif(NOT pdfium_name MATCHES "[.]a$")
        install(FILES "${PDFIUM_LIBRARY}" DESTINATION lib)
    endif()
    set(public "${CMAKE_CURRENT_LIST_DIR}/../PdfEngine/src")
    foreach(header PdfEngineAPI PdfEngine PdfDocument PdfEngineBitmap PdfEnginePageRef PdfEnginePageSize)
        install(FILES "${public}/${header}.h" DESTINATION include/PdfEngine)
    endforeach()
    install(FILES "${public}/PdfEngineMacroDll.h" DESTINATION include/PdfEngine RENAME PdfEngineMacro.h)
endif()
