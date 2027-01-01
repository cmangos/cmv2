# SPDX-License-Identifier: MIT
# What the server takes from the client's data, client.db (made by cm_extract, read only), and keeps in memory.
#   Description.h                 how a table is described: a structure and its columns
#   ClientData.h, Table.h         the database read, once; a table in memory
#   Characters.h, Spells.h        the tables, by theme
#   SpellTables.h                 the small tables beside the spells, and SpellData, that has them all
#   CharacterRules.h              what they allow of a new character
#   GameChannels.h                the channels of the game, and their names in each zone
#   Places.h                      the maps, and the places of the world that have a name
#   Graveyards.h                  where the dead come back
#   Explorable.h                  the places one discovers
#   Factions.h, Titles.h          the reputations, the titles; Named.h: to find one by its name
#   Flights.h                     the flights: the nodes, the paths, their prices, what carries whom
#   Forms.h                       what a form or a stance makes of who has it, where the client does not say
#   Transports.h                  the ways of the ships and of the elevators
#   Dungeons.h                    the dungeons of the dungeon finder of 3.3.5a, their levels
#   StartPlaces.h                 where it begins: a table of ours, the client does not say
#   StartBars.h                   what its action bar begins with, likewise
#   StartStats.h                  its health and its mana, likewise
#   StartSkills.h                 the skills and the spells it begins with
#   BaseStats.h                   what its race, its class and its level give it alone, and the experience of a level: ours too
#   Avoidance.h                   how far a class goes in dodging and parrying
#   Bodies.h                      how big what one looks like is, how far it strikes
#   StatTables.h                  what a point of an attribute or of a rating is worth
#   ItemBonuses.h                 enchantments, random suffixes, sets of items
#   ItemCards.h                   the cards of the items, which the client asks for: for now, from a file
add_library(cm_gamedata STATIC Avoidance.cpp BaseStats.cpp Bodies.cpp CharacterRules.cpp ClientData.cpp Dungeons.cpp Factions.cpp Flights.cpp Forms.cpp GameChannels.cpp Graveyards.cpp ItemBonuses.cpp ItemCards.cpp Places.cpp SpellTables.cpp StartBars.cpp StartPlaces.cpp StartSkills.cpp StartStats.cpp StatTables.cpp TextTable.cpp Transports.cpp)
add_library(cm::gamedata ALIAS cm_gamedata)
target_include_directories(cm_gamedata PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_gamedata PUBLIC cm::bytes cm::game_client cm::game_movement cm::link PRIVATE cm::extract_manifest cm::paths cm::store cm_warnings)
target_compile_features(cm_gamedata PUBLIC cxx_std_23)

# On databases cm_extract makes from small clients of the tests; on the real one too if CM_REAL_CLIENT_DATA says where.
cm_add_test(cm_gamedata_tests DOMAINS gamedata TIMEOUT 300
    SOURCES tests/BaseStatsTests.cpp tests/CharacterRulesTests.cpp tests/ClientDataTests.cpp tests/DungeonsTests.cpp tests/FactionsTests.cpp tests/FlightsTests.cpp tests/FormsTests.cpp tests/GameChannelsTests.cpp tests/GraveyardsTests.cpp tests/ItemBonusesTests.cpp tests/ItemCardsTests.cpp tests/Main.cpp tests/PlacesTests.cpp tests/RealDataTests.cpp tests/SpellTablesTests.cpp tests/StartBarsTests.cpp tests/StartPlacesTests.cpp tests/StartSkillsTests.cpp tests/StartStatsTests.cpp tests/StatTablesTests.cpp tests/TableTests.cpp tests/TransportsTests.cpp
    LIBS cm::gamedata cm::extract_db cm::extract_manifest cm::link cm::paths cm::store cm::bzip2 cm::zlib)

cm_add_fuzzer(cm_gamedata_fuzz_start_places SOURCES fuzz/FuzzStartPlaces.cpp LIBS cm::gamedata)
if(TARGET cm_gamedata_tests)
    target_compile_definitions(cm_gamedata_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
