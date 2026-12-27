# SPDX-License-Identifier: MIT
# Launching and watching the processes of the server.
if(WIN32)
    set(system src/PlatformWindows.cpp src/ProcessWindows.cpp)
else()
    set(system src/PlatformPosix.cpp src/ProcessPosix.cpp)
endif()
find_package(Threads REQUIRED)

add_library(cm_supervise STATIC ${system})
add_library(cm::supervise ALIAS cm_supervise)
target_include_directories(cm_supervise PUBLIC include)
target_compile_features(cm_supervise PUBLIC cxx_std_23)
target_link_libraries(cm_supervise PUBLIC cm::bytes Threads::Threads PRIVATE cm_warnings)

if(CM_TESTS)
    add_executable(cm_supervise_child tests/Child.cpp)
    target_link_libraries(cm_supervise_child PRIVATE cm_warnings)
endif()
cm_add_test(cm_supervise_tests DOMAINS supervise SOURCES tests/ProcessTests.cpp LIBS cm::supervise cm::paths)
if(TARGET cm_supervise_tests)
    add_dependencies(cm_supervise_tests cm_supervise_child)
endif()
