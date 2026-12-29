# SPDX-License-Identifier: MIT
# What the server takes from the client's data, client.db (made by cm_extract, read only), and keeps in memory.
#   Description.h                 how a table is described: a structure and its columns
#   ClientData.h, Table.h         the database read, once; a table in memory
#   Characters.h, Spells.h        the tables, by theme
#   SpellTables.h                 the small tables beside the spells, and SpellData, that has them all
#   CharacterRules.h              what they allow of a new character
#   GameChannels.h                the channels of the game, and their names in each zone
#   StartPlaces.h                 where it begins: a table of ours, the client does not say
#   StartStats.h                  its health and its mana, likewise
add_library(cm_gamedata STATIC CharacterRules.cpp ClientData.cpp GameChannels.cpp SpellTables.cpp StartPlaces.cpp StartStats.cpp TextTable.cpp)
add_library(cm::gamedata ALIAS cm_gamedata)
target_include_directories(cm_gamedata PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_gamedata PUBLIC cm::bytes cm::link PRIVATE cm::extract_manifest cm::paths cm::store cm_warnings)
target_compile_features(cm_gamedata PUBLIC cxx_std_23)

# On databases cm_extract makes from small clients of the tests; on the real one too if CM_REAL_CLIENT_DATA says where.
cm_add_test(cm_gamedata_tests DOMAINS gamedata TIMEOUT 300
    SOURCES tests/CharacterRulesTests.cpp tests/ClientDataTests.cpp tests/GameChannelsTests.cpp tests/Main.cpp tests/RealDataTests.cpp tests/SpellTablesTests.cpp tests/StartPlacesTests.cpp tests/StartStatsTests.cpp tests/TableTests.cpp
    LIBS cm::gamedata cm::extract_db cm::extract_manifest cm::link cm::paths cm::store cm::bzip2 cm::zlib)

cm_add_fuzzer(cm_gamedata_fuzz_start_places SOURCES fuzz/FuzzStartPlaces.cpp LIBS cm::gamedata)
