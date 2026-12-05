# 原生测试统一生成独立凭据；库依赖仍由外部 SDK 预先提供。
set(NET_GATEWAY_FIXTURE_DIR "${native_repository}/src/temp/NetGatewayTest/fixtures/shared/generated"
    CACHE PATH "Shared isolated credentials for matching native and Wasm test builds")
set(NET_GATEWAY_TEST_OPENSSL "" CACHE FILEPATH "Host OpenSSL CLI for isolated fixtures")
set(fixture_openssl_argument)
if(NET_GATEWAY_TEST_OPENSSL)
    list(APPEND fixture_openssl_argument "-DNET_PEER_FIXTURE_OPENSSL=${NET_GATEWAY_TEST_OPENSSL}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DNET_GATEWAY_REPOSITORY=${native_repository}"
    "-DNET_GATEWAY_FIXTURE_DIR=${NET_GATEWAY_FIXTURE_DIR}" ${fixture_openssl_argument}
    -P "${CMAKE_CURRENT_LIST_DIR}/NetGatewayFixtureSources.cmake"
    RESULT_VARIABLE fixture_generation)
if(NOT fixture_generation STREQUAL "0")
    message(FATAL_ERROR "Cannot prepare isolated gateway test credentials")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/NetGatewayFixtureSources.cmake"
    "${native_repository}/src/NetServerManagerTest/NetServerManagerTest/NetServerFixtureAuthority.cmake"
    "${native_repository}/src/NetServerManagerTest/NetServerManagerTest/NetServerFixtureAuthorityTemplate.h"
    "${native_repository}/src/NetInterface/NetInterface/src/NetInterface.cpp"
    "${native_repository}/src/NetServerManager/NetServerManager/NetGatewayAuthority.cpp"
    "${native_repository}/src/NetServerManager/NetServerManager/NetServerEnrollment.cpp")