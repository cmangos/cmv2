# SPDX-License-Identifier: MIT
# The map, `cm map`: an empty world for each realm. Made to be replaced by the real one: nothing else depends on what is in here.
#   World      a world, without network: players come, walk, see each other, talk, leave
#   Arrival    what a client is told when its player comes in, and what others see of it
#   Tables     what is known of the races and the emotes: the client's data, and ours without them
#   Keeper     its characters at the store: loaded, saved while they play, given back
#   Map        its links: the login service, the relay, a Keeper and a World for each realm
#   Players    its commands, and what they answer: who is in a world, and to send one away
#   MapService the service
add_library(cm_map STATIC Arrival.cpp Keeper.cpp Map.cpp MapService.cpp Players.cpp Tables.cpp World.cpp WorldChat.cpp WorldMoves.cpp)
add_library(cm::map ALIAS cm_map)
target_include_directories(cm_map PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_map PUBLIC cm::admin cm::centre cm::game_client cm::gamedata cm::link cm::log cm::supervise PRIVATE cm::paths cm_warnings)

cm_add_test(cm_map_world_tests DOMAINS map SOURCES tests/WorldTests.cpp LIBS cm::map)
# What the clients are sent, compared to what they were: tests/data.
cm_add_test(cm_map_sent_tests DOMAINS map SOURCES tests/SentTests.cpp LIBS cm::map)
if(TARGET cm_map_sent_tests)
    target_compile_definitions(cm_map_sent_tests PRIVATE CM_SENT="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
endif()
# How long a turn takes when 500 players stand in one place.
cm_add_test(cm_map_crowd_tests DOMAINS map SOURCES tests/CrowdTests.cpp LIBS cm::map)
cm_add_test(cm_map_keeper_tests DOMAINS map SOURCES tests/KeeperTests.cpp LIBS cm::map cm::link)
# With real login, store and relay services, each on its thread, that fall and come back.
cm_add_test(cm_map_play_tests DOMAINS map relay SOURCES tests/PlayTests.cpp TIMEOUT 300
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
if(TARGET cm_map_world_tests)
    target_compile_definitions(cm_map_world_tests PRIVATE CM_TABLES="${PROJECT_SOURCE_DIR}/data"
        CM_PAGE_TYPES="${PROJECT_SOURCE_DIR}/web/src/realms/types.ts")
endif()
cm_add_fuzzer(cm_map_fuzz_world SOURCES fuzz/FuzzWorld.cpp LIBS cm::map)
