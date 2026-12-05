# 桌面进程夹具复用当前管理器源码，隔离系统边界和测试凭据；服务端可选透明观察额度输入及终态。
set(gateway_fixture_bin "${CMAKE_CURRENT_BINARY_DIR}/fixture-bin")
# 独立进程入口按同目录查找探针、监督器和模块；仅复制测试工具到夹具目录。
set(gateway_fixture_tools NetGatewayTest NetTestProcessSupervisor NetGatewayTest-proto
    NetGatewayTest-interface NetGatewayTest-sdk NetGatewayTest-tls NetGatewayTest-wire NetGatewayTest-sender)
set(gateway_fixture_images)
foreach(tool IN LISTS gateway_fixture_tools)
    list(APPEND gateway_fixture_images "$<TARGET_FILE:${tool}>")
endforeach()
add_custom_target(NetGatewayFixtureTools
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${gateway_fixture_bin}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${gateway_fixture_images} "${gateway_fixture_bin}"
    DEPENDS ${gateway_fixture_tools}
    VERBATIM)

function(add_gateway_fixture role output_name)
    # 源文件登记来自原VS工程；登记变更必须触发CMake重配，避免继续链接已移出的翻译单元。
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/NetGatewayFixture${role}.vcxproj")
    file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/NetGatewayFixture${role}.vcxproj" items REGEX "<ClCompile Include=")
    set(sources)
    foreach(item IN LISTS items)
        string(REGEX MATCH "Include=\"([^\"]+)\"" matched "${item}")
        if(NOT matched)
            message(FATAL_ERROR "Invalid fixture source registration")
        endif()
        string(REPLACE "\\" "/" source "${CMAKE_MATCH_1}")
        string(REPLACE "$(NetGatewayFixtureGeneratedDir)" "${NET_GATEWAY_FIXTURE_DIR}" source "${source}")
        list(APPEND sources "${source}")
    endforeach()
    list(REMOVE_DUPLICATES sources)
    set(target "NetGatewayFixture${role}")
    add_executable(${target} ${sources})
    target_compile_definitions(${target} PRIVATE STATIC_LIB MBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h")
    target_compile_options(${target} PRIVATE "$<$<CONFIG:Release>:-O2>")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SDK_ROOT}/include"
        "${SDK_ROOT}/include/libuv"
        "${SDK_ROOT}/include/protobuf" "${SDK_ROOT}/include/mbedtls"
        "${native_repository}/src/NetInterface/NetInterface/src"
        "${native_repository}/src/NetClientManager/NetClientManager"
        "${native_repository}/src/NetServerManager/NetServerManager"
        "${native_repository}/src/AccountServer/AccountServer")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(${target} PRIVATE "-Wl,--start-group" ${native_prepared_libraries}
            "${SDK_ROOT}/lib/libmbedtls.a" "-Wl,--end-group" Threads::Threads ${CMAKE_DL_LIBS} rt)
        platform_test_link_linux_atomics(${target} PRIVATE)
        set_target_properties(${target} PROPERTIES BUILD_RPATH "$ORIGIN;${SDK_ROOT}/lib")
    else()
        target_link_libraries(${target} PRIVATE ${native_prepared_libraries} "${SDK_ROOT}/lib/libmbedtls.a"
            Threads::Threads ${CMAKE_DL_LIBS} "${native_security}" "${native_proc}")
    endif()
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${output_name}"
        RUNTIME_OUTPUT_DIRECTORY "${gateway_fixture_bin}$<0:>")
    add_dependencies(${target} NetGatewayFixtureTools)
endfunction()

add_gateway_fixture(Client NetClientManager1.2)
add_gateway_fixture(Server NetServerManager1.2)
add_gateway_fixture(Guard NetClientManagerGuard1.2)
option(NET_GATEWAY_TEST_ACCOUNT "Build the actual AccountServer fixture using prepared storage dependencies" OFF)
if(NET_GATEWAY_TEST_ACCOUNT)
    foreach(module Cini MysqlCpp)
        if(native_configuration STREQUAL "Debug")
            set(suffix d)
        else()
            set(suffix "")
        endif()
        find_library(account_${module} NAMES "${module}${suffix}" PATHS "${SDK_ROOT}/lib" NO_DEFAULT_PATH)
        if(NOT account_${module})
            message(FATAL_ERROR "Prepare the target ${module} storage library before enabling the AccountServer fixture")
        endif()
    endforeach()
    add_gateway_fixture(Account AccountServer)
    target_include_directories(NetGatewayFixtureAccount PRIVATE "${SDK_ROOT}/include/mysql-connector-cpp"
        "${SDK_ROOT}/include/mysqlclient")
    target_link_libraries(NetGatewayFixtureAccount PRIVATE "${account_Cini}" "${account_MysqlCpp}")
endif()