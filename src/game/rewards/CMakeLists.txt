# SPDX-License-Identifier: MIT
# What a quest or a kill is worth: numbers in, numbers out. No world, no database, no network, no clock.
#   Quests.h   the experience and the money of a quest, from two tables by its level and its difficulty
#   Kills.h    the experience of a kill, alone or in a group
add_library(cm_game_rewards STATIC Kills.cpp Quests.cpp)
add_library(cm::game_rewards ALIAS cm_game_rewards)
target_include_directories(cm_game_rewards PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_rewards PUBLIC cm::link PRIVATE cm::gamedata cm_warnings)
target_compile_features(cm_game_rewards PUBLIC cxx_std_23)

# On tables invented here: those of the original game are no one's but their owner's.
cm_add_test(cm_game_rewards_tests DOMAINS rewards game
    SOURCES tests/Main.cpp tests/KillsTests.cpp tests/QuestsTests.cpp
    LIBS cm::game_rewards)
