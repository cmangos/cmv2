// SPDX-License-Identifier: MIT
// The channels of the game by their number, zone and faction; those of the players; what becomes of them when the service starts again.
#include <boost/test/unit_test.hpp>

#include "CoreSupport.h"

#include "social/core/Channels.h"
#include "social/core/Chat.h"

#include <map>
#include <string>
#include <string_view>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
using Kind = msg::ChannelEventKind;
using Verb = msg::ChannelVerb;

namespace
{

struct Fixture : World
{
    Fixture()
    {
        begin();
        // Maria (relay A, session 77) and Bob (relay B, session 12): Alliance, in the field.
        enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
        enter(map_2, player(4212, 13, "Bob", {relay_b, 12}));
    }
    // The service, started; `data`: its map gave the game data.
    void begin(bool data = true)
    {
        start();
        channels = &realm->channels;
        chat = &realm->chat;
        if (data)
            give_data();
    }
    void give_data() { channels->set_data(GameData::from(game_data()).value()); }
    void enter(ProcessId map, msg::PlayerPresence p, std::uint32_t zone = field)
    {
        p.facts.zone = zone;
        World::enter(map, p);
    }
    void move(std::uint32_t guid, std::uint32_t zone)
    {
        auto const* known = realm->presence.find(guid);
        auto facts = known->facts;
        facts.zone = zone;
        realm->facts(known->map, guid, known->epoch, facts);
    }
    // What its relay brings back.
    void resume(std::uint32_t guid, std::string name, std::string password, std::uint8_t rights)
    {
        auto const* p = realm->presence.find(guid);
        chat->on_channel(p->route.relay, msg::ChannelCommand{p->route.session, p->account, guid, Verb::resume, {0, 0, std::move(name)}, {},
            std::move(password), rights}, now);
    }
    [[nodiscard]] std::uint8_t rights(std::uint32_t guid, std::string const& name)
    {
        clear();
        command(guid, Verb::list, {0, 0, name});
        for (auto* const port : {a.get(), b.get()})
            for (auto const& event : port->all<msg::ChannelEvent>())
                for (auto const& member : event.members)
                    if (member.guid == guid)
                        return member.flags;
        return 0xFF;
    }

    void command(std::uint32_t guid, Verb verb, msg::ChannelRef channel, std::string target = {},
                 std::string argument = {})
    {
        auto const* p = realm->presence.find(guid);
        chat->on_channel(p->route.relay,
                         msg::ChannelCommand{p->route.session, p->account, guid, verb, std::move(channel),
                                             std::move(target), std::move(argument), 0},
                         now);
    }

    void join(std::uint32_t guid, std::uint32_t number) { command(guid, Verb::join, {number, 0, {}}); }
    void join(std::uint32_t guid, std::string name, std::string password = {})
    {
        command(guid, Verb::join, {0, 0, std::move(name)}, {}, std::move(password));
    }

    void say(std::uint32_t guid, msg::ChannelRef channel, std::string text, std::uint32_t language = 7)
    {
        auto const* p = realm->presence.find(guid);
        chat->on_chat(p->route.relay,
                      msg::ChatSend{p->route.session, p->account, guid, msg::ChatType::channel, language, channel.game,
                                    channel.name, std::move(text)},
                      now);
    }

    // The channel events a relay received, then forgotten.
    std::vector<msg::ChannelEvent> events(RecordingPort& port)
    {
        auto out = port.all<msg::ChannelEvent>();
        port.sent.clear();
        return out;
    }
    std::vector<msg::ChatEvent> chats(RecordingPort& port)
    {
        auto out = port.all<msg::ChatEvent>();
        port.sent.clear();
        return out;
    }
    void clear()
    {
        a->sent.clear();
        b->sent.clear();
    }

    Channels* channels = nullptr;
    Chat* chat = nullptr;
};

} // namespace

BOOST_AUTO_TEST_SUITE(channels)

BOOST_AUTO_TEST_CASE(the_game_data_comes_from_a_maps_message)
{
    auto const data = GameData::from(game_data());
    BOOST_REQUIRE(data.has_value());
    BOOST_TEST((data->expansion() == link::Expansion::tbc));
    BOOST_TEST(data->source() == "written by hand");
    BOOST_TEST(data->channels().size() == 5u);
    BOOST_TEST(data->channel(general)->zone_dependent());
    BOOST_TEST(!data->channel(general)->city_only());
    BOOST_TEST(data->channel(general)->names.size() == 4u);
    BOOST_TEST(data->channel(trade)->city_only());
    BOOST_TEST(data->channel(trade)->city_named());
    BOOST_TEST(!data->channel(world_defense)->zone_dependent());
    BOOST_TEST(data->channel(lfg)->looking_for_group());
    BOOST_TEST(data->channel(7) == nullptr);
    BOOST_TEST(data->capital(capital_a));
    BOOST_TEST(!data->capital(field));
    BOOST_TEST(data->city_zone(capital_b));
    BOOST_TEST(!data->city_zone(field));
    BOOST_TEST(data->city_area() == city);
    // The short names of every locale are reserved; the patterns are not names a custom channel could take.
    BOOST_TEST(data->reserved("general"));
    BOOST_TEST(data->reserved("général"));
    BOOST_TEST(data->reserved("worlddefense"));
    BOOST_TEST(!data->reserved("general - %s"));

    // A channel given twice is refused; zones 0 and empty names are left out.
    auto twice = game_data();
    twice.channels.push_back(twice.channels.front());
    BOOST_TEST(!GameData::from(twice).has_value());
    auto zeros = game_data();
    zeros.capitals.push_back(0);
    zeros.city_zones.push_back(0);
    zeros.channels.front().names.emplace_back();
    auto const kept = GameData::from(zeros);
    BOOST_REQUIRE(kept.has_value());
    BOOST_TEST(!kept->capital(0));
    BOOST_TEST(!kept->city_zone(0));
    BOOST_TEST(kept->channel(general)->names.size() == 4u);
}

BOOST_FIXTURE_TEST_CASE(one_general_per_zone_whatever_the_language, Fixture)
{
    join(4211, general);
    join(4212, general);
    auto const to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined));
    BOOST_TEST(to_a[0].channel.game == general);
    BOOST_TEST(to_a[0].channel.zone == field); // the relay renders "General - <zone>" in its client's language
    BOOST_TEST(to_a[0].channel.name.empty());
    BOOST_TEST(events(*b).at(0).count == 2u);
    say(4211, {general, 0, {}}, "hello all", 7);
    auto const heard_a = chats(*a);
    auto const heard_b = chats(*b);
    BOOST_REQUIRE(heard_a.size() == 1u); // the sender hears itself
    BOOST_REQUIRE(heard_b.size() == 1u); // one copy per relay
    BOOST_TEST((heard_b[0].type == msg::ChatEventType::channel));
    BOOST_TEST(heard_b[0].channel.game == general);
    BOOST_TEST(heard_b[0].channel.zone == field);
    BOOST_TEST(heard_b[0].language == 0u); // all understand a channel
    BOOST_TEST(heard_b[0].sender.name == "Maria");
    BOOST_TEST(heard_b[0].text == "hello all");
    // The game's channels announce nobody.
    BOOST_TEST(channels->members(1, general, field) == (std::vector<Guid>{4211, 4212}));
}

BOOST_FIXTURE_TEST_CASE(a_zone_change_renames_and_trade_is_one_for_all_capitals, Fixture)
{
    join(4211, general);
    join(4211, trade); // outside the cities: suspended, its slot kept
    auto to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 2u);
    BOOST_TEST((to_a[1].kind == Kind::you_left));
    BOOST_TEST(to_a[1].suspended);
    BOOST_TEST(to_a[1].channel.game == trade);

    move(4211, capital_a);
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 2u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined)); // General renamed: the client shows "changed channel"
    BOOST_TEST(to_a[0].channel.zone == capital_a);
    BOOST_TEST((to_a[1].kind == Kind::you_joined)); // Trade back
    BOOST_TEST(to_a[1].channel.game == trade);
    BOOST_TEST(to_a[1].channel.zone == city);       // "Trade - City", in every capital
    BOOST_TEST(channels->members(1, general, field).empty());
    BOOST_TEST(channels->members(1, general, capital_a) == std::vector<Guid>{4211});

    enter(map_2, player(4212, 13, "Bob", {relay_b, 12}), capital_b); // another capital
    join(4212, trade);
    BOOST_TEST(channels->members(1, trade, city) == (std::vector<Guid>{4211, 4212}));
    clear();
    say(4212, {trade, 0, {}}, "WTS");
    BOOST_TEST(chats(*a).size() == 1u);

    move(4211, field_2); // out of the cities: Trade suspended, General renamed
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 2u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined));
    BOOST_TEST(to_a[0].channel.zone == field_2);
    BOOST_TEST((to_a[1].kind == Kind::you_left));
    BOOST_TEST(to_a[1].suspended);
    BOOST_TEST(channels->members(1, trade, city) == std::vector<Guid>{4212});
    say(4211, {trade, 0, {}}, "still?");
    BOOST_TEST((events(*a).at(0).kind == Kind::not_member));
    BOOST_TEST(channels->counters().renames == 3u);
    BOOST_TEST(channels->counters().suspends == 2u);
}

BOOST_FIXTURE_TEST_CASE(the_factions_apart_unless_the_realm_joins_them, Fixture)
{
    auto horde = player(4214, 15, "Grom", {relay_b, 13});
    horde.facts.faction = link::Faction::horde;
    enter(map_2, horde);
    join(4211, world_defense);
    join(4214, world_defense);
    BOOST_TEST(channels->members(1, world_defense, 0) == std::vector<Guid>{4211});
    BOOST_TEST(channels->members(2, world_defense, 0) == std::vector<Guid>{4214});
    // A realm whose factions share channels: one for both, in the universal language; the seats follow at once.
    realm->rules.set_shared(Together::channel);
    channels->rules_changed();
    BOOST_TEST(channels->members(0, world_defense, 0) == (std::vector<Guid>{4211, 4214}));
    BOOST_TEST(channels->members(1, world_defense, 0).empty());
    join(4211, general);
    join(4214, general);
    BOOST_TEST(channels->members(0, general, field) == (std::vector<Guid>{4211, 4214}));
    clear();
    say(4214, {general, 0, {}}, "zug", 7);
    BOOST_TEST(chats(*a).at(0).language == 0u);
}

BOOST_FIXTURE_TEST_CASE(looking_for_group_is_reserved_and_unknown_numbers_refused, Fixture)
{
    join(4211, lfg);
    join(4211, 99);
    auto const to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 2u);
    BOOST_TEST((to_a[0].kind == Kind::not_in_lfg));
    BOOST_TEST((to_a[1].kind == Kind::invalid_name));
    set_account(12, 2); // a game master may
    join(4211, lfg);
    BOOST_TEST((events(*a).at(0).kind == Kind::you_joined));
}

// 3.3.5a: for everybody, in the cities, one for all of them; its place waits elsewhere, as Trade's.
BOOST_FIXTURE_TEST_CASE(looking_for_group_is_open_in_the_cities_of_3_3_5a, Fixture)
{
    realm->rules.expansion = link::Expansion::wotlk;
    auto data = game_data();
    data.expansion = link::Expansion::wotlk;
    data.channels.back() = {lfg, 0x40039, {"LookingForGroup"}};
    channels->set_data(GameData::from(data).value());
    join(4211, lfg);
    auto to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::you_left));
    BOOST_TEST(to_a[0].suspended);
    move(4211, capital_a);
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined));
    BOOST_TEST(to_a[0].channel.game == lfg);
    BOOST_TEST(to_a[0].channel.zone == 0u);
    move(4212, capital_b);
    join(4212, lfg);
    BOOST_TEST((events(*b).at(0).kind == Kind::you_joined));
    BOOST_TEST(channels->members(1, lfg, 0) == (std::vector<Guid>{4211, 4212}));
    move(4211, capital_b); // from one to the next: nothing
    BOOST_TEST(events(*a).empty());
    move(4211, field);
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST(to_a[0].suspended);
    BOOST_TEST(channels->members(1, lfg, 0) == std::vector<Guid>{4212});
}

BOOST_FIXTURE_TEST_CASE(a_custom_channel_its_owner_and_its_password, Fixture)
{
    join(4211, "Guildies", "secret");
    auto to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined));
    BOOST_TEST(to_a[0].channel.game == 0u);
    BOOST_TEST(to_a[0].channel.name == "Guildies");

    join(4212, "GUILDIES", "wrong"); // the name, case aside
    BOOST_TEST((events(*b).at(0).kind == Kind::wrong_password));
    join(4212, "guildies", "secret");
    auto to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u); // told it joined, not that someone did
    BOOST_TEST((to_b[0].kind == Kind::you_joined));
    BOOST_TEST(to_b[0].channel.name == "Guildies"); // as created
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::joined)); // custom channels announce
    BOOST_TEST(to_a[0].player.name == "Bob");

    command(4212, Verb::list, {0, 0, "guildies"});
    to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u);
    BOOST_TEST((to_b[0].kind == Kind::list));
    BOOST_REQUIRE(to_b[0].members.size() == 2u);
    BOOST_TEST(to_b[0].members[0].name == "Maria");
    BOOST_TEST(to_b[0].members[0].flags == (msg::channel_flag::owner | msg::channel_flag::moderator));
    BOOST_TEST(to_b[0].members[1].flags == 0u);

    command(4212, Verb::password, {0, 0, "guildies"}, {}, "x");
    BOOST_TEST((events(*b).at(0).kind == Kind::not_moderator));
    command(4212, Verb::set_owner, {0, 0, "guildies"}, "Maria");
    BOOST_TEST((events(*b).at(0).kind == Kind::not_owner));

    // The owner leaves: another has it before that is told.
    command(4211, Verb::leave, {0, 0, "Guildies"});
    to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u); // who left hears nothing more of it
    BOOST_TEST((to_a[0].kind == Kind::you_left));
    to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 5u);
    auto const change = [&](std::size_t i, Guid who, int before, int after) {
        BOOST_TEST((to_b[i].kind == Kind::mode_change));
        BOOST_TEST(to_b[i].player.guid == who);
        BOOST_TEST(to_b[i].old_flags == before);
        BOOST_TEST(to_b[i].player.flags == after);
    };
    constexpr int rules = msg::channel_flag::moderator;
    constexpr int owns = msg::channel_flag::owner | msg::channel_flag::moderator;
    change(0, 4212, 0, rules);
    change(1, 4211, owns, rules);
    change(2, 4212, rules, owns);
    BOOST_TEST((to_b[3].kind == Kind::owner_changed));
    BOOST_TEST((to_b[4].kind == Kind::left));
    BOOST_TEST(to_b[4].player.guid == 4211u);

    command(4212, Verb::owner, {0, 0, "guildies"});
    to_b = events(*b);
    BOOST_TEST((to_b.at(0).kind == Kind::channel_owner));
    BOOST_TEST(to_b.at(0).name == "Bob");

    // A member that asks to join again (its client lost the slot: a relog, a map that fell) is told it is in, with
    // the count, and nothing else happens: nobody told it joined, no password asked, still the owner.
    join(4211, "Guildies", "secret");
    events(*a);
    events(*b);
    join(4212, "GUILDIES");
    to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u);
    BOOST_TEST((to_b[0].kind == Kind::you_joined));
    BOOST_TEST(to_b[0].channel.name == "Guildies");
    BOOST_TEST(to_b[0].count == 2u);
    BOOST_TEST(events(*a).empty());
}

// The smallest number, not who was there first; a moderator before the others. Who had it is a member like any when it comes back.
BOOST_FIXTURE_TEST_CASE(who_has_a_channel_next, Fixture)
{
    enter(map_2, player(4213, 14, "Cid", {relay_b, 14}));
    enter(map_2, player(4210, 11, "Ada", {relay_b, 11}));
    for (Guid const guid : {4213u, 4212u, 4211u, 4210u})
        join(guid, "Raid");
    leave(map_2, 4213, 1); // its client is gone
    BOOST_TEST(rights(4210, "raid") == (msg::channel_flag::owner | msg::channel_flag::moderator));
    command(4210, Verb::moderator, {0, 0, "raid"}, "Bob");
    clear();
    command(4210, Verb::leave, {0, 0, "raid"});
    BOOST_TEST(events(*a).size() == 4u); // Bob rules it already: two changes, the owner, the leave
    BOOST_TEST(rights(4212, "raid") == (msg::channel_flag::owner | msg::channel_flag::moderator));
    BOOST_TEST(rights(4211, "raid") == 0);
    join(4210, "Raid");
    BOOST_TEST(rights(4210, "raid") == 0);
    clear();
    command(4210, Verb::leave, {0, 0, "raid"});
    BOOST_REQUIRE(events(*a).size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(names_a_custom_channel_may_not_take, Fixture)
{
    for (auto const* name : {"", "two words", "General", "GÉNÉRAL", "worlddefense", "abcdefghijklmnopqrstuvwxyz123456",
                             "tab\there", "4", "4you"})
        join(4211, name);
    auto const to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 9u);
    for (auto const& event : to_a)
        BOOST_TEST((event.kind == Kind::invalid_name));
    join(4211, "abcdefghijklmnopqrstuvwxyz12345"); // 31 characters
    join(4211, "Ünïcødé");
    BOOST_TEST((events(*a).at(0).kind == Kind::you_joined));
}

BOOST_FIXTURE_TEST_CASE(moderators_mutes_kicks_and_bans, Fixture)
{
    enter(map_2, player(4213, 14, "Cid", {relay_b, 14}));
    join(4211, "Raid");
    join(4212, "Raid");
    join(4213, "Raid");
    clear();
    command(4211, Verb::moderator, {0, 0, "raid"}, "bob");
    auto to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u); // one copy for Bob and Cid
    BOOST_TEST(to_b[0].to.size() == 2u);
    BOOST_TEST((to_b[0].kind == Kind::mode_change));
    BOOST_TEST(to_b[0].player.flags == msg::channel_flag::moderator);

    command(4212, Verb::mute, {0, 0, "raid"}, "cid");
    events(*a);
    events(*b);
    say(4213, {0, 0, "raid"}, "can I?");
    to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u);
    BOOST_TEST((to_b[0].kind == Kind::muted));
    BOOST_TEST(sessions_of(to_b[0]) == std::vector<std::uint64_t>{14});
    command(4212, Verb::kick, {0, 0, "raid"}, "maria"); // the owner: only the owner may
    BOOST_TEST((events(*b).at(0).kind == Kind::not_owner));

    command(4212, Verb::ban, {0, 0, "raid"}, "Cid");
    to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 2u);
    BOOST_TEST((to_b[0].kind == Kind::player_banned));
    BOOST_TEST(to_b[0].player.guid == 4213u);
    BOOST_TEST(to_b[0].other.guid == 4212u);
    BOOST_TEST((to_b[1].kind == Kind::you_left)); // the slot of the banned is freed
    BOOST_TEST(sessions_of(to_b[1]) == std::vector<std::uint64_t>{14});
    BOOST_TEST(channels->members(1, 0, 0, "raid") == (std::vector<Guid>{4211, 4212}));
    join(4213, "raid");
    BOOST_TEST((events(*b).at(0).kind == Kind::banned));
    command(4211, Verb::unban, {0, 0, "raid"}, "CID");
    events(*a);
    events(*b);
    join(4213, "raid");
    to_b = events(*b);
    BOOST_TEST((to_b.at(0).kind == Kind::joined)); // to Bob
    BOOST_TEST((to_b.back().kind == Kind::you_joined));
    BOOST_TEST(sessions_of(to_b.back()) == std::vector<std::uint64_t>{14});

    clear();
    command(4211, Verb::moderate, {0, 0, "raid"});
    BOOST_TEST((events(*a).at(0).kind == Kind::moderation_on));
    events(*b);
    say(4213, {0, 0, "raid"}, "hello?");
    BOOST_TEST((events(*b).at(0).kind == Kind::not_moderator));
    say(4212, {0, 0, "raid"}, "moderators speak");
    BOOST_TEST(chats(*a).size() == 1u);

    command(4211, Verb::invite, {0, 0, "raid"}, "nobody");
    BOOST_TEST((events(*a).at(0).kind == Kind::player_not_found));
    command(4211, Verb::set_owner, {0, 0, "raid"}, "Bob");
    auto const to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 3u);
    // The old owner's change names the old owner, then the new owner's, then the notice.
    BOOST_TEST(to_a[0].player.guid == 4211u);
    BOOST_TEST(to_a[0].old_flags == (msg::channel_flag::owner | msg::channel_flag::moderator));
    BOOST_TEST(to_a[0].player.flags == msg::channel_flag::moderator);
    BOOST_TEST(to_a[1].player.guid == 4212u);
    BOOST_TEST((to_a[2].kind == Kind::owner_changed));
}

BOOST_FIXTURE_TEST_CASE(game_masters_join_unseen, Fixture)
{
    enter(map_2, player(4213, 14, "Gm", {relay_b, 14}));
    set_account(14, 3);
    join(4211, "Open");
    clear();
    join(4213, "Open"); // a password would not stop it either
    BOOST_TEST(events(*a).empty()); // no "joined" notice
    command(4211, Verb::list, {0, 0, "open"});
    auto const list = events(*a).at(0);
    BOOST_TEST(list.count == 1u);
    BOOST_TEST(list.members.size() == 1u);
    command(4213, Verb::list, {0, 0, "open"});
    BOOST_TEST(events(*b).back().members.size() == 2u);

    // Muted by its name in lower case, a game master is silent too; it may unmute itself.
    command(4211, Verb::mute, {0, 0, "open"}, "gm");
    auto const change = events(*a).at(0);
    BOOST_TEST((change.kind == Kind::mode_change));
    BOOST_TEST(change.player.guid == 4213u);
    BOOST_TEST(change.old_flags == 0u);
    BOOST_TEST(change.player.flags == msg::channel_flag::muted);
    events(*b);
    say(4213, {0, 0, "open"}, "still here?");
    auto const refused = events(*b);
    BOOST_REQUIRE(refused.size() == 1u);
    BOOST_TEST((refused[0].kind == Kind::muted));
    BOOST_TEST(chats(*a).empty());
    command(4213, Verb::unmute, {0, 0, "open"}, "Gm");
    events(*a);
    say(4213, {0, 0, "open"}, "back");
    BOOST_TEST(chats(*a).size() == 1u);
}

// Nobody bans a game master, a game master neither (`not_moderator`, nothing
// changes); a kick stays allowed. Banned when it was a player, a game master enters past that ban: by a join, or by
// moving into the zone of the game's channel.
BOOST_FIXTURE_TEST_CASE(a_game_master_is_never_banned_and_enters_past_an_old_ban, Fixture)
{
    enter(map_2, player(4213, 14, "Gm", {relay_b, 14}));
    set_account(14, 3);
    join(4211, "Raid");
    join(4213, "Raid");
    clear();
    command(4211, Verb::ban, {0, 0, "raid"}, "gm"); // by the owner
    auto const refused = events(*a);
    BOOST_REQUIRE(refused.size() == 1u);
    BOOST_TEST((refused[0].kind == Kind::not_moderator));
    BOOST_TEST(events(*b).empty()); // the game master is told nothing, nor anyone else
    BOOST_TEST(channels->members(1, 0, 0, "raid") == (std::vector<Guid>{4211, 4213}));
    set_account(13, 3); // by another game master
    join(4212, "Raid");
    clear();
    command(4212, Verb::ban, {0, 0, "raid"}, "Gm");
    auto const refused_b = events(*b);
    BOOST_REQUIRE(refused_b.size() == 1u);
    BOOST_TEST((refused_b[0].kind == Kind::not_moderator));
    BOOST_TEST(sessions_of(refused_b[0]) == std::vector<std::uint64_t>{12});
    BOOST_TEST(events(*a).empty());
    BOOST_TEST(channels->members(1, 0, 0, "raid") == (std::vector<Guid>{4211, 4212, 4213}));
    command(4211, Verb::kick, {0, 0, "raid"}, "gm"); // kicked, it may be
    BOOST_TEST((events(*a).at(0).kind == Kind::player_kicked));
    BOOST_TEST(channels->members(1, 0, 0, "raid") == (std::vector<Guid>{4211, 4212}));

    // Cid, a player, banned from General by the game master; a game master later, it enters.
    enter(map_1, player(4214, 15, "Cid", {relay_a, 15}));
    join(4213, general);
    join(4214, general);
    command(4213, Verb::ban, {general, 0, {}}, "cid");
    BOOST_TEST(channels->members(1, general, field) == std::vector<Guid>{4213});
    move(4214, field_2);
    join(4214, general); // General of another zone: its seat
    set_account(15, 3);
    clear();
    move(4214, field); // moved into the zone of the ban
    auto const moved = events(*a);
    BOOST_REQUIRE(moved.size() == 1u);
    BOOST_TEST((moved[0].kind == Kind::you_joined));
    BOOST_TEST(moved[0].channel.zone == field);
    BOOST_TEST(channels->members(1, general, field) == (std::vector<Guid>{4213, 4214}));
    command(4214, Verb::leave, {general, 0, {}});
    clear();
    command(4213, Verb::invite, {general, 0, {}}, "cid"); // invited, not player_invite_banned
    BOOST_TEST((events(*b).at(0).kind == Kind::player_invited));
    clear();
    join(4214, general); // joined again
    auto const joined = events(*a);
    BOOST_REQUIRE(joined.size() == 1u);
    BOOST_TEST((joined[0].kind == Kind::you_joined));
    BOOST_TEST(channels->members(1, general, field) == (std::vector<Guid>{4213, 4214}));
}

BOOST_FIXTURE_TEST_CASE(going_offline_leaves_every_channel, Fixture)
{
    join(4211, general);
    join(4211, "Mine");
    join(4212, "Mine");
    clear();
    leave(map_1, 4211, 1);
    BOOST_TEST(channels->members(1, general, field).empty());
    BOOST_TEST(channels->members(1, 0, 0, "mine") == std::vector<Guid>{4212});
    auto const to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 5u); // the ownership passed, then left
    BOOST_TEST((to_b[3].kind == Kind::owner_changed));
    BOOST_TEST((to_b[4].kind == Kind::left));
}

BOOST_FIXTURE_TEST_CASE(a_restart_keeps_everybody_in_silence, Fixture)
{
    begin(); // everything is lost; the maps tell of the players, then the relays bring them back
    enter(map_1, player(4211, 12, "Maria", {relay_a, 77}), field);
    enter(map_2, player(4212, 13, "Bob", {relay_b, 12}), field_2);
    enter(map_2, player(4213, 14, "Cid", {relay_b, 14}));
    clear();
    resume(4212, "Mine", "old", msg::channel_flag::moderator | msg::channel_flag::muted); // the first is not its owner
    resume(4213, "Mine", "older", 0);
    resume(4211, "Mine", "pw", msg::channel_flag::owner | msg::channel_flag::moderator);
    BOOST_TEST(a->sent.empty());
    BOOST_TEST(b->sent.empty());
    BOOST_TEST(channels->members(1, 0, 0, "mine") == (std::vector<Guid>{4211, 4212, 4213}));
    BOOST_TEST(rights(4211, "mine") == (msg::channel_flag::owner | msg::channel_flag::moderator));
    BOOST_TEST(rights(4212, "mine") == (msg::channel_flag::moderator | msg::channel_flag::muted));
    BOOST_TEST(rights(4213, "mine") == 0);
    clear();
    // The password of who rules it, not of who came back first.
    enter(map_2, player(4214, 15, "Dan", {relay_b, 15}));
    join(4214, "mine", "old");
    BOOST_TEST((events(*b).at(0).kind == Kind::wrong_password));
    join(4214, "mine", "pw");
    BOOST_TEST((events(*b).back().kind == Kind::you_joined));
    // Its owner is back: nobody else gets it.
    clear();
    realm->tick(now + 6s);
    BOOST_TEST(events(*a).empty());
    // Told twice, once is enough.
    resume(4211, "Mine", "pw", msg::channel_flag::owner);
    BOOST_TEST(channels->counters().resumed == 3u);
}

BOOST_FIXTURE_TEST_CASE(a_channel_whose_owner_did_not_come_back_gets_another, Fixture)
{
    begin();
    enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
    enter(map_2, player(4212, 13, "Bob", {relay_b, 12}));
    resume(4212, "Mine", "", 0);
    join(4211, "Mine"); // one who comes meanwhile does not take it
    BOOST_TEST(rights(4211, "mine") == 0);
    clear();
    realm->tick(now + 4s);
    BOOST_TEST(events(*b).empty());
    realm->tick(now + 6s);
    auto const told = events(*b);
    BOOST_REQUIRE(told.size() == 2u);
    BOOST_TEST((told[1].kind == Kind::owner_changed));
    BOOST_TEST(told[1].player.guid == 4212u); // there first
}

// We were there all along: kicked while the relay was away, it does not come back in by saying that it was in.
BOOST_FIXTURE_TEST_CASE(a_later_link_of_the_relay_brings_nobody_in, Fixture)
{
    channels->set_resuming(false);
    join(4211, "Mine", "pw");
    clear();
    resume(4211, "Mine", "pw", msg::channel_flag::owner);
    BOOST_TEST(events(*a).empty());
    resume(4212, "Mine", "pw", msg::channel_flag::owner);
    auto const told = events(*b);
    BOOST_REQUIRE(told.size() == 1u);
    BOOST_TEST((told[0].kind == Kind::you_left));
    BOOST_TEST(!told[0].suspended);
    BOOST_TEST(channels->members(1, 0, 0, "mine") == std::vector<Guid>{4211});
}

BOOST_FIXTURE_TEST_CASE(a_resume_waits_longer_than_a_message_and_says_nothing, Fixture)
{
    begin();
    chat->on_channel(relay_a, msg::ChannelCommand{77, 12, 4211, Verb::resume, {0, 0, "Mine"}, {}, "", msg::channel_flag::owner}, now);
    chat->on_chat(relay_a, msg::ChatSend{77, 12, 4211, msg::ChatType::channel, 0, 0, "Mine", "anyone?"}, now);
    chat->tick(now + 3s); // the message is answered, though it was behind the other
    BOOST_TEST(chat->waiting() == 1u);
    BOOST_TEST(a->all<msg::SystemEvent>().size() == 1u);
    enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
    BOOST_TEST(channels->members(1, 0, 0, "mine") == std::vector<Guid>{4211});
    clear();
    chat->on_channel(relay_a, msg::ChannelCommand{78, 13, 4299, Verb::resume, {0, 0, "Mine"}, {}, "", 0}, now);
    chat->tick(now + 31s);
    BOOST_TEST(chat->waiting() == 0u);
    BOOST_TEST(a->sent.empty());
}

// The map gives the data of the client after its players joined: nothing is lost, and each is where it stands.
BOOST_FIXTURE_TEST_CASE(game_data_that_come_late, Fixture)
{
    begin(false);
    enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
    join(4211, general);
    BOOST_TEST((events(*a).at(0).kind == Kind::not_in_area)); // its relay asks again
    BOOST_TEST(channels->counters().no_data == 1u);
    give_data();
    join(4211, general);
    BOOST_TEST((events(*a).at(0).kind == Kind::you_joined));
    give_data(); // read again: nothing new
    BOOST_TEST(events(*a).empty());
}

// 1.12.1's client leaves and joins by itself, and says where it is: the map may tell it later.
BOOST_FIXTURE_TEST_CASE(the_client_of_1_12_1_moves_by_itself, Fixture)
{
    realm->rules.expansion = link::Expansion::classic;
    command(4211, Verb::join, {general, field_2, {}});
    BOOST_TEST(events(*a).at(0).channel.zone == field_2);
    move(4211, field_2);
    move(4211, capital_a);
    BOOST_TEST(events(*a).empty());
    BOOST_TEST(channels->members(1, general, field_2) == std::vector<Guid>{4211});
    command(4211, Verb::leave, {general, 0, {}});
    command(4211, Verb::join, {general, capital_a, {}});
    command(4211, Verb::join, {trade, city, {}}); // "Trade - City"
    auto const told = events(*a);
    BOOST_REQUIRE(told.size() == 3u);
    BOOST_TEST(told[1].channel.zone == capital_a);
    BOOST_TEST((told[2].kind == Kind::you_joined));
    BOOST_TEST(told[2].channel.zone == city);
    // The others' is where its map says it is, whatever it claims.
    realm->rules.expansion = link::Expansion::tbc;
    command(4212, Verb::join, {general, capital_a, {}});
    BOOST_TEST(events(*b).at(0).channel.zone == field);
}

// A custom channel named like a channel of the game, made before the game data came: its member asking to join again
// is told it is in (its client frees the slot only so); a newcomer may not take the name.
BOOST_FIXTURE_TEST_CASE(a_channel_named_like_a_game_one_before_the_data_keeps_its_members, Fixture)
{
    begin(false);
    enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
    enter(map_2, player(4212, 13, "Bob", {relay_b, 12}));
    join(4211, "Trade");
    BOOST_TEST((events(*a).at(0).kind == Kind::you_joined));
    give_data();
    join(4211, "trade");
    auto const again = events(*a);
    BOOST_REQUIRE(again.size() == 1u);
    BOOST_TEST((again[0].kind == Kind::you_joined));
    BOOST_TEST(again[0].count == 1u);
    join(4212, "Trade");
    BOOST_TEST((events(*b).at(0).kind == Kind::invalid_name));
    BOOST_TEST(channels->members(1, 0, 0, "trade") == std::vector<Guid>{4211});
}

BOOST_FIXTURE_TEST_CASE(a_custom_channel_goes_with_its_last_member, Fixture)
{
    join(4211, "Mine", "pw");
    join(4212, "Mine", "pw");
    command(4211, Verb::moderator, {0, 0, "mine"}, "Bob");
    command(4211, Verb::ban, {0, 0, "mine"}, "Bob");
    // Maria, the last member, leaves: the channel goes with its password, moderators and bans.
    command(4211, Verb::leave, {0, 0, "mine"});
    BOOST_TEST(channels->channel_count() == 0u);
    BOOST_TEST(channels->counters().removed == 1u);
    // The same name again is a new channel: no password, no ban, its first member the owner.
    clear();
    join(4212, "Mine", "other");
    auto const to_b = events(*b);
    BOOST_REQUIRE(to_b.size() == 1u);
    BOOST_TEST((to_b[0].kind == Kind::you_joined));
    BOOST_TEST(to_b[0].player.flags == (msg::channel_flag::owner | msg::channel_flag::moderator)); // its relay is told so
    // Going offline as its last member does the same.
    leave(map_2, 4212, 1);
    BOOST_TEST(channels->channel_count() == 0u);
    BOOST_TEST(channels->counters().removed == 2u);
}

BOOST_FIXTURE_TEST_CASE(commands_wait_for_their_player_like_messages, Fixture)
{
    // The client joins its channels right after it enters the world, sometimes before its map's PlayerEntered.
    chat->on_channel(relay_a, msg::ChannelCommand{78, 16, 4215, Verb::join, {general, 0, {}}, {}, {}, 0}, now);
    BOOST_TEST(a->sent.empty());
    enter(map_1, player(4215, 16, "Late", {relay_a, 78}));
    auto const to_a = events(*a);
    BOOST_REQUIRE(to_a.size() == 1u);
    BOOST_TEST((to_a[0].kind == Kind::you_joined));
}

BOOST_AUTO_TEST_SUITE_END()
