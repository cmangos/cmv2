# SPDX-License-Identifier: MIT
# The web service: who may come in (Access), the sessions, the built page (Pages), what the page may ask for (Orders), what
# the services write in their logs (LogTail), what they say of themselves (Watch) and what the page is told of it (ServerMap), HTTP
# and WebSocket (HttpServer), and all of it together (WebService).
add_library(cm_web_server STATIC Access.cpp HttpServer.cpp LogTail.cpp Orders.cpp Pages.cpp ServerMap.cpp Sessions.cpp Watch.cpp WebService.cpp)
add_library(cm::web_server ALIAS cm_web_server)
# Boost.Beast, only there, still has a part of the standard library that C++23 advises against.
if(MSVC)
    set_source_files_properties(HttpServer.cpp PROPERTIES COMPILE_DEFINITIONS _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING)
else()
    set_source_files_properties(HttpServer.cpp PROPERTIES COMPILE_OPTIONS -Wno-deprecated-declarations)
endif()
target_include_directories(cm_web_server PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_web_server PUBLIC cm::admin cm::centre cm::link cm::log cm::store cm::supervise cm::web_db
    PRIVATE cm::crypto cm::paths cm::web_gamedata cm_warnings)

cm_add_test(cm_web_rules_tests DOMAINS web SOURCES tests/RulesTests.cpp LIBS cm::web_server)
cm_add_test(cm_web_service_tests DOMAINS web DISK PARTS 3 SOURCES tests/ServiceTests.cpp TIMEOUT 200 LIBS cm::web_server cm::link_testing)
