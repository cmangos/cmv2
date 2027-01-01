# SPDX-License-Identifier: MIT
# The service: its port (LoginServer, Admission), its memory, the game sessions and the door of the relay and of the map (Sessions, RelayDoor, Worlds), its database's threads (Disk), and all of it together.
add_library(cm_login_admission STATIC Admission.cpp) # the relay limits the addresses in the same way
add_library(cm::login_admission ALIAS cm_login_admission)
target_include_directories(cm_login_admission PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_login_admission PUBLIC cm::login_db cm::store PRIVATE cm_warnings)

add_library(cm_login_server STATIC Disk.cpp LoginServer.cpp LoginService.cpp Memory.cpp RelayDoor.cpp Sessions.cpp StoreLink.cpp Trash.cpp Worlds.cpp)
add_library(cm::login_server ALIAS cm_login_server)
target_include_directories(cm_login_server PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_login_server PUBLIC cm::admin cm::centre cm::link cm::log cm::login_admission cm::login_api cm::login_db cm::login_protocol cm::rules_game cm::store
    cm::supervise PRIVATE cm::crypto cm::paths cm_warnings)

cm_add_test(cm_login_admission_tests DOMAINS login SOURCES tests/AdmissionTests.cpp LIBS cm::login_server cm::login_testing)
cm_add_test(cm_login_service_tests DOMAINS login DISK PARTS 2 SOURCES tests/ServiceTests.cpp TIMEOUT 200
    LIBS cm::login_server cm::login_testing cm::link_testing cm::crypto)
cm_add_test(cm_login_session_tests DOMAINS login SOURCES tests/SessionTests.cpp LIBS cm::login_server cm::crypto)
