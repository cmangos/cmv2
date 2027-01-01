# SPDX-License-Identifier: MIT
# The link between the programs of the system (Version.h): frames and chunks, messages and their classes,
# TLS 1.3 with pinned keys, connections with priorities and backpressure, reconnection. The supervision of processes
# (launch block, the child's side of its supervisor link) is another part.
# Depends on Boost.Asio and OpenSSL.
include("${PROJECT_SOURCE_DIR}/cmake/CmBoost.cmake") # Asio
find_package(OpenSSL 3 REQUIRED GLOBAL)
find_package(Threads REQUIRED)

set(CM_LINK_SOURCES
    src/Authority.cpp
    src/Command.cpp
    src/Connection.cpp
    src/Drain.cpp
    src/DurableInbox.cpp
    src/DurableOutbox.cpp
    src/Frame.cpp
    src/Idempotent.cpp
    src/Invitation.cpp
    src/Keys.cpp
    src/LocalSocket.cpp
    src/Reconnector.cpp
    src/Strings.cpp
    src/Tls.cpp)

add_library(cm_link STATIC ${CM_LINK_SOURCES})
add_library(cm::link ALIAS cm_link)
target_include_directories(cm_link PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cm_link
    PUBLIC cm::bytes cm::boost OpenSSL::SSL OpenSSL::Crypto Threads::Threads
    PRIVATE cm::paths cm_warnings)
target_compile_features(cm_link PUBLIC cxx_std_23)

set(CM_LINK_TESTS
    tests/Main.cpp
    tests/ConnectionTests.cpp
    tests/FrameTests.cpp
    tests/MessageTests.cpp
    tests/KeyTests.cpp
    tests/LocalTests.cpp
    tests/TextTests.cpp
    tests/TlsTests.cpp)
# Test tools of the link, for the tests of every part (never linked into a program): the fault proxy, a TCP proxy
# that cuts, freezes, delays and slows; the ports of the test servers (outside the ephemeral range, reserved per test
# process, started again when taken anyway). Built with the tests only.
if(CM_TESTS)
    add_library(cm_link_testing STATIC testing/src/FaultProxy.cpp testing/src/Ports.cpp)
    add_library(cm::link_testing ALIAS cm_link_testing)
    target_include_directories(cm_link_testing PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/testing/include")
    target_link_libraries(cm_link_testing PUBLIC cm::link cm::boost Threads::Threads PRIVATE cm_warnings)
    target_compile_features(cm_link_testing PUBLIC cxx_std_23)
endif()

cm_add_test(cm_link_tests DOMAINS link SOURCES ${CM_LINK_TESTS} LIBS cm::link cm::paths)
# The same ones without the local socket, which two programs of one machine take by themselves.
if(CM_TESTS)
    add_test(NAME cm_link_tests_network COMMAND cm_link_tests)
    set_tests_properties(cm_link_tests_network PROPERTIES TIMEOUT 120 LABELS link ENVIRONMENT CM_TEST_TRANSPORT=network)
endif()
# The fault-injection bench: the link through the fault proxy; and the other test tool, the ports of the tests.
cm_add_test(cm_link_fault_tests DOMAINS link
    SOURCES tests/Main.cpp tests/FaultTests.cpp tests/PortsTests.cpp LIBS cm::link cm::link_testing)
# Reliability on top of the link: durable writes, keyed requests, commands, the drain. Its test receiver
# writes through cm::store (the link itself does not depend on it), in a process of its own that is killed (POSIX).
if(UNIX)
    cm_add_test(cm_link_reliability_tests DOMAINS link DISK SOURCES tests/ReliabilityTests.cpp
        LIBS cm::link cm::link_testing cm::paths cm::store)
endif()

# A character's rows (msg/gen/, generated): the generator's vectors, the
# registry by version, images and differences of each version.
cm_add_test(cm_link_row_tests DOMAINS link SOURCES tests/Main.cpp tests/RowTests.cpp LIBS cm::link)

cm_add_fuzzer(cm_link_fuzz_frames SOURCES fuzz/FuzzFrames.cpp LIBS cm::link)
cm_add_fuzzer(cm_link_fuzz_messages SOURCES fuzz/FuzzMessages.cpp LIBS cm::link)
cm_add_fuzzer(cm_link_fuzz_rows SOURCES fuzz/FuzzRows.cpp LIBS cm::link)
