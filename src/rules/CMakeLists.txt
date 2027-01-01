# SPDX-License-Identifier: MIT
# How the game works, and what somebody wants otherwise.
#   Rules.h       the rules that are a number each, and their final values
#   Tables.h      the rules that are tables: what a level takes, what a new character begins with
#   Database.h    the original and the changes, apart, in the database of the realms
#   Wire.h        what is changed for a realm, as it is told to who plays by it
#   Climates.h    what the weather is like, place by place
#   Game.h        their originals, from the texts of data/, and what the maps make of them
add_library(cm_rules STATIC Database.cpp Tables.cpp)
add_library(cm::rules ALIAS cm_rules)
target_include_directories(cm_rules PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_rules PUBLIC cxx_std_23)
target_link_libraries(cm_rules PUBLIC cm::bytes cm::store PRIVATE cm_warnings)

include("${PROJECT_SOURCE_DIR}/cmake/CmEmbed.cmake")
set(CM_RULE_TEXTS base_attributes base_pools experience explore_experience flight_junctions flight_mounts power_shares ships start_bars start_places start_stats weather)
list(TRANSFORM CM_RULE_TEXTS PREPEND "${PROJECT_SOURCE_DIR}/data/")
list(TRANSFORM CM_RULE_TEXTS APPEND ".txt")
cm_embed("${CMAKE_CURRENT_BINARY_DIR}/Texts.cpp" cm::rules::text ${CM_RULE_TEXTS})
add_library(cm_rules_game STATIC Climates.cpp Game.cpp Wire.cpp "${CMAKE_CURRENT_BINARY_DIR}/Texts.cpp")
add_library(cm::rules_game ALIAS cm_rules_game)
target_link_libraries(cm_rules_game PUBLIC cm::game_combat cm::game_rewards cm::gamedata cm::link cm::rules PRIVATE cm_warnings)

cm_add_test(cm_rules_tests DOMAINS rules SOURCES tests/RulesTests.cpp LIBS cm::rules cm::rules_game)
if(TARGET cm_rules_tests)
    target_compile_definitions(cm_rules_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
    foreach(engine mysql postgresql) # skipped without the address of a server
        add_test(NAME cm_rules_tests_${engine} COMMAND cm_rules_tests)
        set_tests_properties(cm_rules_tests_${engine} PROPERTIES TIMEOUT 300 LABELS rules SKIP_RETURN_CODE 77
            ENVIRONMENT CM_TEST_ENGINE=${engine})
    endforeach()
endif()
