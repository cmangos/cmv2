# SPDX-License-Identifier: MIT
# What the game's clients send and read, 1.12.1, 2.4.3 and 3.3.5a: bytes in, bytes out, without input, output or thread.
#   Version.h, Features.h   the version of the process, set once at its start: since(x), before(x), has(novelty)
#   tables/    the numbers of the three versions, by name: opcodes, fields of the objects, values; their C++ (tables/gen) is made
#              from the texts by tablegen.py, and committed
#   Handlers.h what handles each opcode
#   crypt/     the encryption of the headers
#   packets/   the packets, read bounded, and written
add_library(cm_game_client STATIC
    Version.cpp
    crypt/HeaderCrypt.cpp
    packets/AccountData.cpp
    packets/Addons.cpp
    packets/Auras.cpp
    packets/Auth.cpp
    packets/Calendar.cpp
    packets/Channel.cpp
    packets/CharCreate.cpp
    packets/CharEnum.cpp
    packets/Chat.cpp
    packets/Combat.cpp
    packets/Compress.cpp
    packets/Death.cpp
    packets/Dispels.cpp
    packets/Duels.cpp
    packets/Frame.cpp
    packets/Gossip.cpp
    packets/Group.cpp
    packets/Guild.cpp
    packets/Inspect.cpp
    packets/Inventory.cpp
    packets/Items.cpp
    packets/Lfg.cpp
    packets/Looks.cpp
    packets/Mail.cpp
    packets/MoveOrders.cpp
    packets/Movement.cpp
    packets/Objects.cpp
    packets/Paths.cpp
    packets/People.cpp
    packets/Ping.cpp
    packets/Queries.cpp
    packets/Speeds.cpp
    packets/Spells.cpp
    packets/Talents.cpp
    packets/Taxi.cpp
    packets/Texts.cpp
    packets/Trade.cpp
    packets/Ticket.cpp
    packets/Transfer.cpp
    packets/Units.cpp
    packets/Update.cpp
    packets/Vendor.cpp
    packets/Vitals.cpp
    packets/World.cpp
    packets/WorldInfo.cpp)
add_library(cm::game_client ALIAS cm_game_client)
include("${PROJECT_SOURCE_DIR}/cmake/CmArchives.cmake") # zlib: the AddOns, the account data, the updates of objects
target_include_directories(cm_game_client PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_game_client PUBLIC cxx_std_23)
target_link_libraries(cm_game_client PUBLIC cm::bytes cm::crypto cm::link PRIVATE cm::zlib cm_warnings)

cm_add_test(cm_game_client_tests DOMAINS game
    SOURCES
        tests/Main.cpp
        tests/AurasTests.cpp
        tests/CalendarTests.cpp
        tests/ChatTests.cpp
        tests/CombatTests.cpp
        tests/CreaturesTests.cpp
        tests/DeathTests.cpp
        tests/DispelsTests.cpp
        tests/EnterTests.cpp
        tests/FrameTests.cpp
        tests/GroupTests.cpp
        tests/GuildTests.cpp
        tests/InspectTests.cpp
        tests/InventoryTests.cpp
        tests/ItemsTests.cpp
        tests/LfgTests.cpp
        tests/MailTests.cpp
        tests/MovementTests.cpp
        tests/ObjectsTests.cpp
        tests/PathsTests.cpp
        tests/PeopleTests.cpp
        tests/SpeedsTests.cpp
        tests/SpellsTests.cpp
        tests/TablesTests.cpp
        tests/TalentsTests.cpp
        tests/TaxiTests.cpp
        tests/TextsTests.cpp
        tests/TradeTests.cpp
        tests/TicketTests.cpp
        tests/TransferTests.cpp
        tests/UpdateTests.cpp
        tests/VendorTests.cpp
        tests/VersionTests.cpp
    LIBS cm::game_client cm::game_movement)

# After a change of a table: cmake --build <build> --target cm_game_tablegen
find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_FOUND)
    add_custom_target(cm_game_tablegen COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tables/tablegen.py" VERBATIM)
    if(CM_TESTS)
        add_test(NAME cm_game_client_tables_current
            COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tables/tablegen.py" --check)
        set_tests_properties(cm_game_client_tables_current PROPERTIES LABELS game TIMEOUT 30)
    endif()
endif()

cm_add_fuzzer(cm_game_fuzz_decoder SOURCES fuzz/FuzzDecoder.cpp LIBS cm::game_client)
cm_add_fuzzer(cm_game_fuzz_packets SOURCES fuzz/FuzzPackets.cpp LIBS cm::game_client)
