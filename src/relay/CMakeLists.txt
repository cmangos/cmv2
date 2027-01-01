# SPDX-License-Identifier: MIT
# The relay, `cm relay`: the door of the game. The clients and their sessions (Relay), what a new character may be (Creation), the
# client's words and those of the centre (Translate), what a client keeps here (ClientData), what a player writes to the game masters (Tickets), what goes to and fro written down for who asks (PacketLog), the message of the day (Motd), what the players say from afar (Social, with Calendar, Channels, Chat, Dungeons, Groups, Guilds, People, ZoneNames), and the
# service (RelayService).
add_library(cm_relay STATIC Calendar.cpp Channels.cpp Chat.cpp ClientData.cpp Creation.cpp Dungeons.cpp Groups.cpp Guilds.cpp Motd.cpp PacketLog.cpp People.cpp Relay.cpp RelayService.cpp Social.cpp Tickets.cpp Translate.cpp ZoneNames.cpp)
add_library(cm::relay ALIAS cm_relay)
target_include_directories(cm_relay PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_relay PUBLIC cm::admin cm::centre cm::game_client cm::gamedata cm::link cm::log cm::rules_game cm::supervise
    PRIVATE cm::crypto cm::login_admission cm::login_protocol cm::paths cm_warnings)

# Real login and store services, and clients that speak as the real ones.
cm_add_test(cm_relay_tests DOMAINS relay DISK PARTS 3 TIMEOUT 300 SOURCES tests/RelayTests.cpp
    LIBS cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
# What it makes of the players' talk, without network; and with a social service made up, what is shown to who comes in, and when.
cm_add_test(cm_relay_social_tests DOMAINS relay social SOURCES tests/SocialTests.cpp tests/CalendarTests.cpp tests/DungeonTests.cpp tests/GroupTests.cpp tests/GuildTests.cpp tests/ArrivalTests.cpp LIBS cm::relay)
cm_add_test(cm_relay_packet_log_tests DOMAINS relay SOURCES tests/PacketLogTests.cpp LIBS cm::relay)
# The message of the day: alone, then with all the services and a map.
cm_add_test(cm_relay_motd_tests DOMAINS relay TIMEOUT 300 SOURCES tests/MotdTests.cpp
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
# What the players write to the game masters, with all the services and a map.
cm_add_test(cm_relay_ticket_tests DOMAINS relay TIMEOUT 300 SOURCES tests/TicketTests.cpp
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
# What a client keeps here: alone, then with all the services and a map.
cm_add_test(cm_relay_client_data_tests DOMAINS relay DISK PARTS 2 TIMEOUT 300 SOURCES tests/ClientDataTests.cpp
    LIBS cm::map cm::relay cm::crypto cm::link_testing cm::login_protocol cm::login_server cm::login_testing cm::paths cm::vault_server)
