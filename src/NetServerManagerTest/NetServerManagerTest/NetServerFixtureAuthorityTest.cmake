cmake_minimum_required(VERSION 3.15)

string(RANDOM LENGTH 24 token)
set(root "${CMAKE_CURRENT_BINARY_DIR}/NetServerAuthority-${token}")
if(EXISTS "${root}")
    message(FATAL_ERROR "Fixture authority test directory already exists")
endif()
set(fixture "${root}/service-fixture")
set(public "${fixture}/ca.pem")
set(header "${fixture}/FixtureAuthority.h")
file(MAKE_DIRECTORY "${fixture}")

function(fail reason)
    file(REMOVE_RECURSE "${root}")
    message(FATAL_ERROR "${reason}")
endfunction()

function(run)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${root}" RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result STREQUAL "0")
        fail("Fixture authority test command failed: ${ARGV0} ${ARGV1}")
    endif()
endfunction()

function(prepare)
    run("${CMAKE_COMMAND}" "-DNET_PEER_FIXTURE_OPENSSL=${OPENSSL}" -P
        "${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureAuthority.cmake")
endfunction()

# 用公开根独立检查头文件中的签发私钥：对本用例的消息签名，再用证书公钥验签。
function(check_pair)
    file(READ "${public}" ca)
    file(READ "${header}" contents)
    string(FIND "${contents}" "g_fixtureCA[] = R\"PEM(${ca})PEM\";" position)
    string(REGEX MATCH "g_fixtureKey\\[\\] = R\"PEM\\(([^)]+)\\)PEM\"" match "${contents}")
    if(position EQUAL -1 OR NOT match)
        fail("The generated header and public test root disagree")
    endif()
    file(WRITE "${root}/check.key" "${CMAKE_MATCH_1}")
    file(WRITE "${root}/challenge" "fixture authority test message")
    run("${OPENSSL}" dgst -sha256 -sign check.key -out signature challenge)
    run("${OPENSSL}" x509 -in "${public}" -pubkey -noout -out check.pub)
    run("${OPENSSL}" dgst -sha256 -verify check.pub -signature signature challenge)
    run("${OPENSSL}" verify -CAfile "${public}" "${public}")
    file(REMOVE "${root}/check.key")
endfunction()

# 生成仅在 2000 年有效、公私钥匹配的根；验证在有效期内签名正确。
file(WRITE "${root}/db" "")
file(WRITE "${root}/serial" "01\n")
file(WRITE "${root}/authority.cnf"
    "[ca]\ndefault_ca=local\n[local]\ndatabase=db\nserial=serial\nnew_certs_dir=.\n"
    "default_md=sha256\npolicy=names\nx509_extensions=extensions\n[names]\ncommonName=supplied\n"
    "[extensions]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n")
run("${OPENSSL}" req -new -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes
    -subj "/CN=Expired isolated QA root" -keyout expired.key -out expired.req)
run("${OPENSSL}" ca -batch -notext -selfsign -config authority.cnf -keyfile expired.key -in expired.req
    -startdate 20000101000000Z -enddate 20001231235959Z -out "${public}")
run("${OPENSSL}" verify -attime 962409600 -CAfile "${public}" "${public}")
file(READ "${public}" fixture_ca)
file(READ "${root}/expired.key" fixture_key)
configure_file("${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureAuthorityTemplate.h" "${header}" @ONLY)
unset(fixture_key)
file(SHA256 "${public}" expired_hash)
prepare()
file(SHA256 "${public}" renewed_hash)
if(expired_hash STREQUAL renewed_hash)
    fail("Reconfiguration reused the expired isolated test root")
endif()
check_pair()
file(SHA256 "${header}" first_header)
file(WRITE "${fixture}/FixtureAuthority-new.h" "interrupted test header\n")
prepare()
file(SHA256 "${public}" next_hash)
file(SHA256 "${header}" next_header)
if(NOT renewed_hash STREQUAL next_hash OR NOT first_header STREQUAL next_header OR EXISTS "${fixture}/FixtureAuthority-new.h")
    fail("Valid test authority reuse changed published files or left a staged header")
endif()

# OpenSSL 工具出错，且暂存目录有未完成的输出时，既有可用材料必须完整保留。
file(WRITE "${fixture}/ca-new.pem" "interrupted test certificate\n")
execute_process(COMMAND "${CMAKE_COMMAND}" "-DNET_PEER_FIXTURE_OPENSSL=${CMAKE_COMMAND}" -P
    "${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureAuthority.cmake" WORKING_DIRECTORY "${root}"
    RESULT_VARIABLE rejected OUTPUT_QUIET ERROR_QUIET)
file(SHA256 "${public}" after_failure)
file(SHA256 "${header}" header_after_failure)
if(rejected STREQUAL "0" OR NOT after_failure STREQUAL renewed_hash OR NOT header_after_failure STREQUAL first_header OR
   EXISTS "${fixture}/ca-new.pem" OR EXISTS "${fixture}/ca-new.key" OR EXISTS "${fixture}/FixtureAuthority-new.h")
    fail("An authority preparation error changed published or left staged materials")
endif()

file(WRITE "${public}" "unparseable test certificate\n")
prepare()
check_pair()
file(SHA256 "${public}" repaired_hash)
if(repaired_hash STREQUAL renewed_hash)
    fail("A malformed public test root was not renewed")
endif()

# 用有效的新证书和另一把测试私钥构成不匹配对，必须重新准备。
file(READ "${public}" fixture_ca)
file(READ "${root}/expired.key" fixture_key)
configure_file("${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureAuthorityTemplate.h" "${header}" @ONLY)
unset(fixture_key)
prepare()
check_pair()
file(REMOVE_RECURSE "${root}")