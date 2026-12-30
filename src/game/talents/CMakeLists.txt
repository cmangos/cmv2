# SPDX-License-Identifier: MIT
# The talents of a character and its glyphs: tables and numbers in, an answer out. No world, no database, no network, no clock.
#   Tree.h    the trees of the classes, the glyphs, their sockets, from the client's data
#   Rules.h   how many points, what may be learned with them, what it costs to forget it all
add_library(cm_game_talents STATIC Rules.cpp Tree.cpp)
add_library(cm::game_talents ALIAS cm_game_talents)
target_include_directories(cm_game_talents PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_talents PUBLIC cm::gamedata cm::link PRIVATE cm_warnings)
target_compile_features(cm_game_talents PUBLIC cxx_std_23)

# On trees written here; on the client's too if CM_REAL_CLIENT_DATA says where they are.
cm_add_test(cm_game_talents_tests DOMAINS talents game
    SOURCES tests/Main.cpp tests/TalentsTests.cpp
    LIBS cm::game_talents cm::extract_manifest cm::paths)
