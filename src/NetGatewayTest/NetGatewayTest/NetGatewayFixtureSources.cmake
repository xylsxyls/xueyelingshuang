cmake_minimum_required(VERSION 3.15)
# 仅生成测试副本；生产源码和生产根完全不写入。
if(NOT NET_GATEWAY_REPOSITORY OR NOT NET_GATEWAY_FIXTURE_DIR)
    message(FATAL_ERROR "Specify NET_GATEWAY_REPOSITORY and NET_GATEWAY_FIXTURE_DIR")
endif()
get_filename_component(NET_GATEWAY_REPOSITORY "${NET_GATEWAY_REPOSITORY}" ABSOLUTE)
get_filename_component(NET_GATEWAY_FIXTURE_DIR "${NET_GATEWAY_FIXTURE_DIR}" ABSOLUTE)
get_filename_component(allowed_output "${NET_GATEWAY_REPOSITORY}/src/temp" REALPATH)
get_filename_component(resolved_output "${NET_GATEWAY_FIXTURE_DIR}" REALPATH)
string(FIND "${resolved_output}/" "${allowed_output}/" output_prefix)
if(NOT output_prefix EQUAL 0 OR resolved_output STREQUAL allowed_output)
    message(FATAL_ERROR "Fixture output must be a child directory of repository/src/temp")
endif()
file(MAKE_DIRECTORY "${NET_GATEWAY_FIXTURE_DIR}")
file(LOCK "${NET_GATEWAY_FIXTURE_DIR}/generation.lock" GUARD PROCESS TIMEOUT 60)

# 同一批客户端、服务端、业务测试及 Wasm SDK 使用这份独立根。
set(CMAKE_CURRENT_BINARY_DIR "${NET_GATEWAY_FIXTURE_DIR}")
include("${NET_GATEWAY_REPOSITORY}/src/NetServerManagerTest/NetServerManagerTest/NetServerFixtureAuthority.cmake")
file(READ "${fixture_dir}/ca.pem" test_public)
file(READ "${fixture_dir}/FixtureAuthority.h" test_authority)
string(REGEX MATCH "g_fixtureKey\\[\\] = R\"PEM\\(([^)]+)\\)PEM\"" matched_key "${test_authority}")
if(NOT matched_key)
    message(FATAL_ERROR "Cannot read isolated fixture signing material")
endif()
set(test_private "${CMAKE_MATCH_1}")

# 为同一批次生成固定的独立注册凭据，重新构建时保留。
set(credential_path "${NET_GATEWAY_FIXTURE_DIR}/enrollment.hex")
if(NOT EXISTS "${credential_path}")
    execute_process(COMMAND "${NET_PEER_FIXTURE_OPENSSL}" rand -hex 32
        RESULT_VARIABLE random_result OUTPUT_VARIABLE credential ERROR_QUIET)
    string(STRIP "${credential}" credential)
    if(NOT random_result STREQUAL "0")
        message(FATAL_ERROR "Cannot generate isolated enrollment credential")
    endif()
    file(WRITE "${credential_path}" "${credential}")
endif()
file(READ "${credential_path}" credential)
string(LENGTH "${credential}" credential_length)
if(NOT credential_length EQUAL 64 OR NOT credential MATCHES "^[0-9a-fA-F]+$")
    message(FATAL_ERROR "Invalid isolated enrollment credential")
endif()
string(REGEX REPLACE "([0-9a-fA-F][0-9a-fA-F])" "0x\\1," credential_bytes "${credential}")

function(write_generated filename contents)
    set(path "${NET_GATEWAY_FIXTURE_DIR}/${filename}")
    # configure_file COPYONLY 保留无变化文件时间戳，避免每次构建都重编译。
    file(WRITE "${path}.pending" "${contents}")
    configure_file("${path}.pending" "${path}" COPYONLY)
    file(REMOVE "${path}.pending")
endfunction()

function(replace_declaration input filename identifier replacement)
    file(READ "${input}" source)
    string(REGEX MATCHALL "${identifier}" declarations "${source}")
    list(LENGTH declarations count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one declaration in ${filename}")
    endif()
    string(REGEX REPLACE "(${identifier}[ \t\r\n]*=)[^;]+;" "\\1\n${replacement};" generated "${source}")
    if(generated STREQUAL source)
        message(FATAL_ERROR "Cannot isolate credentials in ${filename}")
    endif()
    write_generated("${filename}" "${generated}")
endfunction()

replace_declaration(
    "${NET_GATEWAY_REPOSITORY}/src/NetInterface/NetInterface/src/NetInterface.cpp"
    NetInterface.cpp "g_networkAuthority\\[\\]" "R\"PEM(${test_public})PEM\"")
replace_declaration(
    "${NET_GATEWAY_REPOSITORY}/src/NetServerManager/NetServerManager/NetGatewayAuthority.cpp"
    NetGatewayAuthority.cpp "g_gatewaySigningKey\\[\\]" "R\"PEM(${test_private})PEM\"")
replace_declaration(
    "${NET_GATEWAY_REPOSITORY}/src/NetServerManager/NetServerManager/NetServerEnrollment.cpp"
    NetServerEnrollment.cpp "const uint8_t credential\\[32\\]" "{${credential_bytes}}")
message(STATUS "Prepared isolated gateway test sources")