# SPDX-License-Identifier: MIT
# The one program of the server, cm: what is asked on its command line, and what it starts.
add_library(cm_app STATIC CommandLine.cpp)
target_include_directories(cm_app PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(cm_app PRIVATE CM_VERSION="${PROJECT_VERSION}")
target_link_libraries(cm_app PUBLIC cm::admin cm::link PRIVATE cm::cli cm::paths cm_warnings)

add_executable(cm Main.cpp)
cm_program(cm)
target_link_libraries(cm PRIVATE cm_app cm::centre cm::cli cm::login_server cm::map cm::relay cm::social cm::vault_server cm::web_server cm_warnings)

# The administration page: copied beside the program. It is kept built (web/dist): Node.js is only for who changes it.
set(CM_WEB_PAGE "${PROJECT_SOURCE_DIR}/web/dist" CACHE PATH "Folder of the built administration page, copied to web beside cm")
add_custom_target(cm_web_page ALL
    COMMAND "${CMAKE_COMMAND}" "-DFROM=${CM_WEB_PAGE}" "-DTO=$<TARGET_FILE_DIR:cm>/web" -P "${PROJECT_SOURCE_DIR}/cmake/CopyPage.cmake"
    VERBATIM)
add_dependencies(cm cm_web_page) # who builds cm alone has it too

# Our own tables of the game, which the server reads: copied beside the program too.
file(GLOB CM_TABLES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/data/*.txt")
add_custom_target(cm_tables ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:cm>/tables"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${CM_TABLES} "$<TARGET_FILE_DIR:cm>/tables"
    VERBATIM)
add_dependencies(cm cm_tables)

cm_add_test(cm_app_tests DOMAINS app SOURCES tests/CommandLineTests.cpp LIBS cm_app)
cm_add_test(cm_command_tests DOMAINS app cli SOURCES tests/CommandTests.cpp TIMEOUT 400
    LIBS cm::admin cm::bzip2 cm::centre cm::crypto cm::extract_db cm::extract_manifest cm::game_client cm::gamedata cm::link cm::link_testing cm::login_db cm::login_testing cm::paths cm::supervise cm::store cm::vault_db cm::web_db cm::zlib)
if(CM_TESTS)
    add_dependencies(cm_command_tests cm)
    add_test(NAME cm_prints_its_version COMMAND cm --version)
    set_tests_properties(cm_prints_its_version PROPERTIES LABELS app TIMEOUT 10
        PASS_REGULAR_EXPRESSION "^cm ${PROJECT_VERSION}[\r\n]+$")
endif()
