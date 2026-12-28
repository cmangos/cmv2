# SPDX-License-Identifier: MIT
# The local API of every service: its messages (Envelope), the command tables and the generic commands (Commands, Generic), the
# dispatcher, the server on a local socket (ApiServer, Socket), and who answers which domain, on which socket (Services).
include("${PROJECT_SOURCE_DIR}/cmake/CmBoost.cmake") # Asio, JSON
if(WIN32)
    set(system src/PeerWindows.cpp)
else()
    set(system src/PeerPosix.cpp)
endif()

add_library(cm_json STATIC src/Json.cpp) # not our code: without our warnings
add_library(cm::json ALIAS cm_json)
target_link_libraries(cm_json PUBLIC cm::boost)
target_compile_features(cm_json PUBLIC cxx_std_23)

add_library(cm_admin STATIC ${system} src/ApiServer.cpp src/Client.cpp src/Commands.cpp src/Dispatcher.cpp src/Envelope.cpp src/Generic.cpp
    src/Services.cpp src/Socket.cpp)
add_library(cm::admin ALIAS cm_admin)
target_include_directories(cm_admin PUBLIC include)
target_link_libraries(cm_admin PUBLIC cm::boost cm::bytes cm::json cm::log cm::store PRIVATE cm::paths cm_warnings)
target_compile_features(cm_admin PUBLIC cxx_std_23)
if(WIN32)
    target_link_libraries(cm_admin PRIVATE advapi32 ws2_32)
endif()

cm_add_test(cm_admin_tests DOMAINS admin SOURCES tests/AdminTests.cpp LIBS cm::admin cm::paths)

cm_add_fuzzer(cm_admin_fuzz_api SOURCES fuzz/FuzzApi.cpp LIBS cm::admin)
