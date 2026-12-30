// SPDX-License-Identifier: MIT
// The characters of a world at a store that is played here: it loses, refuses, asks back, and starts again when it is told to.
#define BOOST_TEST_MODULE map_keeper
#include <boost/test/included/unit_test.hpp>

#include "map/Keeper.h"

#include <cm/link/PeerAuthority.h>
#include <cm/link/Tls.h>

#include <boost/asio/ip/address_v4.hpp>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
namespace msg = link::msg;
using msg::WorldLeftReason;
using Guid = Keeper::Guid;

namespace
{

// Everything is on one thread: run() until something is true.
class Stage
{
public:
    explicit Stage(std::chrono::milliseconds every = 50ms)
    {
        msg::CharacterImage maria;
        maria.identity.guid = 7;
        maria.identity.name = "Maria";
        maria.identity.race = 1;
        maria.rows.character_place.emplace().pos_x = 10;
        maria.rows.character_progress.emplace().money = 25;
        for (std::int16_t slot = 23; slot < 26; ++slot)
        {
            auto& item = maria.rows.item.emplace_back();
            item.item_id = 1000 + slot;
            item.slot = slot;
            item.entry = 25;
            item.stack_count = 1;
        }
        maria.rows.item_enchantment.push_back({.item_id = 1023, .enchant_slot = 0, .enchantment_id = 1900, .duration_ms = 0, .charges = 0});
        image = maria;
        open_store();
        KeeperOptions options;
        options.port = port;
        options.centre_key = centre.fingerprint();
        options.transport = link::Transport::network;
        options.every = every;
        options.again = 10ms;
        keeper = Keeper::open(io, log, "Realm", options,
            {.state =
                    [this](Guid guid) -> std::optional<Character> {
                        if (guid == 8)
                            return other;
                        if (!here)
                            return std::nullopt;
                        auto out = *here;
                        out.place.pos_x = x;
                        return out;
                    },
                .wanted =
                    [this](Guid guid, WorldLeftReason why) {
                        keeper->leave(guid, why);
                        here.reset();
                    },
                .left =
                    [this](Guid guid, WorldLeftReason why) {
                        left.push_back(why);
                        gone.push_back(guid);
                    },
                .on_ready = [] {},
                .named = [this](msg::CharacterName const& who) { names.push_back(who); },
                .reserved =
                    [this](msg::ReserveKind kind, std::uint64_t first, std::uint64_t last) {
                        kinds.push_back(kind);
                        numbers.emplace_back(first, last);
                    }})
                     .value();
        authority->pin_centre(keeper->key(), link::PeerRole::map, 101, "map");
        run([this] { return keeper->ready(); });
    }
    ~Stage()
    {
        keeper->stop();
        if (connection)
            connection->abort();
        listener->stop();
        (void)io.run_for(100ms);
    }

    void run(std::function<bool()> const& until, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (!until())
        {
            BOOST_REQUIRE(std::chrono::steady_clock::now() < end);
            (void)io.run_for(5ms);
            keeper->turn(std::chrono::steady_clock::now());
        }
    }
    void enter(std::uint64_t given = 5)
    {
        epoch = given;
        std::optional<bool> came;
        keeper->load(7, given, [&](cm::expected<Character, msg::WorldEnterResult> loaded) {
            came = loaded.has_value();
            if (loaded)
                here = *loaded;
        });
        run([&] { return came.has_value(); });
        BOOST_REQUIRE(*came);
        x = 10;
    }
    void confirm() const { (void)connection->notify(msg::DurableAck{{{7, epoch, writes.back().seq}}}); }

    void open_store()
    {
        link::ServerOptions server;
        server.name = "store";
        server.role = link::PeerRole::store;
        server.transport = link::Transport::network;
        listener = link::Listener::listen(io.get_executor(), link::make_tls_context(centre).value(), {boost::asio::ip::address_v4::loopback(), port}, authority, server,
            [this](std::shared_ptr<link::Connection> came) {
                connection = std::move(came);
                connection->on<msg::StoreHello>([this](msg::StoreHello const& hello, link::Responder<msg::StoreHello> const& answer) {
                    hellos.push_back(hello);
                    msg::StoreWelcome out;
                    out.era = era;
                    for (auto const& lease : hello.leases)
                        out.leases.push_back({lease.character, keeps ? msg::LeaseVerdict::keep : msg::LeaseVerdict::drop, 0, 0, last_applied});
                    (void)answer.reply(out);
                });
                connection->on<msg::CharacterWrites>([this](msg::CharacterWrites const& several) {
                    groups.push_back(several);
                    order.push_back("both");
                });
                connection->on<msg::LoadCharacter>([this](msg::LoadCharacter const& wanted, link::Responder<msg::LoadCharacter> const& answer) {
                    if (wanted.character == 8)
                    {
                        auto bob = image;
                        bob.identity.guid = 8;
                        bob.rows.item.clear();
                        bob.rows.item_enchantment.clear();
                        (void)answer.reply({msg::LoadResult::ok, bob});
                    }
                    else if (slow)
                        waiting.emplace(answer);
                    else
                        (void)answer.reply({msg::LoadResult::ok, image});
                });
                connection->on<msg::CharacterWrite>([this](msg::CharacterWrite const& write) {
                    order.push_back(std::to_string(write.character));
                    if (write.character == 8)
                        return others.push_back(write);
                    writes.push_back(write);
                    if (acknowledges)
                        confirm();
                });
                connection->on<msg::NameQuery>([this](msg::NameQuery const& query, link::Responder<msg::NameQuery> const& answer) {
                    ++name_queries;
                    if (busy)
                        return answer.fail(link::Errc::unavailable, "too much to do");
                    msg::NameList out;
                    for (auto const guid : query.characters)
                        out.names.push_back(guid == 8 ? msg::CharacterName{.character = 8, .state = msg::NameState::known, .name = "Bob", .declined_names = {}, .race = 1, .class_id = 1, .gender = 0}
                                                      : msg::CharacterName{.character = guid, .state = msg::NameState::unknown, .name = {}, .declined_names = {}, .race = 0, .class_id = 0, .gender = 0});
                    (void)answer.reply(out);
                });
                connection->on<msg::IdReserve>([this](msg::IdReserve const& wanted, link::Responder<msg::IdReserve> const& answer) {
                    reserves.push_back(wanted);
                    if (busy)
                        return answer.fail(link::Errc::unavailable, "too much to do");
                    (void)answer.reply({msg::IdResult::ok, 100, 99 + wanted.count});
                });
                connection->on<msg::CommandAck>([this](msg::CommandAck const& ack) { acks.push_back(ack.result); });
            })
                       .value();
        port = listener->local_endpoint().port();
    }
    void cut()
    {
        connection->abort();
        connection.reset();
        run([this] { return !keeper->ready(); });
        run([this] { return keeper->ready(); });
    }

    std::vector<msg::CharacterName> names;
    int name_queries = 0;
    std::vector<msg::ReserveKind> kinds; // of what was given
    std::vector<msg::IdReserve> reserves;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> numbers;
    bool busy = false;
    boost::asio::io_context io{1};
    cm::log::Log log;
    link::KeyPair centre = link::KeyPair::generate().value();
    std::shared_ptr<link::PeerAuthority> authority = std::make_shared<link::PeerAuthority>();
    std::uint16_t port = 0;
    std::shared_ptr<link::Listener> listener;
    std::shared_ptr<link::Connection> connection;
    std::shared_ptr<Keeper> keeper;

    // Two of them, that give each other something.
    void enter_both()
    {
        enter();
        std::optional<bool> came;
        keeper->load(8, 6, [&](cm::expected<Character, msg::WorldEnterResult> loaded) {
            came = loaded.has_value();
            if (loaded)
                other = *loaded;
        });
        run([&] { return came.has_value(); });
        acknowledges = false;
        order.clear();
    }
    bool give()
    {
        return keeper->together(7, 8, [this] {
            // The item 1023, with its enchantment; the others stay. 5 of money the other way.
            other->rows.item.push_back(here->rows.item.front());
            other->rows.item_enchantment = std::exchange(here->rows.item_enchantment, {});
            here->rows.item.erase(here->rows.item.begin());
            here->progress.money += 5;
            other->progress.money -= 5;
            return true;
        }, [this] { ++kept; });
    }
    std::optional<Character> other;
    std::vector<msg::CharacterWrite> others;
    std::vector<msg::CharacterWrites> groups;
    std::vector<std::string> order;
    std::vector<Guid> gone;
    int kept = 0;

    // The store's.
    msg::CharacterImage image;
    std::uint64_t era = 1;
    std::uint64_t epoch = 0;
    bool keeps = true;
    bool acknowledges = true;
    bool slow = false;
    std::uint32_t last_applied = 0;
    std::vector<msg::StoreHello> hellos;
    std::vector<msg::CharacterWrite> writes;
    std::vector<link::CommandResult> acks;
    std::optional<link::Responder<msg::LoadCharacter>> waiting;

    // The world's.
    std::optional<Character> here;
    double x = 0;
    std::vector<WorldLeftReason> left;
};

double place_in(msg::CharacterWrite const& write)
{
    auto const& row = write.difference.full_state ? write.difference.state.character_place : write.difference.changes.character_place.row;
    return row.value().pos_x;
}

} // namespace

BOOST_AUTO_TEST_CASE(it_is_written_as_it_plays_and_given_back)
{
    Stage stage;
    stage.enter();
    stage.x = 11;
    stage.run([&] { return stage.writes.size() >= 2; });
    BOOST_TEST(stage.writes[0].seq == 1U);
    BOOST_TEST(stage.writes[1].seq == 2U);
    BOOST_TEST(place_in(stage.writes[1]) == 11);
    BOOST_TEST(!stage.writes[1].difference.release);
    stage.acknowledges = false;
    stage.x = 12;
    stage.keeper->leave(7, WorldLeftReason::logout);
    stage.here.reset();
    stage.run([&] { return stage.writes.back().difference.release; });
    BOOST_TEST(place_in(stage.writes.back()) == 12);
    BOOST_TEST(stage.left.empty()); // not before it is on the disk
    auto const written = stage.writes.size();
    stage.run([&, until = std::chrono::steady_clock::now() + 200ms] { return std::chrono::steady_clock::now() > until; });
    BOOST_TEST(stage.writes.size() == written); // nothing after the last one
    stage.confirm();
    stage.run([&] { return stage.left.size() == 1; });
    BOOST_TEST((stage.left[0] == WorldLeftReason::logout));
    BOOST_TEST(!stage.keeper->holds(7));
}

// How long it was away is the store's to say; unknown is not "just now".
BOOST_AUTO_TEST_CASE(it_comes_with_how_long_it_was_away)
{
    Stage stage;
    stage.enter();
    BOOST_TEST(!stage.here->absent.has_value());
    stage.keeper->leave(7, WorldLeftReason::logout);
    stage.run([&] { return stage.left.size() == 1; });
    for (std::uint32_t const away : {0U, 3601U, 0xFFFFFFFFU})
    {
        stage.image.absence_known = true;
        stage.image.absent_s = away;
        stage.left.clear();
        stage.enter(stage.epoch + 1);
        BOOST_REQUIRE(stage.here->absent.has_value());
        BOOST_TEST(stage.here->absent->count() == away);
        stage.keeper->leave(7, WorldLeftReason::logout);
        stage.run([&] { return stage.left.size() == 1; });
    }
}

// Not before its hour, but when it is said to be worth it.
BOOST_AUTO_TEST_CASE(it_is_written_soon_when_it_is_asked)
{
    Stage stage{10min};
    stage.enter();
    stage.x = 11;
    stage.run([&, until = std::chrono::steady_clock::now() + 200ms] { return std::chrono::steady_clock::now() > until; });
    BOOST_TEST(stage.writes.empty());
    stage.keeper->soon(8); // nobody
    stage.keeper->soon(7);
    stage.run([&] { return !stage.writes.empty(); });
    BOOST_TEST(place_in(stage.writes[0]) == 11);
    stage.run([&, until = std::chrono::steady_clock::now() + 200ms] { return std::chrono::steady_clock::now() > until; });
    BOOST_TEST(stage.writes.size() == 1U); // once
}

// The store missed a write: it is given all of it, the last one too.
BOOST_AUTO_TEST_CASE(a_gap_is_filled_by_the_whole_character)
{
    Stage stage;
    stage.enter();
    stage.run([&] { return !stage.writes.empty(); });
    stage.acknowledges = false;
    stage.x = 13;
    stage.keeper->leave(7, WorldLeftReason::logout);
    stage.here.reset();
    stage.run([&] { return stage.writes.back().difference.release; });
    auto const last = stage.writes.back().seq;
    stage.writes.clear();
    (void)stage.connection->notify(msg::WriteRefused{7, 5, last, link::WriteRefusal::gap, 0, {}});
    stage.run([&] { return !stage.writes.empty(); });
    auto const& whole = stage.writes.back();
    BOOST_TEST(whole.difference.full_state);
    BOOST_TEST(whole.difference.release);
    BOOST_TEST(place_in(whole) == 13);
    BOOST_TEST(whole.difference.state.character_progress.value().money == 25);
    // What this world knows nothing of is there too: the store deletes what a whole character does not have.
    BOOST_TEST((whole.difference.state.item == stage.image.rows.item));
    BOOST_TEST((whole.difference.state.item_enchantment == stage.image.rows.item_enchantment));
    stage.confirm();
    stage.run([&] { return stage.left.size() == 1; });
}

BOOST_AUTO_TEST_CASE(a_link_that_falls_loses_nothing)
{
    Stage stage;
    stage.enter();
    stage.run([&] { return !stage.writes.empty(); });
    stage.acknowledges = false;
    stage.x = 14;
    stage.keeper->leave(7, WorldLeftReason::logout);
    stage.here.reset();
    stage.run([&] { return stage.writes.back().difference.release; });
    auto const last = stage.writes.back().seq;
    stage.writes.clear();
    // It did not have it: it comes again, with its number.
    stage.last_applied = last - 1;
    stage.cut();
    BOOST_REQUIRE(stage.hellos.back().leases.size() == 1U);
    BOOST_TEST(stage.hellos.back().leases[0].epoch == 5U);
    stage.run([&] { return !stage.writes.empty(); });
    BOOST_TEST(stage.writes.back().seq == last);
    BOOST_TEST(place_in(stage.writes.back()) == 14);
    BOOST_TEST(stage.left.empty());
    // It had it, and its answer was lost: it is said by the welcome.
    stage.writes.clear();
    stage.last_applied = last;
    stage.cut();
    stage.run([&] { return stage.left.size() == 1; });
    BOOST_TEST(stage.writes.empty());
}

BOOST_AUTO_TEST_CASE(what_is_not_held_any_more_is_not_written)
{
    for (bool const refused : {false, true})
    {
        Stage stage;
        stage.enter();
        stage.run([&] { return !stage.writes.empty(); });
        if (refused)
        {
            stage.acknowledges = false;
            stage.run([&, before = stage.writes.size()] { return stage.writes.size() > before; });
            (void)stage.connection->notify(msg::WriteRefused{7, 5, stage.writes.back().seq, link::WriteRefusal::stale_epoch, 0, {}});
            stage.run([&] { return !stage.left.empty(); });
        }
        else
        {
            stage.era = 2; // it started again, and gave everyone back
            stage.keeps = false;
            stage.cut();
        }
        BOOST_REQUIRE(stage.left.size() == 1U);
        BOOST_TEST((stage.left[0] == WorldLeftReason::lost));
        stage.writes.clear();
        stage.run([&, until = std::chrono::steady_clock::now() + 200ms] { return std::chrono::steady_clock::now() > until; });
        BOOST_TEST(stage.writes.empty());
        BOOST_TEST(!stage.keeper->holds(7));
        // It may come back, given again.
        stage.keeps = true;
        stage.acknowledges = true;
        stage.writes.clear();
        stage.enter(6);
        stage.run([&] { return !stage.writes.empty(); });
        BOOST_TEST(stage.writes[0].epoch == 6U);
        BOOST_TEST(stage.writes[0].seq == 1U);
    }
}

// The store away, or that has too much to do, is no answer: a client told that its friend is nobody would forget him.
BOOST_AUTO_TEST_CASE(names_are_asked_until_the_store_knows)
{
    Stage stage;
    stage.connection->abort();
    stage.connection.reset();
    stage.run([&] { return !stage.keeper->ready(); });
    stage.keeper->who_is(8);
    stage.keeper->who_is(9);
    stage.busy = true;
    stage.run([&] { return stage.name_queries >= 3; });
    BOOST_TEST(stage.names.empty());
    stage.busy = false;
    stage.run([&] { return !stage.names.empty(); });
    BOOST_REQUIRE(stage.names.size() == 2U);
    BOOST_TEST(stage.names[0].name == "Bob");
    BOOST_TEST(stage.names[1].character == 9U);
    BOOST_TEST(stage.names[1].name.empty());
    auto const before = stage.name_queries;
    // More than one question holds.
    for (Guid guid = 100; guid < 700; ++guid)
        stage.keeper->who_is(guid);
    stage.run([&] { return stage.names.size() == 602; });
    BOOST_TEST(stage.name_queries == before + 3);
}

// Its last write says whether its player quit the game, sent again as a whole too; and what comes after that is not listened to.
// Asked again with the same key until they are given: the store gives them once for a key.
BOOST_AUTO_TEST_CASE(numbers_for_the_items_to_come)
{
    Stage stage;
    stage.busy = true;
    stage.keeper->reserve(msg::ReserveKind::item, 50);
    stage.keeper->reserve(msg::ReserveKind::item, 50); // it waits already
    stage.run([&] { return stage.reserves.size() >= 3; });
    BOOST_TEST(stage.numbers.empty());
    stage.busy = false;
    stage.run([&] { return !stage.numbers.empty(); });
    BOOST_TEST((stage.numbers == std::vector<std::pair<std::uint64_t, std::uint64_t>>{{100, 149}}));
    for (auto const& one : stage.reserves)
    {
        BOOST_TEST(one.key == stage.reserves.front().key);
        BOOST_TEST(one.count == 50U);
        BOOST_TEST((one.kind == msg::ReserveKind::item));
    }
    auto const asked = stage.reserves.size();
    stage.keeper->reserve(msg::ReserveKind::item, 20);
    stage.cut();
    stage.run([&] { return stage.numbers.size() == 2; });
    BOOST_TEST(stage.reserves.size() > asked);
    BOOST_TEST(stage.reserves.back().key != stage.reserves.front().key); // other ones
    // Another kind does not wait for the first.
    stage.keeper->reserve(msg::ReserveKind::item, 20);
    stage.keeper->reserve(msg::ReserveKind::corpse, 5);
    stage.run([&] { return stage.numbers.size() == 4; });
    BOOST_TEST(std::ranges::count(stage.kinds, msg::ReserveKind::corpse) == 1);
    BOOST_TEST((stage.kinds.back() == msg::ReserveKind::corpse ? stage.numbers[3].second - stage.numbers[3].first : stage.numbers[2].second - stage.numbers[2].first) == 4U);
}

BOOST_AUTO_TEST_CASE(who_quits_says_so_and_nobody_else)
{
    for (auto const why : {WorldLeftReason::logout, WorldLeftReason::returned, WorldLeftReason::lost, WorldLeftReason::stopping})
    {
        Stage stage;
        stage.enter();
        stage.acknowledges = false;
        stage.keeper->leave(7, why);
        stage.here.reset();
        stage.keeper->leave(7, why == WorldLeftReason::logout ? WorldLeftReason::returned : WorldLeftReason::logout); // its client is cut meanwhile
        stage.run([&] { return !stage.writes.empty() && stage.writes.back().difference.release; });
        BOOST_TEST(stage.writes.back().difference.logout);
        BOOST_TEST(stage.writes.back().difference.quit == (why == WorldLeftReason::logout));
        for (auto const& before : stage.writes)
            BOOST_TEST((before.difference.release || !before.difference.quit));
        stage.confirm();
        stage.run([&] { return stage.left.size() == 1; });
        BOOST_TEST((stage.left[0] == why));
    }
}

BOOST_AUTO_TEST_CASE(it_is_asked_back)
{
    Stage stage;
    auto const ask = [&](std::uint32_t character, std::uint64_t epoch) {
        stage.acks.clear();
        (void)stage.connection->notify(msg::ReturnCharacter{1, character, epoch, msg::ReturnReason::login_elsewhere});
        stage.run([&] { return !stage.acks.empty(); });
        return stage.acks.back();
    };
    BOOST_TEST((ask(7, 5) == link::CommandResult::not_loaded));
    // While it is on its way: it does not come.
    stage.slow = true;
    std::optional<msg::WorldEnterResult> why;
    stage.keeper->load(7, 5, [&](cm::expected<Character, msg::WorldEnterResult> const& loaded) { why = loaded ? msg::WorldEnterResult::ok : loaded.error(); });
    stage.run([&] { return stage.waiting.has_value(); });
    BOOST_TEST((ask(7, 5) == link::CommandResult::not_loaded));
    BOOST_TEST((why == msg::WorldEnterResult::not_given));
    (void)stage.waiting->reply({msg::LoadResult::ok, stage.image}); // too late
    stage.slow = false;
    stage.enter(6);
    BOOST_TEST((ask(7, 5) == link::CommandResult::stale)); // said of before
    BOOST_TEST(stage.left.empty());
    BOOST_TEST((ask(7, 6) == link::CommandResult::done));
    stage.run([&] { return stage.left.size() == 1; });
    BOOST_TEST((stage.left[0] == WorldLeftReason::returned));
    BOOST_TEST(stage.writes.back().difference.release);
}

// All its rows come in, and go out as they are: what the world does not touch is not written again, and is in the whole one.
BOOST_AUTO_TEST_CASE(what_it_has_comes_in_and_goes_out)
{
    Stage stage;
    auto& kept = stage.image.rows;
    kept.character_sheet.emplace().outfit_given = true;
    kept.character_spell = {{.spell_id = 78}, {.spell_id = 133}};
    kept.character_aura.push_back({.aura_index = 0, .spell_id = 1243, .caster_guid = 7, .item_id = {}, .max_duration_ms = 5, .remaining_ms = 4});
    kept.character_aura_effect = {{.aura_index = 0, .effect_index = 1, .base_points = 3, .periodic_time_ms = 0}};
    kept.character_quest_done = {{.quest_id = 5}}; // nothing here knows of it
    stage.enter();
    BOOST_REQUIRE(stage.here.has_value());
    BOOST_TEST((stage.here->rows == kept));
    stage.run([&] { return stage.writes.size() >= 2; });
    for (auto const& write : stage.writes)
    {
        auto rest = write.difference.changes;
        rest.character_place = {};
        rest.character_progress = {};
        BOOST_TEST(rest.empty());
    }

    stage.writes.clear();
    stage.here->rows.character_spell.push_back({.spell_id = 168});
    stage.here->rows.character_sheet->spells_given = true;
    stage.here->rows.item.pop_back();
    stage.run([&] { return stage.writes.size() >= 3; });
    std::size_t told = 0;
    for (auto const& write : stage.writes)
    {
        auto const& changes = write.difference.changes;
        if (changes.character_spell.empty())
        {
            BOOST_TEST(changes.character_sheet.empty());
            BOOST_TEST(changes.item.empty());
            continue;
        }
        ++told; // at once, and once
        BOOST_REQUIRE(changes.character_spell.put.size() == 1U);
        BOOST_TEST(changes.character_spell.put[0].spell_id == 168);
        BOOST_TEST(changes.character_spell.deleted.empty());
        BOOST_TEST(changes.character_sheet.row.spells_given);
        BOOST_TEST(changes.character_sheet.row.outfit_given);
        BOOST_REQUIRE(changes.item.deleted.size() == 1U);
        BOOST_TEST(changes.item.deleted[0].item_id == 1025);
        BOOST_TEST(changes.item.put.empty());
        BOOST_TEST(changes.character_aura.empty());
    }
    BOOST_TEST(told == 1U);

    stage.acknowledges = false;
    stage.keeper->leave(7, WorldLeftReason::logout);
    auto const rows = stage.here->rows;
    stage.here.reset();
    stage.run([&] { return stage.writes.back().difference.release; });
    auto const last = stage.writes.back().seq;
    (void)stage.connection->notify(msg::WriteRefused{7, 5, last, link::WriteRefusal::gap, 0, {}});
    stage.run([&] { return stage.writes.back().difference.full_state; });
    auto whole = stage.writes.back().difference.state;
    whole.character_place = rows.character_place;
    whole.character_progress = rows.character_progress;
    BOOST_TEST((whole == rows));
    stage.confirm();
    stage.run([&] { return stage.left.size() == 1; });
}

// Several saves while the store is away are one: all that changed since the last that left, what came and went again not at all.
BOOST_AUTO_TEST_CASE(what_waits_takes_what_changes_meanwhile)
{
    Stage stage;
    stage.image.rows.character_sheet.emplace();
    stage.image.rows.character_spell = {{.spell_id = 78}};
    stage.enter();
    stage.run([&] { return !stage.writes.empty(); });
    stage.last_applied = stage.writes.back().seq;
    stage.connection->abort();
    stage.connection.reset();
    stage.run([&] { return !stage.keeper->ready(); });
    stage.listener->stop();
    stage.writes.clear();
    auto const pass = [&] { stage.run([&, until = std::chrono::steady_clock::now() + 120ms] { return std::chrono::steady_clock::now() > until; }); };
    auto& spells = stage.here->rows.character_spell;
    spells.push_back({.spell_id = 133});
    pass();
    spells.push_back({.spell_id = 168});
    pass();
    spells.erase(spells.begin()); // 78
    std::erase_if(spells, [](auto const& row) { return row.spell_id == 133; });
    pass();
    BOOST_TEST(stage.writes.empty());
    stage.open_store();
    stage.run([&] { return !stage.writes.empty(); });
    auto const& changes = stage.writes.front().difference.changes.character_spell;
    BOOST_REQUIRE(changes.put.size() == 1U);
    BOOST_TEST(changes.put[0].spell_id == 168);
    BOOST_REQUIRE(changes.deleted.size() == 1U);
    BOOST_TEST(changes.deleted[0].spell_id == 78);
}

// One of before the sheets comes in as ever, and is given an empty one with its first write.
BOOST_AUTO_TEST_CASE(one_without_a_sheet_is_given_one)
{
    Stage stage;
    BOOST_REQUIRE(!stage.image.rows.character_sheet.has_value());
    stage.enter();
    BOOST_REQUIRE(stage.here->rows.character_sheet.has_value());
    BOOST_TEST((*stage.here->rows.character_sheet == msg::gen::CharacterSheetRow{}));
    stage.run([&] { return stage.writes.size() >= 2; });
    auto const& given = stage.writes[0].difference.changes.character_sheet;
    BOOST_TEST((given.op == msg::gen::OneOp::put));
    BOOST_TEST(!given.row.outfit_given);
    BOOST_TEST(!given.row.spells_given);
    BOOST_TEST(stage.writes[1].difference.changes.character_sheet.empty());
}

// What each has goes first, by itself; then what changed hands, for the two in one message, and nothing else.
BOOST_AUTO_TEST_CASE(two_are_written_together)
{
    Stage stage{10min};
    stage.enter_both();
    stage.here->progress.money += 100; // since the last write
    BOOST_REQUIRE(stage.give());
    stage.run([&] { return !stage.groups.empty(); });
    BOOST_TEST(stage.order == (std::vector<std::string>{"7", "8", "both"}), boost::test_tools::per_element());
    BOOST_TEST(stage.writes.back().difference.changes.character_progress.row.money == 125);
    auto const& writes = stage.groups[0].writes;
    BOOST_REQUIRE(writes.size() == 2U);
    BOOST_TEST(stage.groups[0].consumed.empty());
    BOOST_TEST(writes[0].character == 7U);
    BOOST_TEST(writes[0].epoch == 5U);
    BOOST_TEST(writes[0].seq == 2U);
    BOOST_TEST(writes[1].character == 8U);
    BOOST_TEST(writes[1].epoch == 6U);
    BOOST_TEST(writes[1].seq == 2U);
    BOOST_TEST(writes[0].difference.changes.character_progress.row.money == 130);
    BOOST_TEST(writes[1].difference.changes.character_progress.row.money == 20);
    BOOST_TEST(writes[0].difference.changes.item.deleted.empty()); // it is not destroyed: the other has it
    BOOST_TEST(writes[0].difference.changes.item_enchantment.replaced.empty()); // nor is what hangs on it
    BOOST_TEST(writes[0].difference.changes.item.put.empty());
    BOOST_REQUIRE(writes[1].difference.changes.item.put.size() == 1U);
    BOOST_TEST(writes[1].difference.changes.item.put[0].item_id == 1023);
    BOOST_TEST(writes[1].difference.changes.item_enchantment.rows.size() == 1U);
    BOOST_TEST(stage.kept == 0);
    (void)stage.connection->notify(msg::DurableAck{{{7, 5, 1}, {8, 6, 1}}});
    stage.run([&, until = std::chrono::steady_clock::now() + 100ms] { return std::chrono::steady_clock::now() > until; });
    BOOST_TEST(stage.kept == 0);
    (void)stage.connection->notify(msg::DurableAck{{{7, 5, 2}, {8, 6, 2}}});
    stage.run([&] { return stage.kept != 0; });
    // What they do then is written as before, from there.
    stage.here->progress.money += 1;
    stage.writes.clear();
    stage.keeper->soon(7);
    stage.run([&] { return !stage.writes.empty(); });
    BOOST_TEST(stage.writes[0].seq == 3U);
    BOOST_TEST(stage.writes[0].difference.changes.item.deleted.empty());
    BOOST_TEST(stage.kept == 1);
}

BOOST_AUTO_TEST_CASE(two_are_not_written_when_nothing_changed)
{
    Stage stage{10min};
    stage.enter_both();
    BOOST_TEST(!stage.keeper->together(7, 8, [] { return false; }, [] {}));
    BOOST_TEST(!stage.keeper->together(7, 9, [] { return true; }, [] {}));
    BOOST_TEST(!stage.keeper->together(7, 7, [] { return true; }, [] {}));
    stage.keeper->leave(8, WorldLeftReason::logout);
    BOOST_TEST(!stage.give());
    stage.connection->abort();
    stage.connection.reset();
    stage.run([&] { return !stage.keeper->ready(); });
    BOOST_TEST(!stage.give());
    stage.run([&] { return stage.keeper->ready(); });
    BOOST_TEST(stage.groups.empty());
}

// It did not reach the store: written again as a whole, one would have what the other has still. Both are out instead, whoever the store
// speaks of, and nothing more is written of them.
BOOST_AUTO_TEST_CASE(an_exchange_that_is_lost_is_lost_for_the_two)
{
    using link::WriteRefusal;
    for (auto const why : {WriteRefusal::gap, WriteRefusal::stale_epoch, WriteRefusal::invalid})
        for (Guid const of : {7U, 8U})
            for (bool const leaves : {false, true})
            BOOST_TEST_CONTEXT(static_cast<int>(why) << ", of " << of << (leaves ? ", that leaves" : ""))
            {
                Stage stage{10min};
                stage.enter_both();
                BOOST_REQUIRE(stage.give());
                if (leaves)
                    stage.keeper->leave(7, WorldLeftReason::logout);
                stage.run([&] { return !stage.groups.empty(); });
                (void)stage.connection->notify(msg::DurableAck{{{7, 5, 1}, {8, 6, 1}}});
                (void)stage.connection->notify(msg::WriteRefused{of, of == 7 ? 5U : 6U, 2, why, 1, {}});
                stage.run([&] { return stage.gone.size() == 2; });
                BOOST_TEST((std::ranges::count(stage.left, WorldLeftReason::lost) == 2));
                BOOST_TEST(!stage.keeper->holds(7));
                BOOST_TEST(!stage.keeper->holds(8));
                BOOST_TEST(stage.kept == 0);
                stage.writes.clear();
                stage.others.clear();
                stage.run([&, until = std::chrono::steady_clock::now() + 60ms] { return std::chrono::steady_clock::now() > until; });
                BOOST_TEST(stage.writes.empty());
                BOOST_TEST(stage.others.empty());
            }
}

// It has it, whatever comes after: a later write that is missed is filled as ever.
BOOST_AUTO_TEST_CASE(an_exchange_that_is_kept_is_not_undone)
{
    Stage stage{10min};
    stage.enter_both();
    BOOST_REQUIRE(stage.give());
    stage.run([&] { return !stage.groups.empty(); });
    (void)stage.connection->notify(msg::DurableAck{{{7, 5, 2}, {8, 6, 2}}});
    stage.run([&] { return stage.kept == 1; });
    stage.writes.clear();
    stage.keeper->soon(7);
    stage.run([&] { return !stage.writes.empty(); });
    stage.writes.clear();
    (void)stage.connection->notify(msg::WriteRefused{7, 5, 3, link::WriteRefusal::gap, 2, {}});
    stage.run([&] { return !stage.writes.empty(); });
    BOOST_TEST(stage.writes[0].difference.full_state);
    BOOST_TEST(stage.writes[0].difference.state.item.size() == 2U);
    BOOST_TEST(stage.left.empty());
    // The link falls before the store answers, and it had it: the welcome says so.
    BOOST_REQUIRE(stage.keeper->together(8, 7, [&] {
        stage.other->progress.money -= 1;
        stage.here->progress.money += 1;
        return true;
    }, [&] { ++stage.kept; }));
    stage.run([&] { return stage.groups.size() == 2; });
    stage.last_applied = 6;
    stage.cut();
    stage.run([&] { return stage.kept == 2; });
    BOOST_TEST(stage.left.empty());
}
