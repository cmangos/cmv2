// SPDX-License-Identifier: MIT
// What a client keeps on the server (relay/ClientData.h): with real login, store and relay services and a map, then alone. Digests before
// 3.3.5a, times in it; what is not read is never told as empty; what a client can cause at will is bounded.
#define BOOST_TEST_MODULE cm_relay_client_data
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "map/tests/PlayBench.h"
#include "relay/ClientData.h"

#include "game/client/packets/AccountData.h"

#include <cm/store/Database.h>

#include <array>
#include <span>
#include <string_view>

using namespace cm;
using namespace cm::map::test;
using client::AccountDataDigest;
using relay::ClientData;

namespace
{

constexpr AccountDataDigest nothing{};
using Times = std::array<std::uint32_t, client::account_data_slots>;

client::AccountData packed(std::uint8_t slot, std::string_view text, std::uint32_t time = 0)
{
    auto data = client::pack_account_data(slot, text).value();
    data.time = time;
    return data;
}

AccountDataDigest digest(client::AccountData const& data)
{
    return client::digest_of(data).value();
}

struct Kept : PlayBench
{
    using PlayBench::PlayBench;

    // Written on the disk of the store: so many slots, in all.
    std::int64_t rows(std::string const& table) const
    {
        auto db = store::Database::open(store_file(), {.create = false});
        return db ? db->scalar_int64("SELECT count(*) FROM " + table).value_or(-1).value_or(-1) : -1;
    }
    bool written(std::int64_t account, std::int64_t characters) const
    {
        return eventually([&] { return rows("account_client_data") == account && rows("character_client_data") == characters; });
    }
    // At its characters, two of them.
    Player with_two(Expansion version)
    {
        auto player = at_screen(version, account_of(version, "bob"));
        for (auto const* const name : {"Maria", "Nora"})
            BOOST_REQUIRE((player.create(maria(name)) == ResponseCode::CHAR_CREATE_SUCCESS));
        BOOST_REQUIRE(player.list().has_value());
        return player;
    }
    Player again(Expansion version, std::uint32_t seed)
    {
        auto player = this->player(version, account_of(version, "bob"));
        BOOST_REQUIRE((player.enter({.client_seed = seed}).code == ResponseCode::AUTH_OK));
        BOOST_REQUIRE(player.list().has_value());
        return player;
    }
};

// What it hears as it goes in, up to its own creation.
struct Arrival
{
    client::AccountDataDigests digests{};
    std::vector<client::AccountDataTimes> times;
    Bytes tutorials;       // the last it was told
    std::vector<Opcode> order;
    [[nodiscard]] Times all_times() const
    {
        Times out{};
        for (auto const& one : times)
            for (std::size_t slot = 0; slot < out.size(); ++slot)
                if ((one.slots >> slot & 1U) != 0)
                    out.at(slot) = one.times.at(slot);
        return out;
    }
};

Arrival arrive(Player& player, std::uint64_t guid)
{
    client::VersionOf const scope{player.version()};
    player.send(Opcode::CMSG_PLAYER_LOGIN, client::write_player_login(guid));
    Arrival out;
    for (;;)
    {
        auto const packet = player.next(40s);
        BOOST_REQUIRE(packet.has_value());
        auto const name = client::find_opcode(static_cast<std::uint16_t>(packet->opcode));
        BOOST_REQUIRE(name.has_value());
        if (*name == Opcode::SMSG_TUTORIAL_FLAGS)
            out.tutorials = packet->body;
        else if (*name == Opcode::SMSG_ACCOUNT_DATA_TIMES && client::since(Expansion::wotlk))
            out.times.push_back(client::read_account_data_slot_times(packet->body).value());
        else if (*name == Opcode::SMSG_ACCOUNT_DATA_TIMES)
            out.digests = client::read_account_data_times(packet->body).value();
        else if (*name == Opcode::SMSG_UPDATE_OBJECT)
            return out;
        else if (*name != Opcode::SMSG_LOGIN_VERIFY_WORLD)
            continue;
        out.order.push_back(*name);
    }
}

void upload(Player& player, client::AccountData const& data)
{
    client::VersionOf const scope{player.version()};
    player.send(Opcode::CMSG_UPDATE_ACCOUNT_DATA, client::write_account_data_sent(data).value());
}

client::AccountData asked(Player& player, std::uint8_t slot)
{
    client::VersionOf const scope{player.version()};
    player.send(Opcode::CMSG_REQUEST_ACCOUNT_DATA, client::write_request_account_data(slot));
    auto const body = player.wait_for(Opcode::SMSG_UPDATE_ACCOUNT_DATA);
    BOOST_REQUIRE(body.has_value());
    return client::read_account_data_given(*body).value();
}

} // namespace

BOOST_AUTO_TEST_SUITE(client_data)

BOOST_AUTO_TEST_CASE(the_settings_are_kept_and_given_back)
{
    Kept bench;
    std::int64_t accounts = 0;
    std::int64_t characters = 0;
    for (auto const version : {Expansion::classic, Expansion::tbc})
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto const bindings = packed(2, "bind W MOVEFORWARD\r\n");
            auto const macros = packed(5, "MACRO 1 \"Heal\" INV_Misc_QuestionMark\r\n/cast Heal\r\nEND\r\n");
            auto const chat = packed(7, "VERSION 2\r\nADDEDVERSION 5\r\n");
            {
                auto player = bench.with_two(version);
                auto const guid = bench.guid(version, "Maria");
                auto const first = arrive(player, guid);
                for (auto const& one : first.digests)
                    BOOST_TEST((one == nothing));
                BOOST_TEST((first.order[0] == Opcode::SMSG_LOGIN_VERIFY_WORLD));
                BOOST_TEST((first.order[1] == Opcode::SMSG_ACCOUNT_DATA_TIMES));
                BOOST_TEST((first.order[2] == Opcode::SMSG_TUTORIAL_FLAGS));
                for (auto const* const data : {&bindings, &macros, &chat})
                    upload(player, *data);
                BOOST_TEST(bench.written(accounts += 1, characters += 2));
                // The same session, the same character, then the other one.
                PlayBench::log_out(player);
                auto const again = arrive(player, guid);
                BOOST_TEST((again.digests[2] == digest(bindings)));
                BOOST_TEST((again.digests[5] == digest(macros)));
                BOOST_TEST((again.digests[7] == digest(chat)));
                BOOST_TEST((again.digests[0] == nothing));
                BOOST_TEST((asked(player, 5) == macros)); // byte for byte as it was sent
                BOOST_TEST((asked(player, 0) == client::AccountData{}));
                PlayBench::log_out(player);
                auto const other = arrive(player, bench.guid(version, "Nora"));
                BOOST_TEST((other.digests[2] == digest(bindings)));
                BOOST_TEST((other.digests[5] == nothing));
                BOOST_TEST((other.digests[7] == nothing));
                player.leave();
            }
            auto player = bench.again(version, 2);
            auto const later = arrive(player, bench.guid(version, "Maria"));
            BOOST_TEST((later.digests[7] == digest(chat)));
            BOOST_TEST((asked(player, 7) == chat));
            BOOST_TEST((asked(player, 2) == bindings));
        }
}

// In the order of the official servers: the account's times at the characters, again at the entry, then the character's; a text is
// acknowledged, and given back with its own time and its character.
BOOST_AUTO_TEST_CASE(in_3_3_5a_the_settings_are_known_by_their_times)
{
    Kept bench;
    client::VersionOf const scope{Expansion::wotlk};
    auto const at_its_characters = [&](Player& player) {
        player.send(Opcode::CMSG_READY_FOR_ACCOUNT_DATA_TIMES);
        auto const times = client::read_account_data_slot_times(player.wait_for(Opcode::SMSG_ACCOUNT_DATA_TIMES).value()).value();
        BOOST_TEST(times.slots == client::account_slots_mask);
        BOOST_TEST(times.now > 1'700'000'000U);
        return times.times;
    };
    auto const enter = [&](Player& player, char const* name) {
        auto const arrival = arrive(player, bench.guid(Expansion::wotlk, name));
        BOOST_REQUIRE(arrival.times.size() == 2U);
        BOOST_TEST(arrival.times[0].slots == client::account_slots_mask);
        BOOST_TEST(arrival.times[1].slots == client::character_slots_told);
        return arrival.all_times();
    };
    auto const send = [&](Player& player, client::AccountData const& data) {
        upload(player, data);
        BOOST_TEST((player.wait_for(Opcode::SMSG_UPDATE_ACCOUNT_DATA_COMPLETE) == client::write_account_data_complete(data.slot)));
    };
    Times const none{};
    auto const bindings = packed(2, "bind W MOVEFORWARD\r\n", 1'280'985'000);
    auto const macros = packed(5, "MACRO 1", 1'280'985'001);
    {
        auto player = bench.with_two(Expansion::wotlk);
        BOOST_TEST((at_its_characters(player) == none));
        // There, a character's slot is nobody's: not kept, and none is given.
        send(player, bindings);
        send(player, macros);
        BOOST_TEST(bench.written(1, 0));
        BOOST_TEST((asked(player, 5) == client::AccountData{5, 0, {}}));
        BOOST_TEST((enter(player, "Maria") == Times{0, 0, bindings.time}));
        send(player, macros);
        BOOST_TEST(bench.written(1, 1));
        PlayBench::log_out(player);
        // Its client writes its files as it comes out, and sends them behind: they are still the character's.
        auto const chat = packed(7, "VERSION 5", 1'280'985'002);
        send(player, chat);
        BOOST_TEST(bench.written(1, 2));
        BOOST_TEST((enter(player, "Maria") == Times{0, 0, bindings.time, 0, 0, macros.time, 0, chat.time}));
        auto given = macros;
        given.owner = bench.guid(Expansion::wotlk, "Maria");
        BOOST_TEST((asked(player, 5) == given));
        player.leave();
    }
    auto player = bench.again(Expansion::wotlk, 2);
    BOOST_TEST(at_its_characters(player)[2] == bindings.time);
    BOOST_TEST((asked(player, 2) == bindings)); // no character there
    BOOST_TEST((enter(player, "Nora") == Times{0, 0, bindings.time}));
}

BOOST_AUTO_TEST_CASE(the_newest_text_is_the_one_known_at_the_next_entry)
{
    Kept bench;
    auto player = bench.with_two(Expansion::tbc);
    auto const guid = bench.guid(Expansion::tbc, "Maria");
    arrive(player, guid);
    // Three in a row, the last two while the first rests, then out and in at once.
    auto const last = packed(4, "MACRO 3");
    for (auto const& data : {packed(4, "MACRO 1"), packed(4, "MACRO 2"), last})
        upload(player, data);
    PlayBench::log_out(player);
    BOOST_TEST((arrive(player, guid).digests[4] == digest(last)));
    BOOST_TEST((asked(player, 4) == last));
    // The same, and it leaves without a word: what waited is written all the same, and its session closed after that.
    for (std::uint32_t seed = 2; seed < 7; ++seed)
    {
        auto const later = packed(4, "MACRO " + std::to_string(seed));
        upload(player, packed(4, "MACRO"));
        upload(player, later);
        BOOST_REQUIRE(player.heard());
        player.leave();
        player = bench.again(Expansion::tbc, seed);
        BOOST_TEST((arrive(player, guid).digests[4] == digest(later)));
    }
    player.leave();
    BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
}

BOOST_AUTO_TEST_CASE(an_empty_file_one_too_large_or_one_that_cannot_be_read_leaves_nothing)
{
    Kept bench;
    auto player = bench.with_two(Expansion::tbc);
    auto const guid = bench.guid(Expansion::tbc, "Maria");
    arrive(player, guid);
    auto const kept = packed(3, "bind A STRAFELEFT\r\n");
    for (std::uint8_t const slot : {std::uint8_t{1}, std::uint8_t{3}, std::uint8_t{6}, std::uint8_t{7}})
        upload(player, packed(slot, "bind A STRAFELEFT\r\n"));
    BOOST_TEST(bench.written(0, 4));
    // A slot that is none; cut short: nothing changes, and the client stays.
    player.send(Opcode::CMSG_UPDATE_ACCOUNT_DATA, {8, 0, 0, 0, 0, 0, 0, 0});
    player.send(Opcode::CMSG_UPDATE_ACCOUNT_DATA, {3, 0, 0});
    player.send(Opcode::CMSG_REQUEST_ACCOUNT_DATA, {9, 0, 0, 0});
    // Its empty file (a size of 0, and the stream of nothing), and one above what is kept.
    upload(player, {6, 0, {0x78, 0x01, 0x03, 0, 0, 0, 0, 0x01}});
    upload(player, packed(7, std::string(client::max_account_data + 1, 'x')));
    // Not compressed: the client believes that it is kept, and the older one must not come back over it.
    upload(player, {1, 12, {1, 2, 3, 4}});
    BOOST_TEST(bench.written(0, 1));
    PlayBench::log_out(player);
    auto const after = arrive(player, guid);
    BOOST_TEST((after.digests[3] == digest(kept)));
    for (auto const slot : {1U, 6U, 7U})
        BOOST_TEST((after.digests.at(slot) == nothing));
}

// 1.12.1 gives the packed text no more room than the text has: the end of a short one is lost on the way.
BOOST_AUTO_TEST_CASE(a_short_macro_of_1_12_1_does_not_bring_an_older_one_back)
{
    Kept bench;
    auto player = bench.with_two(Expansion::classic);
    auto const guid = bench.guid(Expansion::classic, "Maria");
    arrive(player, guid);
    upload(player, packed(4, "MACRO 1 \"Old\" Ability_Ambush\r\n/say old\r\nEND\r\n" + std::string(200, 'x')));
    BOOST_TEST(bench.written(1, 0));
    auto cut = packed(4, "MACRO 1 \"Zoe\" Ability_Ambush\r\n/say kept\r\nEND\r\n");
    BOOST_REQUIRE(cut.data.size() > cut.size);
    cut.data.resize(cut.size);
    upload(player, cut);
    BOOST_TEST((asked(player, 4) == client::AccountData{4, 0, {}})); // while it waits: nothing, and not a broken text
    PlayBench::log_out(player);
    BOOST_TEST((arrive(player, guid).digests[4] == nothing)); // so its client keeps its own
    BOOST_TEST(bench.written(0, 0));
    BOOST_TEST(!bench.log().contains("it cannot be read")); // nobody did anything wrong
}

BOOST_AUTO_TEST_CASE(the_tutorials_seen_do_not_come_back)
{
    Kept bench;
    auto const flag = [](Player& player, std::uint32_t n) { player.send(Opcode::CMSG_TUTORIAL_FLAG, client::write_tutorial_flag(n)); };
    std::int64_t accounts = 0;
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            client::VersionOf const scope{version};
            auto player = bench.with_two(version);
            auto const maria = bench.guid(version, "Maria");
            auto const first = arrive(player, maria);
            BOOST_TEST((first.tutorials == Bytes(32, 0)));
            BOOST_TEST(std::ranges::count(first.order, Opcode::SMSG_TUTORIAL_FLAGS) == 1); // by the relay alone
            flag(player, 0);
            flag(player, 41);
            flag(player, 256); // none of the client's: dropped
            PlayBench::log_out(player);
            Bytes expected(32, 0);
            expected[0] = 0x01;
            expected[5] = 0x02;
            BOOST_TEST((arrive(player, bench.guid(version, "Nora")).tutorials == expected)); // the account's, whoever plays
            flag(player, 50);
            BOOST_REQUIRE(player.heard());
            player.leave(); // at once: it is written all the same
            expected[6] = 0x04;
            auto again = bench.again(version, 2);
            BOOST_TEST((arrive(again, maria).tutorials == expected));
            again.send(Opcode::CMSG_TUTORIAL_CLEAR);
            PlayBench::log_out(again);
            BOOST_TEST((arrive(again, maria).tutorials == Bytes(32, 0xFF)));
            BOOST_TEST(eventually([&] { return bench.rows("account_tutorial") == accounts + 1; }));
            again.send(Opcode::CMSG_TUTORIAL_RESET);
            BOOST_TEST(eventually([&] { return bench.rows("account_tutorial") == accounts; }));
            PlayBench::log_out(again);
            BOOST_TEST((arrive(again, maria).tutorials == Bytes(32, 0)));
            again.leave();
        }
}

// The store is away as the player goes in: it plays, and hears nothing of its settings; never that there are none.
BOOST_AUTO_TEST_CASE(a_store_that_is_silent_is_never_told_as_nothing_kept)
{
    Bench::Wanted wanted;
    wanted.times.settings = 300ms;
    Kept bench{{}, wanted};
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            client::VersionOf const scope{version};
            bool const wotlk = version == Expansion::wotlk;
            auto player = bench.with_two(version);
            auto const guid = bench.guid(version, "Maria");
            arrive(player, guid);
            auto const good = packed(4, "MACRO 1 of the other computer", 1'280'985'000);
            auto const before = bench.rows("account_client_data");
            upload(player, good);
            BOOST_REQUIRE(eventually([&] { return bench.rows("account_client_data") == before + 1; }));
            PlayBench::log_out(player);
            player.leave();
            player = bench.again(version, 2); // nothing is known of it yet

            bench.hold_answers(true); // to the relay alone: the map has its own link
            auto const silent = arrive(player, guid);
            BOOST_TEST(std::ranges::count(silent.order, Opcode::SMSG_ACCOUNT_DATA_TIMES) == 0);
            BOOST_TEST((silent.tutorials == Bytes(32, 0xFF))); // always told: all seen, nothing pops up
            BOOST_TEST(player.heard());
            // It comes back, and so do they.
            bench.hold_answers(false);
            Arrival late;
            while (late.order.size() < (wotlk ? 3U : 2U))
            {
                auto const packet = player.next(40s);
                BOOST_REQUIRE(packet.has_value());
                if (packet->opcode == client::wire(Opcode::SMSG_TUTORIAL_FLAGS))
                    late.tutorials = packet->body;
                else if (packet->opcode != client::wire(Opcode::SMSG_ACCOUNT_DATA_TIMES))
                    continue;
                else if (wotlk)
                    late.times.push_back(client::read_account_data_slot_times(packet->body).value());
                else
                    late.digests = client::read_account_data_times(packet->body).value();
                late.order.push_back(*client::find_opcode(static_cast<std::uint16_t>(packet->opcode)));
            }
            BOOST_TEST((late.tutorials == Bytes(32, 0)));
            if (wotlk)
            {
                BOOST_REQUIRE(late.times.size() == 2U);
                BOOST_TEST(late.times[0].slots == client::account_slots_mask);
                BOOST_TEST(late.times[0].times[4] == good.time);
                BOOST_TEST(late.times[1].slots == client::character_slots_told);
            }
            else
                BOOST_TEST((late.digests[4] == digest(good)));
            // A slot asked for meanwhile is answered late, and not as empty.
            bench.hold_answers(true);
            player.send(Opcode::CMSG_REQUEST_ACCOUNT_DATA, client::write_request_account_data(4));
            BOOST_TEST(!player.wait_for(Opcode::SMSG_UPDATE_ACCOUNT_DATA, 500ms).has_value());
            bench.cut();
            bench.hold_answers(false);
            auto const given = client::read_account_data_given(player.wait_for(Opcode::SMSG_UPDATE_ACCOUNT_DATA).value()).value();
            BOOST_TEST(given.size == good.size);
            BOOST_TEST((given.data == good.data));
            player.leave();
        }
}

// Killed and back, the store knows of no session's realm: the relay says it again, and the player finds all.
BOOST_AUTO_TEST_CASE(the_store_falls_and_the_settings_are_there_again)
{
    Kept bench;
    auto player = bench.with_two(Expansion::tbc);
    auto const guid = bench.guid(Expansion::tbc, "Maria");
    arrive(player, guid);
    auto const macros = packed(5, "MACRO 1");
    upload(player, macros);
    BOOST_REQUIRE(bench.written(0, 1));
    PlayBench::log_out(player);
    bench.stop_store();
    bench.start_store();
    BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));
    BOOST_TEST((arrive(player, guid).digests[5] == digest(macros))); // without listing its characters again
    BOOST_TEST((asked(player, 5) == macros));
}

BOOST_AUTO_TEST_CASE(another_game_has_other_files)
{
    Kept bench;
    {
        auto player = bench.with_two(Expansion::tbc);
        arrive(player, bench.guid(Expansion::tbc, "Maria"));
        upload(player, packed(2, "bind W JUMP"));
        BOOST_REQUIRE(bench.written(1, 0));
        player.leave();
    }
    // Another game has other files.
    auto player = bench.player(Expansion::classic, PlayBench::account_of(Expansion::tbc, "bob"));
    BOOST_REQUIRE((player.enter().code == ResponseCode::AUTH_OK));
    BOOST_REQUIRE((player.create(maria("Lea")) == ResponseCode::CHAR_CREATE_SUCCESS));
    BOOST_REQUIRE(player.list().has_value());
    BOOST_TEST((arrive(player, bench.guid(Expansion::classic, "Lea")).digests[2] == nothing));
}

namespace
{

// Without a store, its delays short.
struct Alone
{
    client::VersionOf version{Expansion::tbc};
    boost::asio::io_context io;
    std::vector<std::pair<Opcode, Bytes>> sent;
    std::vector<std::string> lines;
    std::size_t late = 0;
    std::uint64_t keys = 0;
    std::shared_ptr<ClientData> data;

    Alone()
    {
        ClientData::Hooks hooks;
        hooks.store = [] { return std::shared_ptr<link::Connection>{}; };
        hooks.next_key = [this] { return ++keys; };
        hooks.send = [this](Opcode opcode, std::span<const std::uint8_t> body) { sent.emplace_back(opcode, Bytes{body.begin(), body.end()}); };
        hooks.late = [this](ClientData::Late) { ++late; };
        hooks.warn = [this](std::string const& line) { lines.push_back(line); };
        hooks.request_timeout = 300ms;
        hooks.again = 20ms;
        hooks.again_late = 20ms;
        hooks.write_every = 50ms;
        hooks.give_up = 300ms;
        data = std::make_shared<ClientData>(io.get_executor(), Expansion::tbc, 1, 2, std::move(hooks));
    }
    void run(std::chrono::milliseconds how_long)
    {
        io.restart();
        io.run_for(how_long);
    }
    // Nothing is left that runs for ever.
    bool ends()
    {
        bool closed = false;
        data->finish([&] { closed = true; });
        run(5s);
        return closed && io.stopped();
    }
};

} // namespace

BOOST_AUTO_TEST_CASE(without_a_store_the_player_goes_in_and_is_told_nothing_false)
{
    Alone alone;
    int done = 0;
    alone.data->load(7, 100ms, [&] { ++done; });
    BOOST_TEST(alone.data->loading());
    alone.run(400ms);
    BOOST_TEST(done == 1);
    BOOST_TEST(!alone.data->known());
    BOOST_TEST(alone.lines.size() == 1U);
    BOOST_TEST((alone.data->tutorial_flags() == Bytes(32, 0xFF)));
    // One bit alone would erase the others: not written.
    BOOST_TEST(alone.data->on_tutorial_flag(client::write_tutorial_flag(3)).has_value());
    BOOST_TEST(alone.keys == 0U);

    // A slot asked for: no answer, for an empty one would be believed.
    BOOST_TEST(alone.data->on_request(client::write_request_account_data(5)).has_value());
    alone.run(500ms);
    BOOST_TEST(alone.sent.empty());

    // What waits to be written is given back meanwhile, once an entry; given up, it is said.
    auto const layout = packed(6, "Frame: ChatFrame2");
    BOOST_TEST(alone.data->on_update(client::write_account_data(layout).value()).has_value());
    BOOST_TEST(alone.data->on_request(client::write_request_account_data(6)).has_value());
    BOOST_TEST(alone.data->on_request(client::write_request_account_data(6)).has_value());
    BOOST_REQUIRE(alone.sent.size() == 1U);
    BOOST_TEST((alone.sent[0].first == Opcode::SMSG_UPDATE_ACCOUNT_DATA));
    BOOST_TEST((alone.sent[0].second == client::write_account_data(layout).value()));
    alone.lines.clear();
    alone.run(600ms);
    BOOST_TEST(alone.lines.size() == 1U);
    BOOST_TEST(alone.late == 0U);
    BOOST_TEST(alone.ends());
}

BOOST_AUTO_TEST_CASE(what_a_client_may_cause_at_will_is_bounded)
{
    Alone alone;
    // 1 000 times a file too large, 1 000 times what is no file: a line in the log, one write a slot.
    Bytes const large{0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0x7F};
    auto const wrong = client::write_account_data({1, 12, {1, 2, 3}}).value();
    alone.data->load(7, 1ms, [] {});
    alone.run(20ms);
    alone.lines.clear();
    for (int i = 0; i < 1000; ++i)
    {
        BOOST_REQUIRE(alone.data->on_update(large).has_value());
        BOOST_REQUIRE(alone.data->on_update(wrong).has_value());
    }
    BOOST_TEST(alone.lines.size() == 1U);
    BOOST_TEST(alone.keys == 2U);
    // The tutorials, reset and cleared without end: one write, then the newest after its rest.
    for (int i = 0; i < 1000; ++i)
    {
        alone.data->on_tutorial_reset();
        alone.data->on_tutorial_clear();
    }
    BOOST_TEST(alone.keys == 3U);
    alone.run(200ms);
    BOOST_TEST(alone.keys == 3U); // the first are not given up yet
    alone.run(1s);
    BOOST_TEST(alone.keys == 6U); // the newest of the two slots and of the tutorials, each once
    BOOST_TEST(alone.ends());
}

BOOST_AUTO_TEST_SUITE_END()
