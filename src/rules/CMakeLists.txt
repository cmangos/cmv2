# SPDX-License-Identifier: MIT
# How the game works, and what somebody wants otherwise.
#   Rules.h       the rules that are a number each, and their final values
#   Database.h    the original and the changes, apart
#   Watch.h       reads them again when somebody changed them
add_library(cm_rules STATIC Database.cpp Watch.cpp)
add_library(cm::rules ALIAS cm_rules)
target_include_directories(cm_rules PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_rules PUBLIC cxx_std_23)
target_link_libraries(cm_rules PUBLIC cm::bytes cm::store PRIVATE cm_warnings)

cm_add_test(cm_rules_tests DOMAINS rules SOURCES tests/RulesTests.cpp LIBS cm::rules)
if(TARGET cm_rules_tests)
    foreach(engine mysql postgresql) # skipped without the address of a server
        add_test(NAME cm_rules_tests_${engine} COMMAND cm_rules_tests)
        set_tests_properties(cm_rules_tests_${engine} PROPERTIES TIMEOUT 300 LABELS rules SKIP_RETURN_CODE 77
            ENVIRONMENT CM_TEST_ENGINE=${engine})
    endforeach()
endif()
