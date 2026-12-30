// SPDX-License-Identifier: MIT
// What the factions think of a player, what it chooses about them, and that its client and the world always make the same of it.
#include "SheetPlay.h"

#include "map/world/Reputation.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t neutral = 369;
constexpr std::uint32_t header = 169;
constexpr std::uint32_t allied = 72; // peace is forced
constexpr std::uint32_t pirates = 87; // -6500
constexpr std::uint32_t unmet = 589;
constexpr std::uint32_t hidden = 70;
constexpr std::uint32_t bears = 576;  // -3500, at war
constexpr std::uint32_t rivals = 934; // -3500, peace is forced

std::uint32_t index_of(std::uint32_t id)
{
    for (auto const& one : some_factions())
        if (one.id == id)
            return static_cast<std::uint32_t>(one.index);
    return id;
}

// The list of a client, by its own rules: it is told of a difference, and changes its flags by itself.
struct List
{
    struct One
    {
        int flags = 0;
        std::int32_t change = 0;
        friend bool operator==(One const&, One const&) = default;
    };
    std::map<std::uint32_t, One> all;

    static int rank(std::int64_t total)
    {
        int out = 0;
        for (auto const next : {-6000, -3000, 0, 3000, 9000, 21000, 42000})
            out += total >= next ? 1 : 0;
        return out;
    }
    static std::int64_t base(std::uint32_t index)
    {
        for (auto const& one : some_factions())
            if (one.index == static_cast<std::int32_t>(index))
                return one.bases[0];
        return 0;
    }
    void first(Bytes const& body)
    {
        bytes::Reader r{body};
        auto const count = r.u32();
        BOOST_TEST(count == (client::since(Expansion::tbc) ? 128U : 64U));
        all.clear();
        for (std::uint32_t i = 0; i < count; ++i)
        {
            int const flags = r.u8();
            all[i] = {flags, r.i32()};
        }
        BOOST_TEST(r.at_end());
    }
    void changed(Bytes const& body)
    {
        bytes::Reader r{body};
        if (client::since(Expansion::tbc))
            r.f32();
        if (client::since(Expansion::wotlk))
            r.u8();
        for (auto n = r.u32(); n > 0; --n)
        {
            auto const index = r.u32();
            auto& its = all.at(index);
            auto const before = rank(base(index) + its.change);
            its.change = r.i32();
            auto const now = rank(base(index) + its.change);
            if ((its.flags & 5) == 0)
                its.flags |= 1;
            if (now < 2)
                its.flags |= 2;
            else if (now > before)
                its.flags &= ~2;
        }
        BOOST_TEST(r.at_end());
    }
    void hear(std::vector<Sent> const& sent)
    {
        for (auto const& one : sent)
            if (one.opcode == Opcode::SMSG_INITIALIZE_FACTIONS)
                first(one.body);
            else if (one.opcode == Opcode::SMSG_SET_FACTION_STANDING)
                changed(one.body);
            else if (one.opcode == Opcode::SMSG_SET_FACTION_ATWAR)
            {
                bytes::Reader r{one.body};
                auto& its = all.at(r.u32());
                its.flags = (its.flags & ~2) | (r.u8() & 2);
            }
    }
};

struct Reputations : Sheet
{
    explicit Reputations(Expansion e, Character who = character(), With with = With::everything) : Sheet(e, std::move(who), with) { list.hear(sent); }
    List list; // its client's

    void ask_and_hear(Opcode opcode, Bytes const& body)
    {
        ask_of_it(opcode, body);
        list.hear(sent);
    }
    // As its client does: its own list first.
    void war(std::uint32_t id, bool on)
    {
        auto& its = list.all[index_of(id)];
        if (!on || (its.flags & 0x10) == 0)
            its.flags = on ? its.flags | 2 : its.flags & ~2;
        ask_and_hear(Opcode::CMSG_SET_FACTION_ATWAR, client::write_faction_choice({index_of(id), on}));
    }
    void inactive(std::uint32_t id, bool on)
    {
        auto& its = list.all[index_of(id)];
        its.flags = on ? its.flags | 0x20 : its.flags & ~0x20;
        ask_and_hear(Opcode::CMSG_SET_FACTION_INACTIVE, client::write_faction_choice({index_of(id), on}));
    }
    void watch(std::uint32_t index) { ask_and_hear(Opcode::CMSG_SET_WATCHED_FACTION, word(index)); }
    void set(std::uint32_t id, std::int64_t total)
    {
        world::set_reputation(m(), e(), *tables->factions(expansion).find(id), total);
        tick();
        list.hear(sent);
    }
    [[nodiscard]] world::Standing with(std::uint32_t id) const { return world::standing_with(m(), e(), *tables->factions(expansion).find(id)); }
    [[nodiscard]] int flags(std::uint32_t id) const { return with(id).flags; }
    [[nodiscard]] std::uint32_t watched() const { return field(Field::PLAYER_FIELD_WATCHED_FACTION_INDEX); }
    // Its client, and what the next one is told, are of the same mind.
    void agrees()
    {
        auto const mine = list;
        again(state());
        list.hear(sent);
        BOOST_TEST((list.all == mine.all));
        for (auto const& one : some_factions())
            if (one.index >= 0)
                BOOST_TEST(list.all[static_cast<std::uint32_t>(one.index)].flags == flags(one.id), one.name);
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(reputation)

BOOST_AUTO_TEST_CASE(its_list_is_told_at_its_entry)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        BOOST_TEST_REQUIRE(p.heard(Opcode::SMSG_INITIALIZE_FACTIONS).size() == 1U);
        BOOST_TEST(p.heard(Opcode::SMSG_INITIALIZE_FACTIONS)[0].size() == (expansion == Expansion::classic ? 4U + 64 * 5 : 4U + 128 * 5));
        BOOST_TEST((p.list.all[19] == List::One{0x11, 0})); // the base is its client's to add
        BOOST_TEST((p.list.all[62] == List::One{0x52, 0})); // at war, though it is forbidden
        BOOST_TEST((p.list.all[37] == List::One{0x02, 0})); // hated, not listed: at war
        BOOST_TEST((p.list.all[43] == List::One{0, 0}));    // the beginning of nobody
        BOOST_TEST((p.list.all[2] == List::One{0, 0}));     // nobody's place
        BOOST_TEST(p.state().rows.character_reputation.empty()); // as it began: nothing to keep
        // On another map too, as it is by then.
        p.set(neutral, 4000);
        p.command(".go 1 2 3 1");
        p.tick();
        BOOST_REQUIRE(p.sent.empty() || p.heard(Opcode::SMSG_INITIALIZE_FACTIONS).empty());
        p.post(Opcode::MSG_MOVE_WORLDPORT_ACK, {});
        std::vector<Sent> const arrival = std::exchange(p.held, {});
        List there;
        there.hear(arrival);
        BOOST_TEST((there.all[1] == List::One{0x01, 3500}));
    });
}

BOOST_AUTO_TEST_CASE(each_choice_is_saved_and_there_at_the_next_entry)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        BOOST_TEST(p.watched() == client::no_watched_faction);
        p.war(neutral, true);
        p.inactive(neutral, true);
        p.war(header, true);
        p.inactive(allied, true);
        p.inactive(pirates, true);
        p.watch(index_of(neutral));
        BOOST_TEST(p.flags(neutral) == 0x23);
        BOOST_TEST(p.flags(header) == 0x0B);
        BOOST_TEST(p.flags(allied) == 0x31);
        BOOST_TEST(p.flags(pirates) == 0x23);
        BOOST_TEST(p.watched() == 1U);
        auto const kept = p.state();
        BOOST_TEST(kept.rows.character_reputation.size() == 4U);
        BOOST_TEST((kept.rows.character_sheet->watched_faction == std::optional<std::int32_t>{369})); // its number, not its place
        p.agrees();
        BOOST_TEST((p.state().rows == kept.rows));
        BOOST_TEST(p.flags(neutral) == 0x23);
        BOOST_TEST(p.watched() == 1U);
        // And back.
        p.war(neutral, false);
        p.inactive(neutral, false);
        p.watch(client::no_watched_faction);
        BOOST_TEST(p.flags(neutral) == 0x01);
        BOOST_TEST(p.watched() == client::no_watched_faction);
        BOOST_TEST(p.state().rows.character_reputation.size() == 3U); // as it began
        BOOST_TEST(!p.state().rows.character_sheet->watched_faction.has_value());
        p.agrees();
    });
}

BOOST_AUTO_TEST_CASE(peace_is_refused_at_a_hostile_standing_to_the_point)
{
    in_each_version([](Expansion expansion) {
        for (auto const& [standing, peace] : {std::pair{0, false}, std::pair{3499, false}, std::pair{3500, true}})
        {
            auto who = character();
            who.rows.character_reputation = {{.faction_id = pirates, .standing = standing, .flags = 0x03}}; // -6 500 + 3 499 = -3 001
            Reputations p{expansion, who};
            p.war(pirates, false);
            BOOST_TEST(p.flags(pirates) == (peace ? 0x01 : 0x03), "standing " << standing);
            // Its client made peace at once: it is told that there is none.
            BOOST_TEST(p.heard(Opcode::SMSG_SET_FACTION_ATWAR).size() == (peace ? 0U : 1U));
            p.agrees();
        }
    });
}

BOOST_AUTO_TEST_CASE(what_the_client_would_not_send_changes_nothing)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        p.war(allied, true); // peace forced
        BOOST_TEST(p.sent.empty());
        for (std::uint32_t const index : {index_of(unmet), index_of(hidden), 2U, 43U, 64U, 128U, 0xFFFFU, 0x10001U, 0xFFFFFFFFU})
            for (bool const on : {true, false})
            {
                p.ask_of_it(Opcode::CMSG_SET_FACTION_ATWAR, client::write_faction_choice({index, on}));
                BOOST_TEST(p.sent.empty());
                p.ask_of_it(Opcode::CMSG_SET_FACTION_INACTIVE, client::write_faction_choice({index, on}));
            }
        for (std::uint32_t const index : {2U, 128U, 0xFFFFU, 0x10001U, 0x80000000U, 0xFFFFFFFEU})
            p.watch(index);
        for (auto const opcode : {Opcode::CMSG_SET_FACTION_ATWAR, Opcode::CMSG_SET_FACTION_INACTIVE, Opcode::CMSG_SET_WATCHED_FACTION})
            for (auto const& body : {Bytes{}, Bytes{1, 0, 0}, Bytes{1, 0, 0, 0, 2}, Bytes(4000, 1)})
                p.ask_of_it(opcode, body);
        p.ask_of_it(Opcode::CMSG_SET_FACTION_ATWAR, {1, 0, 0, 0});
        BOOST_TEST(p.state().rows.character_reputation.empty());
        BOOST_TEST(p.watched() == client::no_watched_faction);
        BOOST_TEST(!p.state().rows.character_sheet->watched_faction.has_value());
    });
}

BOOST_AUTO_TEST_CASE(without_the_clients_data_nothing_changes_and_nothing_is_lost)
{
    in_each_version([](Expansion expansion) {
        auto who = character();
        who.rows.character_reputation = {{.faction_id = neutral, .standing = 700, .flags = 0x23}};
        who.rows.character_sheet->watched_faction = neutral;
        Reputations p{expansion, who, Sheet::With::no_client_data};
        BOOST_TEST(std::ranges::all_of(p.list.all, [](auto const& one) { return one.second == List::One{}; }));
        p.ask_of_it(Opcode::CMSG_SET_FACTION_ATWAR, client::write_faction_choice({1, false}));
        p.ask_of_it(Opcode::CMSG_SET_WATCHED_FACTION, word(1));
        p.command(".reputation 369 5");
        BOOST_TEST(p.lines().contains("cm extract"));
        BOOST_TEST((p.state().rows.character_reputation == who.rows.character_reputation));
        BOOST_TEST((p.state().rows.character_sheet->watched_faction == std::optional<std::int32_t>{neutral}));
        BOOST_TEST(world::faction_rank(p.m(), p.e(), neutral) == 3U); // by its row alone
    });
}

// A faction watched that this version's list lacks (a character from another): kept, not told.
BOOST_AUTO_TEST_CASE(a_watched_faction_its_version_lacks_is_kept)
{
    in_each_version([](Expansion expansion) {
        auto who = character();
        who.rows.character_sheet->watched_faction = 1106;
        who.rows.character_reputation = {{.faction_id = 1106, .standing = 9, .flags = 0x11}};
        Reputations p{expansion, who};
        BOOST_TEST(p.watched() == client::no_watched_faction);
        BOOST_TEST((p.state().rows == who.rows));
    });
}

BOOST_AUTO_TEST_CASE(a_flood_of_choices_is_one_row)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        for (int i = 0; i < 1001; ++i)
        {
            p.post(Opcode::CMSG_SET_FACTION_ATWAR, client::write_faction_choice({1, i % 2 == 0}));
            p.post(Opcode::CMSG_SET_FACTION_INACTIVE, client::write_faction_choice({1, i % 2 != 0}));
            p.post(Opcode::CMSG_SET_WATCHED_FACTION, word(i % 2 == 0 ? 1 : 19));
        }
        auto const rows = p.state().rows.character_reputation;
        BOOST_TEST_REQUIRE(rows.size() == 1U);
        BOOST_TEST(rows[0].flags == 0x03);
    });
}

// Kept without its war, by an older server or by hand: told with it, to the point. One this game does not know is kept as it is.
BOOST_AUTO_TEST_CASE(what_was_kept_is_put_right_for_its_client)
{
    in_each_version([](Expansion expansion) {
        auto who = character();
        who.rows.character_reputation = {{.faction_id = bears, .standing = 499, .flags = 0}, {.faction_id = pirates, .standing = 3500, .flags = 1},
            {.faction_id = rivals, .standing = -13'128, .flags = 0x51}, {.faction_id = neutral, .standing = 0, .flags = 0x03}, {.faction_id = 999'999, .standing = -42'000, .flags = 0}};
        Reputations p{expansion, who};
        BOOST_TEST((p.list.all[35] == List::One{0x02, 499})); // -3001
        BOOST_TEST((p.list.all[0] == List::One{0x01, 3500})); // -3000: peace made
        BOOST_TEST((p.list.all[62] == List::One{0x53, -13'128}));
        BOOST_TEST((p.list.all[1] == List::One{0x03, 0})); // its player's choice
        BOOST_TEST((p.state().rows.character_reputation == who.rows.character_reputation));
    });
}

// Below -3000 there is war, whoever forbids it. From there on, a rank more makes peace: at -3000 itself, not at 0; and out of a war its player declared.
BOOST_AUTO_TEST_CASE(war_and_peace_follow_the_reputation)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        p.set(bears, -3001);
        BOOST_TEST(p.flags(bears) == 0x03); // met: listed
        p.set(bears, -3000);
        BOOST_TEST(p.flags(bears) == 0x01);
        p.set(bears, -3001);
        BOOST_TEST(p.flags(bears) == 0x03);
        p.set(bears, -42'000);
        p.set(bears, -5000); // a rank more, and hostile still
        BOOST_TEST(p.flags(bears) == 0x03);

        p.set(rivals, 0);
        BOOST_TEST(p.flags(rivals) == 0x51);
        p.set(rivals, -3001);
        BOOST_TEST(p.flags(rivals) == 0x53);

        p.war(neutral, true);
        p.set(neutral, 2999); // more, of the same rank
        BOOST_TEST(p.flags(neutral) == 0x03);
        p.set(neutral, 3000);
        BOOST_TEST(p.flags(neutral) == 0x01);
        p.war(neutral, true);
        p.set(neutral, 0); // a rank less: its war stays
        BOOST_TEST(p.flags(neutral) == 0x03);

        p.set(hidden, 9000);
        BOOST_TEST(p.flags(hidden) == 0x05);
        p.set(unmet, 1);
        BOOST_TEST(p.flags(unmet) == 0x01);
        p.set(header, -3001);
        BOOST_TEST(p.flags(header) == 0x0B);
        p.agrees();
    });
}

BOOST_AUTO_TEST_CASE(it_goes_no_further_than_the_game)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        p.set(allied, 1'000'000'000'000);
        BOOST_TEST(p.with(allied).total() == 42'999);
        BOOST_TEST(p.list.all[19].change == 39'899);
        p.set(allied, -1'000'000'000'000);
        BOOST_TEST(p.with(allied).total() == -42'000);
        p.agrees();
        for (auto const& [total, rank] : {std::pair{-42'000, 0U}, std::pair{-6001, 0U}, std::pair{-6000, 1U}, std::pair{-3001, 1U}, std::pair{-3000, 2U}, std::pair{-1, 2U}, std::pair{0, 3U},
                 std::pair{2999, 3U}, std::pair{3000, 4U}, std::pair{9000, 5U}, std::pair{21'000, 6U}, std::pair{41'999, 6U}, std::pair{42'000, 7U}, std::pair{42'999, 7U}})
            BOOST_TEST(world::reputation_rank(total) == rank, total);
    });
}

// Whatever happens, its client's list is what the next entry tells.
BOOST_AUTO_TEST_CASE(a_client_and_the_world_never_part)
{
    in_each_version([](Expansion expansion) {
        std::mt19937 dice{20'261'230};
        auto const roll = [&](std::uint32_t n) { return static_cast<std::uint32_t>(dice() % n); };
        std::vector<gamedata::Faction> all;
        for (auto const& one : some_factions())
            if (one.index >= 0)
                all.push_back(one);
        Reputations p{expansion};
        for (int round = 0; round < 40; ++round)
        {
            for (int i = 0; i < 25; ++i)
            {
                auto const id = all[roll(static_cast<std::uint32_t>(all.size()))].id;
                auto const flags = p.list.all[index_of(id)].flags;
                bool const shown = (flags & 1) != 0 && (flags & 4) == 0;
                switch (roll(4))
                {
                case 0:
                    if (shown)
                        p.war(id, roll(2) == 0);
                    break;
                case 1:
                    if (shown)
                        p.inactive(id, roll(2) == 0);
                    break;
                default:
                    static constexpr std::array edges{-42'000, -6001, -6000, -3001, -3000, -1, 0, 2999, 3000, 9000, 42'999};
                    p.set(id, roll(2) == 0 ? edges.at(roll(static_cast<std::uint32_t>(edges.size()))) : static_cast<std::int32_t>(roll(85'000)) - 42'000);
                }
            }
            p.agrees();
        }
    });
}

// What an item asks is counted with what its race begins with.
BOOST_AUTO_TEST_CASE(an_item_asks_for_all_of_its_reputation)
{
    in_each_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 25, ring_exalted);
        Reputations p{expansion, who};
        p.set(allied, 41'999);
        BOOST_TEST(p.equip(own, 25) != 0);
        p.set(allied, 42'000);
        BOOST_TEST(p.state().rows.character_reputation[0].standing == 38'900);
        BOOST_TEST(p.equip(own, 25) == 0);
    });
}

BOOST_AUTO_TEST_CASE(a_game_master_reads_and_changes_it)
{
    in_each_version([](Expansion expansion) {
        Reputations p{expansion};
        auto const said = [&](std::string const& line) {
            p.command(line);
            return p.lines();
        };
        BOOST_TEST(said(".reputation storm") == "Stormwind (72): 3100, friendly.|");
        BOOST_TEST(said(".reputation 576") == "Timbermaw Hold (576): -3500, hostile, at war.|");
        BOOST_TEST(said(".reputation timbermaw hold   -2000") == "Timbermaw Hold (576): -2000, unfriendly.|");
        BOOST_TEST(said(".reputation 72 42000") == "Stormwind (72): 42000, exalted.|");
        BOOST_TEST(p.with(allied).total() == 42'000);
        BOOST_TEST(said(".reputation st 5").contains("Steamwheedle Cartel (169): 0, neutral.|")); // several: none is changed
        BOOST_TEST(said(".reputation").starts_with(".reputation number"));
        BOOST_TEST(said(".reputation nobody 5") == "There is no such faction.|");
        BOOST_TEST(said(".reputation 1 5") == "There is no such faction.|");
        BOOST_TEST(said(".reputation 99999999999999999999") == "There is no such faction.|");
    });
}

BOOST_AUTO_TEST_SUITE_END()
