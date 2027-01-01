# SPDX-License-Identifier: MIT
# What a character carries, and what it may do with it: numbers in, an answer out. No world, no database, no network, no clock.
#   Slots.h         its own places, by the clients' numbers
#   Kinds.h         what is read of the card of an item
#   Holdings.h      all that it has, each at its place, and what it asks of it: done, or why not
#   StartOutfit.h   what a new character has with it
#   Ids.h           the numbers of the items to come
add_library(cm_game_items STATIC Holdings.cpp Kinds.cpp StartOutfit.cpp)
add_library(cm::game_items ALIAS cm_game_items)
target_include_directories(cm_game_items PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_items PUBLIC cm::game_client cm::game_stats cm::gamedata cm::link PRIVATE cm_warnings)
target_compile_features(cm_game_items PUBLIC cxx_std_23)

# On items made up here; the client's own outfits too if CM_REAL_CLIENT_DATA says where they are, and CM_REAL_ITEMS the cards.
cm_add_test(cm_game_items_tests DOMAINS items game
    SOURCES tests/HoldingsTests.cpp tests/Main.cpp tests/StartOutfitTests.cpp tests/WholeStackTests.cpp
    LIBS cm::game_items cm::extract_manifest cm::paths)
