# SPDX-License-Identifier: MIT
# A character's characteristics: numbers in, numbers out. No world, no database, no network, no clock.
#   Modifiers.h   what changes them: a list, and its sums, made again from nothing each time
#   Sources.h     where the list comes from: the items worn, their enchantments and sets, the effects of auras
#   Stats.h       the computation: attributes, health, mana, armour, power, damage, chances, ratings, what comes back
add_library(cm_game_stats STATIC Modifiers.cpp Sources.cpp Stats.cpp)
add_library(cm::game_stats ALIAS cm_game_stats)
target_include_directories(cm_game_stats PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_stats PUBLIC cm::gamedata cm::link PRIVATE cm_warnings)
target_compile_features(cm_game_stats PUBLIC cxx_std_23)

# On official characters written in the tests. CM_REAL_CLIENT_DATA (where cm_extract wrote) and CM_REAL_CHARACTERS (a file of
# characters read on the network, with the numbers of their items) add many more; they are no one's but their owner's.
cm_add_test(cm_game_stats_tests DOMAINS stats game
    SOURCES tests/Main.cpp tests/RealCharactersTests.cpp tests/StatsTests.cpp
    LIBS cm::game_stats cm::game_spells cm::extract_manifest cm::paths)
if(TARGET cm_game_stats_tests)
    target_compile_definitions(cm_game_stats_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
