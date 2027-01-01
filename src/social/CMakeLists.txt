# SPDX-License-Identifier: MIT
# The social service, `cm social`: the people of the realms.
#   core     what is known of them and what becomes of what they say, realm by realm; no network
#   calendar the calendar of 3.3.5a: to the store, and back to those who play
#   lfg      the dungeon finder of 3.3.5a: who waits, the party that can be made of them, what becomes of it
#   server   its links (Social), the service (SocialService)
add_library(cm_social_core STATIC core/Channels.cpp core/Chat.cpp core/Contacts.cpp core/Distributor.cpp core/GameData.cpp
    core/Groups.cpp core/Guilds.cpp core/Mirrors.cpp core/Names.cpp core/People.cpp core/Presence.cpp core/Realm.cpp
    calendar/Calendar.cpp lfg/DungeonFinder.cpp lfg/Queue.cpp lfg/Roles.cpp)
add_library(cm::social_core ALIAS cm_social_core)
target_include_directories(cm_social_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_social_core PUBLIC cm::gamedata cm::link PRIVATE cm_warnings)

add_library(cm_social STATIC server/Social.cpp server/SocialService.cpp)
add_library(cm::social ALIAS cm_social)
target_link_libraries(cm_social PUBLIC cm::admin cm::centre cm::log cm::social_core cm::supervise PRIVATE cm_warnings)

cm_add_test(cm_social_core_tests DOMAINS social LIBS cm::social_core
    SOURCES tests/Main.cpp tests/ChannelTests.cpp tests/ChatTests.cpp tests/DistributorTests.cpp tests/GroupChatTests.cpp
        tests/GroupTests.cpp tests/GuildTests.cpp tests/PeopleTests.cpp tests/PresenceTests.cpp
        calendar/tests/CalendarTests.cpp lfg/tests/FinderTests.cpp lfg/tests/QueueTests.cpp)
# With real login, store, map and relay services, each on its thread, that fall and come back.
cm_add_test(cm_social_play_tests DOMAINS social map relay DISK PARTS 6 SOURCES tests/PlayTests.cpp TIMEOUT 300
    LIBS cm::social cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
cm_add_test(cm_social_finder_play_tests DOMAINS social relay DISK SOURCES lfg/tests/FinderPlayTests.cpp TIMEOUT 300
    LIBS cm::social cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
cm_add_test(cm_social_calendar_play_tests DOMAINS social relay DISK SOURCES calendar/tests/CalendarPlayTests.cpp TIMEOUT 300
    LIBS cm::social cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
