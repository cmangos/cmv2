# SPDX-License-Identifier: MIT
# The tables of the login service, and what it reads and writes in them.
add_library(cm_login_db STATIC Accounts.cpp Database.cpp Image.cpp Settings.cpp Trash.cpp)
add_library(cm::login_db ALIAS cm_login_db)
target_include_directories(cm_login_db PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_login_db PUBLIC cxx_std_23)
target_link_libraries(cm_login_db PUBLIC cm::bytes cm::crypto cm::login_protocol cm::rules cm::store PRIVATE cm::link cm_warnings)

if(CM_TESTS)
    # A database filled for the tests: accounts of every kind, realms of every expansion.
    add_library(cm_login_testdata STATIC tests/TestData.cpp)
    target_link_libraries(cm_login_testdata PUBLIC cm::login_db cm_test_support PRIVATE cm_warnings)
endif()

# cm_login_add_tests(<name> ...): as cm_add_test, once for each engine. Those of the servers are skipped without their address
# (CM_TEST_MYSQL, CM_TEST_POSTGRESQL).
function(cm_login_add_tests name)
    cm_add_test(${name} DOMAINS login TIMEOUT 300 ${ARGN})
    if(TARGET ${name})
        foreach(engine mysql postgresql)
            add_test(NAME ${name}_${engine} COMMAND ${name})
            set_tests_properties(${name}_${engine} PROPERTIES TIMEOUT 600 LABELS login SKIP_RETURN_CODE 77
                ENVIRONMENT CM_TEST_ENGINE=${engine})
        endforeach()
    endif()
endfunction()

cm_login_add_tests(cm_login_db_tests
    SOURCES tests/DbTests.cpp tests/AccountsTests.cpp tests/PortabilityTests.cpp tests/TrashTests.cpp
    LIBS cm_login_testdata cm::login_testing)
if(TARGET cm_login_db_tests)
    target_compile_definitions(cm_login_db_tests PRIVATE CM_LOGIN_SOURCE_DIR="${PROJECT_SOURCE_DIR}/src/login")
endif()
