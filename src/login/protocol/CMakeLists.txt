# SPDX-License-Identifier: MIT
# The login protocol of the clients 1.12.1, 2.4.3 and 3.3.5a, without input or output.
add_library(cm_login_protocol STATIC Builds.cpp ClientData.cpp Clients.cpp LoginSession.cpp MemorySources.cpp Protocol.cpp RealmList.cpp
    SessionProof.cpp)
add_library(cm::login_protocol ALIAS cm_login_protocol)
target_include_directories(cm_login_protocol PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_login_protocol PUBLIC cxx_std_23)
target_link_libraries(cm_login_protocol PUBLIC cm::bytes cm::crypto cm::link PRIVATE cm_warnings)

# The client's side, for the tests and the fuzzers of every part of the login: bytes in, bytes out, no socket.
if(CM_TESTS OR CM_FUZZ)
    add_library(cm_login_testing STATIC testing/TestClient.cpp testing/TestWorld.cpp)
    add_library(cm::login_testing ALIAS cm_login_testing)
    target_link_libraries(cm_login_testing PUBLIC cm::login_protocol PRIVATE cm_warnings)
endif()

cm_add_test(cm_login_protocol_tests DOMAINS login
    SOURCES tests/LoginTests.cpp tests/ProtocolTests.cpp tests/RealmListTests.cpp tests/ClientBytesTests.cpp
    LIBS cm::login_testing)

cm_add_fuzzer(cm_login_fuzz_packets SOURCES fuzz/FuzzLoginPackets.cpp LIBS cm::login_protocol)
cm_add_fuzzer(cm_login_fuzz_session SOURCES fuzz/FuzzLoginSession.cpp LIBS cm::login_testing)
