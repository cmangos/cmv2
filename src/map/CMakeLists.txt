# SPDX-License-Identifier: MIT
# The map, `cm map`: a world for each realm.
#   World      a world, without network: players come, walk, see each other, talk, leave
#   world/     what is in it: a registry of entities for each map, a file for each subject. To add one: world/Subjects.h
#   Arrival    what a client is told when its player comes in, and what others see of it
#   Tables     what is known of the races and the emotes: the client's data, and ours without them
#   Keeper     its characters at the store: loaded, saved while they play, given back
#   Map        its links: the login service, the relay, a Keeper and a World for each realm
#   Players    its commands, and what they answer: who is in a world, and to send one away
#   MapService the service
include("${PROJECT_SOURCE_DIR}/cmake/EnTT.cmake")
file(GLOB CM_MAP_SUBJECTS CONFIGURE_DEPENDS world/*.cpp) # a new one is found by itself
add_library(cm_map STATIC Arrival.cpp Keeper.cpp Map.cpp MapService.cpp Players.cpp Tables.cpp World.cpp ${CM_MAP_SUBJECTS})
add_library(cm::map ALIAS cm_map)
target_include_directories(cm_map PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_map PUBLIC cm::admin cm::centre cm::game_client cm::game_combat cm::game_items cm::gamedata cm::game_spells cm::game_stats cm::game_talents cm::link cm::log cm::rules cm::rules_game cm::supervise cm::terrain PRIVATE cm::extract_manifest cm::paths EnTT::EnTT cm_warnings)

cm_add_test(cm_map_world_tests DOMAINS map SOURCES tests/WorldTests.cpp LIBS cm::map)
# Its registries, its deadlines, its one door to the fields, its commands.
cm_add_test(cm_map_entities_tests DOMAINS map SOURCES tests/EntitiesTests.cpp LIBS cm::map EnTT::EnTT)
# Who leads a player: a human, an AI, with a client that watches or without.
cm_add_test(cm_map_controllers_tests DOMAINS map SOURCES tests/ControllersTests.cpp tests/Main.cpp LIBS cm::map EnTT::EnTT)
if(TARGET cm_map_controllers_tests)
    target_compile_definitions(cm_map_controllers_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# What the clients are sent, compared to what they were: tests/data.
cm_add_test(cm_map_sent_tests DOMAINS map SOURCES tests/SentTests.cpp LIBS cm::map)
if(TARGET cm_map_sent_tests)
    target_compile_definitions(cm_map_sent_tests PRIVATE CM_SENT="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
endif()
# From place to place on a map, and from one map to another.
cm_add_test(cm_map_travel_tests DOMAINS map SOURCES tests/TravelTests.cpp LIBS cm::map EnTT::EnTT)
# The weather: how it goes, whom it is told to and when. On real ground too with CM_REAL_TERRAIN, a folder cm_extract wrote.
cm_add_test(cm_map_weather_tests DOMAINS map SOURCES tests/WeatherTests.cpp LIBS cm::map cm::paths EnTT::EnTT)
# What it knows, its bar, its characteristics; casting, what stays on someone. On small tables; on the client's with CM_REAL_CLIENT_DATA.
cm_add_test(cm_map_spells_tests DOMAINS map
    SOURCES tests/AreaAurasTests.cpp tests/AreaSpellsTests.cpp tests/AurasTests.cpp tests/BookTests.cpp tests/CastingTests.cpp tests/CastRulesTests.cpp tests/GroundTests.cpp tests/GroupSpellsTests.cpp tests/ItemEffectsTests.cpp tests/SightLineTests.cpp tests/Main.cpp tests/RealItemsTests.cpp tests/StackedAurasTests.cpp tests/TalentsTests.cpp tests/VitalsTests.cpp LIBS cm::map cm::extract_manifest cm::paths EnTT::EnTT)
if(TARGET cm_map_spells_tests)
    target_compile_definitions(cm_map_spells_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# What it carries and wears: asked by its client, given, kept.
cm_add_test(cm_map_items_tests DOMAINS map items SOURCES tests/ItemsTests.cpp LIBS cm::map EnTT::EnTT)
# What it chooses to show, its reputations, its titles; to look at another one.
cm_add_test(cm_map_sheet_tests DOMAINS map SOURCES tests/InspectTests.cpp tests/Main.cpp tests/ReputationTests.cpp tests/TitlesTests.cpp LIBS cm::map EnTT::EnTT)
# Two that fight: the duel, the blows, the swings of their weapons, the damage of spells (on the client's too, with CM_REAL_CLIENT_DATA), who is in combat, what is on its way, what is heard of all that.
cm_add_test(cm_map_duels_tests DOMAINS map PARTS 5 SOURCES tests/AbilitiesTests.cpp tests/BlowsTests.cpp tests/ChargesTests.cpp tests/ControlsTests.cpp tests/DamageTests.cpp tests/DrivesTests.cpp tests/DuelsTests.cpp tests/FormsTests.cpp tests/HappeningsTests.cpp tests/ImmunitiesTests.cpp tests/LaterTests.cpp tests/Main.cpp tests/ProcsTests.cpp tests/RealCastsTests.cpp tests/RealChargesTests.cpp tests/RealDamageTests.cpp tests/RealDuelTests.cpp tests/RealProcsTests.cpp tests/ShotsTests.cpp tests/SoulShieldTests.cpp tests/TicksTests.cpp tests/SwingsTests.cpp tests/WearinessTests.cpp tests/WoundsTests.cpp LIBS cm::map cm::extract_manifest cm::paths EnTT::EnTT)
if(TARGET cm_map_duels_tests)
    target_compile_definitions(cm_map_duels_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# On a taxi: the flights, what is asked of the masters; on the client's paths too, with CM_REAL_CLIENT_DATA.
cm_add_test(cm_map_flights_tests DOMAINS map SOURCES tests/FlightsTests.cpp tests/FlightMastersTests.cpp tests/Main.cpp LIBS cm::map cm::extract_manifest cm::paths EnTT::EnTT)
if(TARGET cm_map_flights_tests)
    target_compile_definitions(cm_map_flights_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# The places one discovers; on the ground of the clients too, with CM_REAL_CLIENT_DATA.
cm_add_test(cm_map_exploration_tests DOMAINS map SOURCES tests/ExplorationTests.cpp tests/Main.cpp LIBS cm::map cm::extract_manifest cm::paths EnTT::EnTT)
if(TARGET cm_map_exploration_tests)
    target_compile_definitions(cm_map_exploration_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# The ships: who sees them, who is aboard, who crosses.
cm_add_test(cm_map_ships_tests DOMAINS map SOURCES tests/ShipsTests.cpp tests/Main.cpp LIBS cm::map cm::extract_manifest cm::paths EnTT::EnTT)
if(TARGET cm_map_ships_tests)
    target_compile_definitions(cm_map_ships_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# To die, to be a ghost, to live again; to be gone from the map or only out of range.
cm_add_test(cm_map_death_tests DOMAINS map SOURCES tests/DeathTests.cpp tests/GhostTests.cpp tests/Main.cpp tests/MoveModesTests.cpp tests/PartingsTests.cpp LIBS cm::map EnTT::EnTT)
if(TARGET cm_map_death_tests)
    target_compile_definitions(cm_map_death_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data")
endif()
# What two players give each other.
cm_add_test(cm_map_trade_tests DOMAINS map items SOURCES tests/TradeTests.cpp LIBS cm::map EnTT::EnTT)
# Letters: with a store that is played, then with the real services, that fall.
cm_add_test(cm_map_mail_tests DOMAINS map mail SOURCES tests/MailTests.cpp LIBS cm::map EnTT::EnTT)
cm_add_test(cm_map_mail_play_tests DOMAINS map mail DISK SOURCES tests/MailPlayTests.cpp TIMEOUT 300
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server EnTT::EnTT)
# How long a turn takes when 500 players stand in one place.
cm_add_test(cm_map_crowd_tests DOMAINS map SOURCES tests/CrowdTests.cpp LIBS cm::map)
cm_add_test(cm_map_keeper_tests DOMAINS map SOURCES tests/KeeperTests.cpp LIBS cm::map cm::link)
# With real login, store and relay services, each on its thread, that fall and come back.
cm_add_test(cm_map_play_tests DOMAINS map relay DISK PARTS 6 SOURCES tests/PlayTests.cpp TIMEOUT 300
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
if(TARGET cm_map_world_tests)
    target_compile_definitions(cm_map_world_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data"
        CM_PAGE_TYPES="${PROJECT_SOURCE_DIR}/web/src/realms/types.ts")
endif()
# Players that trade, on real maps and a real store, killed at any moment.
if(TARGET cm_vault_program)
    add_executable(cm_map_trade_program tests/TradeProgram.cpp)
    cm_program(cm_map_trade_program)
    target_link_libraries(cm_map_trade_program PRIVATE cm::map EnTT::EnTT cm_warnings)
    cm_add_test(cm_map_trade_kill_tests DOMAINS map vault DISK SERVERS 400 SOURCES tests/TradeKillTests.cpp TIMEOUT 300 LIBS cm::vault_server cm::link_testing)
    add_dependencies(cm_map_trade_kill_tests cm_vault_program cm_map_trade_program)
    target_compile_definitions(cm_map_trade_kill_tests PRIVATE CM_VAULT_PROGRAM="$<TARGET_FILE:cm_vault_program>"
        CM_TRADE_PROGRAM="$<TARGET_FILE:cm_map_trade_program>")
endif()
cm_add_fuzzer(cm_map_fuzz_world SOURCES fuzz/FuzzWorld.cpp LIBS cm::map)
