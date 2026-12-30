// SPDX-License-Identifier: MIT
// The queue of the dungeon finder alone: who can play what, and the party that is made of those who wait, against a model that tries them all.
#include "social/lfg/Queue.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <random>

using namespace cm::social;
using namespace std::chrono_literals;
namespace role = cm::social::dungeon_role;
using cm::gamedata::DungeonSet;

namespace
{

constexpr std::uint8_t T = role::tank;
constexpr std::uint8_t H = role::healer;
constexpr std::uint8_t D = role::damage;
constexpr std::uint8_t L = role::leader;
constexpr Clock::time_point start{1h};

// One player, or a group: its members are its number times 10, and what follows.
QueueEntry entry(EntryId id, std::vector<std::uint8_t> const& roles, DungeonSet dungeons = 1, std::chrono::seconds came = 0s)
{
    QueueEntry out;
    out.id = id;
    for (std::size_t i = 0; i < roles.size(); ++i)
        out.members.push_back({static_cast<Guid>(id * 10 + i), roles[i]});
    out.dungeons = dungeons;
    out.since = start + came;
    return out;
}

using Entries = std::vector<EntryId>;
auto const each = boost::test_tools::per_element();

// Whether these can be a party: told without the queue.
bool can_be(std::vector<QueueEntry const*> const& those, std::set<std::pair<EntryId, EntryId>> const& apart)
{
    std::vector<std::uint8_t> roles;
    DungeonSet dungeons;
    dungeons.set();
    int formed = 0;
    for (auto const* const one : those)
    {
        for (auto const& member : one->members)
            roles.push_back(member.roles);
        dungeons &= one->dungeons;
        formed += one->formed ? 1 : 0;
        for (auto const* const other : those)
            if (one->side != other->side || apart.contains({one->id, other->id}))
                return false;
    }
    if (roles.size() != 5 || dungeons.none() || formed > 1)
        return false;
    for (std::size_t tank = 0; tank < 5; ++tank)
        for (std::size_t healer = 0; healer < 5; ++healer)
        {
            bool good = tank != healer && (roles[tank] & T) != 0 && (roles[healer] & H) != 0;
            for (std::size_t i = 0; i < 5; ++i)
                good = good && (i == tank || i == healer || (roles[i] & D) != 0);
            if (good)
                return true;
        }
    return false;
}

} // namespace

BOOST_AUTO_TEST_SUITE(dungeon_queue)

BOOST_AUTO_TEST_CASE(what_a_class_can_be)
{
    for (int id = 0; id < 256; ++id)
    {
        auto const roles = roles_of_class(static_cast<std::uint8_t>(id));
        bool const there = id >= 1 && id <= 11 && id != 10;
        BOOST_TEST((roles != 0) == there, id);
        BOOST_TEST(((roles & (L | D)) == (L | D)) == there, id);
    }
    auto const with = [](std::uint8_t bit) {
        std::vector<int> out;
        for (int id = 0; id < 12; ++id)
            if ((roles_of_class(static_cast<std::uint8_t>(id)) & bit) != 0)
                out.push_back(id);
        return out;
    };
    BOOST_TEST(with(T) == (std::vector{1, 2, 6, 11}), each); // warrior, paladin, death knight, druid
    BOOST_TEST(with(H) == (std::vector{2, 5, 7, 11}), each); // paladin, priest, shaman, druid
}

BOOST_AUTO_TEST_CASE(the_roles_are_shared_out)
{
    std::array<std::uint8_t, 5> out{};
    auto const shared = [&](std::vector<std::uint8_t> const& roles) {
        bool const good = share_out(roles, out);
        return good ? std::vector<std::uint8_t>(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(roles.size())) : std::vector<std::uint8_t>{};
    };
    using Roles = std::vector<std::uint8_t>;
    BOOST_TEST(shared({D, T | D, T | H, D, D}) == (Roles{D, T, H, D, D}), each);
    BOOST_TEST(shared({T | D}) == (Roles{T}), each); // the rarest
    BOOST_TEST(shared({T | H | D, T}) == (Roles{H, T}), each);
    BOOST_TEST(shared({T, T}).empty());
    BOOST_TEST(shared({H, H}).empty());
    BOOST_TEST(shared({D, D, D, D}).empty());
    BOOST_TEST(shared({L}).empty()); // who would lead does nothing yet
    BOOST_TEST(!share_out(Roles(6, T | H | D), out));
    BOOST_TEST((needs_of(Roles{}) == RoleNeeds{1, 1, 3}));
    BOOST_TEST((needs_of(Roles{T, D, D}) == RoleNeeds{0, 1, 1}));
}

BOOST_AUTO_TEST_CASE(a_party_is_made_of_the_oldest)
{
    DungeonQueue queue;
    queue.add(entry(1, {D}, 1, 1s));
    queue.add(entry(2, {D}, 1, 2s));
    queue.add(entry(3, {D}, 1, 3s));
    queue.add(entry(4, {D}, 1, 0s)); // before them all
    queue.add(entry(5, {H}, 1, 9s));
    BOOST_TEST(!queue.find_party());
    BOOST_TEST((queue.needs().at(1) == RoleNeeds{1, 0, 0}));
    queue.add(entry(6, {T, D}, 1, 8s)); // only two of the others are needed
    auto const party = queue.find_party();
    BOOST_TEST_REQUIRE(party.has_value());
    BOOST_TEST(party->entries == (Entries{4, 1, 6, 5}), each);
    std::vector<std::uint8_t> roles;
    std::vector<Guid> players;
    for (auto const& one : party->players)
    {
        roles.push_back(one.role);
        players.push_back(one.guid);
    }
    BOOST_TEST(roles == (std::vector<std::uint8_t>{T, H, D, D, D}), each);
    BOOST_TEST(players == (std::vector<Guid>{60, 50, 40, 10, 61}), each);
    BOOST_TEST(party->leader == 60U); // of the group
    BOOST_TEST(queue.size() == 6U);

    BOOST_TEST_REQUIRE(queue.take(6).has_value());
    BOOST_TEST(!queue.take(6).has_value());
    BOOST_TEST(!queue.find_party());
}

BOOST_AUTO_TEST_CASE(who_leads)
{
    DungeonQueue queue;
    queue.add(entry(1, {T}, 1, 1s));
    queue.add(entry(2, {H}, 1, 2s));
    queue.add(entry(3, {D}, 1, 3s));
    queue.add(entry(4, {D}, 1, 4s));
    queue.add(entry(5, {D}, 1, 5s));
    BOOST_TEST(queue.find_party()->leader == 10U); // nobody would: the oldest
    queue.add(entry(4, {std::uint8_t{D | L}}, 1, 4s));
    queue.add(entry(5, {std::uint8_t{D | L}}, 1, 5s));
    BOOST_TEST(queue.find_party()->leader == 40U);
    queue.take(5);
    queue.take(4);
    auto made_before = entry(6, {D, D}, 1, 6s);
    made_before.formed = true;
    queue.add(made_before);
    BOOST_TEST(queue.find_party()->leader == 60U);
}

BOOST_AUTO_TEST_CASE(those_who_cannot_be_together)
{
    auto const five = [](auto change, std::vector<EntryId> const& apart = {}) {
        DungeonQueue queue;
        std::vector<QueueEntry> all{entry(1, {T}, 0b011), entry(2, {H}, 0b110), entry(3, {D}, 0b010), entry(4, {D}, 0b010), entry(5, {D}, 0b111)};
        change(all);
        for (auto const& one : all)
            queue.add(one, one.id == 5 ? apart : std::vector<EntryId>{});
        return queue.find_party();
    };
    auto const party = five([](auto&) {});
    BOOST_TEST_REQUIRE(party.has_value());
    BOOST_TEST(party->dungeons == DungeonSet{0b010});
    BOOST_TEST(!five([](auto& all) { all[4].dungeons = 0b101; }).has_value()); // each two have one, not the five
    BOOST_TEST(!five([](auto& all) { all[2].side = 1; }).has_value());
    BOOST_TEST(!five([](auto&) {}, {3}).has_value());
    BOOST_TEST(!five([](auto& all) { all[0].formed = all[1].formed = true; }).has_value());
    BOOST_TEST(five([](auto& all) { all[0].formed = true; }).has_value());
}

BOOST_AUTO_TEST_CASE(who_leaves_is_apart_from_nobody_any_more)
{
    DungeonQueue queue;
    queue.add(entry(1, {T}));
    queue.add(entry(2, {H}), {1});
    queue.add(entry(3, {D, D, D}));
    BOOST_TEST(!queue.find_party());
    auto const one = queue.take(1);
    queue.add(*one); // it is asked again when it comes back
    BOOST_TEST(queue.find_party().has_value());
}

// Any queue: the party found is that of the model, which tries every set of entries.
BOOST_AUTO_TEST_CASE(as_one_that_tries_everything)
{
    std::mt19937 random{20'261'230}; // the same every time
    auto const any = [&](std::uint32_t below) { return static_cast<std::uint32_t>(random() % below); };
    int found = 0;
    for (int round = 0; round < 4'000; ++round)
    {
        DungeonQueue queue;
        std::vector<QueueEntry> all;
        std::set<std::pair<EntryId, EntryId>> apart;
        auto const count = 1 + any(11);
        for (EntryId id = 1; id <= count; ++id)
        {
            std::vector<std::uint8_t> roles(any(3) == 0 ? 1 + any(5) : 1);
            for (auto& one : roles)
                one = static_cast<std::uint8_t>(any(4) == 0 ? (1 + any(7)) << 1U : 2U << any(3));
            auto one = entry(id, roles, 1 + any(7), std::chrono::seconds{any(6)});
            one.side = any(5) == 0 ? 1 : 0;
            one.formed = any(6) == 0;
            std::vector<EntryId> away;
            for (auto const& other : all)
                if (any(12) == 0)
                {
                    away.push_back(other.id);
                    apart.insert({id, other.id});
                    apart.insert({other.id, id});
                }
            queue.add(one, away);
            all.push_back(one);
        }
        std::ranges::sort(all, {}, [](QueueEntry const& one) { return std::pair{one.since, one.id}; });
        std::optional<std::vector<std::size_t>> best;
        for (std::uint32_t mask = 1; mask < (1U << all.size()); ++mask)
        {
            std::vector<std::size_t> which;
            std::vector<QueueEntry const*> those;
            for (std::size_t i = 0; i < all.size(); ++i)
                if ((mask >> i & 1U) != 0)
                {
                    which.push_back(i);
                    those.push_back(&all[i]);
                }
            if ((!best || which < *best) && can_be(those, apart))
                best = which;
        }
        auto const party = queue.find_party();
        BOOST_TEST_REQUIRE(party.has_value() == best.has_value(), "round " << round);
        if (!party)
            continue;
        ++found;
        Entries expected;
        for (auto const i : *best)
            expected.push_back(all[i].id);
        BOOST_TEST_REQUIRE(party->entries == expected, "round " << round);
        std::vector<int> roles;
        for (auto const& one : party->players)
        {
            roles.push_back(one.role);
            auto const& its = *queue.find(one.entry);
            auto const member = std::ranges::find(its.members, one.guid, &QueueMember::guid);
            BOOST_TEST_REQUIRE((member != its.members.end() && (member->roles & one.role) != 0), "round " << round);
        }
        BOOST_TEST_REQUIRE(roles == (std::vector<int>{T, H, D, D, D}));
    }
    BOOST_TEST(found > 500);
}

// Thousands who deal damage, and nobody to tank: seen at once. Then one comes, whose dungeon is that of the youngest only.
BOOST_AUTO_TEST_CASE(a_long_queue_costs_little)
{
    DungeonQueue queue;
    for (EntryId id = 1; id <= 5'000; ++id)
        queue.add(entry(id, {D}, DungeonSet{1ULL << (id % 16)}, std::chrono::seconds{id}));
    queue.add(entry(6'000, {H}, DungeonSet{0x2FFFF}, 0s));
    auto const before = Clock::now();
    BOOST_TEST(!queue.find_party());
    queue.add(entry(6'001, {T}, DungeonSet{0x20008}, 9'000s));
    auto const party = queue.find_party();
    BOOST_TEST_REQUIRE(party.has_value());
    BOOST_TEST(party->entries == (Entries{6'000, 3, 19, 35, 6'001}), each);
    BOOST_TEST(queue.needs().size() == 5'002U);
    auto const took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - before);
    BOOST_TEST_MESSAGE("5 002 entries, searched twice, their needs once: " << took.count() << " ms");
    BOOST_TEST(took.count() < 2'000);
}

BOOST_AUTO_TEST_CASE(how_long_the_last_ones_waited)
{
    WaitTimes times;
    auto const nothing = times.of(261, T);
    BOOST_TEST((!nothing.mine && !nothing.average && !nothing.tank && !nothing.healer && !nothing.damage));
    times.add(261, T, 10);
    times.add(261, T, 20);
    times.add(261, D, 90);
    times.add(258, H, 7);
    auto const known = times.of(261, T | D);
    BOOST_TEST(known.tank.value() == 15U);
    BOOST_TEST(!known.healer);
    BOOST_TEST(known.damage.value() == 90U);
    BOOST_TEST(known.average.value() == 40U);
    BOOST_TEST(known.mine.value() == 15U);
    BOOST_TEST(!times.of(261, H | D).mine);
    BOOST_TEST(times.of(261, D).mine.value() == 90U);
    for (std::uint32_t i = 0; i < 20; ++i) // the last ones only
        times.add(261, T, 100);
    BOOST_TEST(times.of(261, T).mine.value() == 100U);
}

BOOST_AUTO_TEST_SUITE_END()
