include("${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureAuthority.cmake")
add_executable(NetPeerServiceFixture "${CMAKE_CURRENT_LIST_DIR}/NetPeerServiceFixture.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/NetServerFixtureIssue.cpp")
target_include_directories(NetPeerServiceFixture PRIVATE "${fixture_dir}")