# SPDX-License-Identifier: MIT
# The centre: the supervisor (Run, Centre, its database, its commands) and what its three services have in common (Service).
if(WIN32)
    set(system CloseWatchWindows.cpp)
else()
    set(system CloseWatchPosix.cpp)
endif()
add_library(cm_centre STATIC ${system} Centre.cpp Commands.cpp Database.cpp Notify.cpp Run.cpp SelfWatch.cpp Service.cpp)
add_library(cm::centre ALIAS cm_centre)
target_include_directories(cm_centre PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(cm_centre PUBLIC CM_VERSION="${PROJECT_VERSION}")
target_link_libraries(cm_centre PUBLIC cm::admin cm::link cm::log cm::paths cm::store cm::supervise PRIVATE cm_warnings)

if(CM_TESTS)
    # The program of the tests: the real supervisor, and services that misbehave when they are asked to.
    add_executable(cm_centre_program tests/Program.cpp)
    cm_program(cm_centre_program)
    target_link_libraries(cm_centre_program PRIVATE cm::centre cm_test_support cm_warnings)
endif()
cm_add_test(cm_centre_tests DOMAINS centre DISK PARTS 4 SOURCES tests/CentreTests.cpp TIMEOUT 300
    LIBS cm::centre cm::link_testing)
if(TARGET cm_centre_tests)
    add_dependencies(cm_centre_tests cm_centre_program)
endif()
