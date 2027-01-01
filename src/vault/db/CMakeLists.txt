# SPDX-License-Identifier: MIT
# The tables of the game's database, the rules of the names, and the characters.
add_library(cm_vault_db STATIC Auctions.cpp Calendar.cpp Characters.cpp ClientData.cpp Contacts.cpp Database.cpp Economy.cpp Erase.cpp Groups.cpp Guilds.cpp Ids.cpp Items.cpp Leases.cpp Mail.cpp Mirrors.cpp Names.cpp OwnRows.cpp Saves.cpp Screen.cpp Tickets.cpp)
add_library(cm::vault_db ALIAS cm_vault_db)
target_include_directories(cm_vault_db PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_vault_db PUBLIC cxx_std_23)
target_link_libraries(cm_vault_db PUBLIC cm::bytes cm::link cm::store PRIVATE cm_warnings)

cm_add_test(cm_vault_db_tests DOMAINS vault SERVER_PARTS 3 SERVERS 600 TIMEOUT 300 SOURCES tests/AuctionTests.cpp tests/CalendarTests.cpp tests/CharacterTests.cpp tests/ClientDataTests.cpp tests/ContactTests.cpp tests/EraseTests.cpp tests/GroupTests.cpp tests/GuildTests.cpp tests/ItemTests.cpp tests/MailRuleTests.cpp tests/MailTests.cpp tests/NameTests.cpp tests/OwnRowTests.cpp tests/SaveTests.cpp tests/ScreenTests.cpp tests/TicketTests.cpp LIBS cm::vault_db)
