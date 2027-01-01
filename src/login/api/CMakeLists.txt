# SPDX-License-Identifier: MIT
# Its commands: accounts, bans, realms, the rules of the game.
add_library(cm_login_api STATIC Admin.cpp Commands.cpp Rules.cpp)
add_library(cm::login_api ALIAS cm_login_api)
target_compile_features(cm_login_api PUBLIC cxx_std_23)
target_link_libraries(cm_login_api PUBLIC cm::admin cm::login_db cm::login_protocol PRIVATE cm::link cm::rules_game cm_warnings)

cm_add_test(cm_login_api_tests DOMAINS login TIMEOUT 300 SERVERS 600 SOURCES tests/ApiTests.cpp LIBS cm::login_api cm_login_testdata)
if(TARGET cm_login_api_tests)
    # The fuzzer's starting corpus, checked by the tests: it must stay made of valid requests.
    target_compile_definitions(cm_login_api_tests PRIVATE CM_LOGIN_FUZZ_SEEDS="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/seeds")
endif()

cm_add_fuzzer(cm_login_fuzz_admin SOURCES fuzz/FuzzAdmin.cpp LIBS cm::login_api)
