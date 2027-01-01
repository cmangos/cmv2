# SPDX-License-Identifier: MIT
# Launching and watching the processes of the server.
if(WIN32)
    set(system src/PlatformWindows.cpp src/ProcessWindows.cpp)
else()
    set(system src/PlatformPosix.cpp src/ProcessPosix.cpp)
endif()
find_package(Threads REQUIRED)

add_library(cm_supervise STATIC ${system} src/CentreKeys.cpp src/ChildAuthority.cpp src/LaunchInfo.cpp src/LogFollowers.cpp
    src/LogOrders.cpp src/PortFile.cpp src/Profiles.cpp
    src/Records.cpp src/ServiceRuntime.cpp src/Settings.cpp src/SupervisedLink.cpp src/Supervisor.cpp src/Watchdog.cpp)
add_library(cm::supervise ALIAS cm_supervise)
target_include_directories(cm_supervise PUBLIC include)
target_compile_features(cm_supervise PUBLIC cxx_std_23)
target_link_libraries(cm_supervise PUBLIC cm::bytes cm::link cm::log cm::paths cm::store Threads::Threads PRIVATE cm_warnings)

if(CM_TESTS)
    add_executable(cm_supervise_child tests/Child.cpp)
    cm_program(cm_supervise_child)
    target_link_libraries(cm_supervise_child PRIVATE cm_test_support cm_warnings)
    # A supervised process, whose behaviour the tests choose; a supervisor of its own process, that they kill.
    foreach(name fake_child test_supervisor)
        string(REPLACE "fake_child" "FakeChild" file "${name}")
        string(REPLACE "test_supervisor" "TestSupervisor" file "${file}")
        add_executable(cm_supervise_${name} tests/${file}.cpp)
        cm_program(cm_supervise_${name})
        target_link_libraries(cm_supervise_${name} PRIVATE cm::supervise cm_warnings)
    endforeach()
endif()
cm_add_test(cm_supervise_tests DOMAINS supervise DISK PARTS 6 SOURCES tests/LaunchInfoTests.cpp tests/LogFollowTests.cpp tests/LogOrdersTests.cpp
    tests/ProcessTests.cpp tests/RuntimeTests.cpp tests/SupervisorTests.cpp tests/UnitTests.cpp LIBS cm::supervise cm::json cm::paths)
if(TARGET cm_supervise_tests)
    add_dependencies(cm_supervise_tests cm_supervise_child cm_supervise_fake_child cm_supervise_test_supervisor)
endif()

cm_add_fuzzer(cm_supervise_fuzz_launch_info SOURCES fuzz/FuzzLaunchInfo.cpp LIBS cm::supervise)
