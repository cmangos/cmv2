// SPDX-License-Identifier: MIT
// Every active spell of the classes of the real clients, asked for by who may cast it, with all it asks for at hand, when CM_REAL_CLIENT_DATA says where
// cm_extract wrote them: how many begin, and why the others are refused. CM_REAL_DETAILS: a line for each spell.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/spells/Targets.h"
#include "gamedata/ItemCards.h"
#include "map/world/ComboPoints.h"
#include "map/world/Recoveries.h"
#include "map/world/Situation.h"

#include <cm/paths/Paths.h>

#include <bit>
#include <cstdlib>
#include <map>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t stealth = 1784;
constexpr std::uint32_t of_a_class = 7; // the category of these skills
constexpr std::int32_t a_weapon = 900'000;
constexpr std::int32_t what_it_shoots = 900'001;
constexpr std::int32_t some_tools = 910'000;

struct Known
{
    gamedata::Spell const* spell = nullptr;
    std::uint8_t class_id = 0;
};

std::map<std::uint32_t, Known> active_spells(Magic const& magic)
{
    std::map<std::uint32_t, Known> out;
    auto const add = [&](std::uint32_t number, std::uint32_t classes) {
        auto const* const spell = magic.spells.client.find(number);
        if (classes != 0 && spell != nullptr && !spells::is_passive(*spell))
            out.try_emplace(number, Known{spell, static_cast<std::uint8_t>(std::countr_zero(classes) + 1)});
    };
    for (auto const& one : magic.spells.abilities.rows())
        if (auto const* const skill = magic.skills.lines.find(one.skill); skill != nullptr && skill->category == of_a_class)
            add(one.spell, one.classes);
    for (auto const& talent : magic.talents.talents.rows())
        if (auto const* const tab = magic.talents.trees.find(talent.tree))
            for (auto const spell : talent.spells)
                add(spell, tab->classes);
    return out;
}

// What it holds and carries, for this spell: the weapon, the tools and what is used up.
Character ready_for(gamedata::Spell const& spell, std::uint8_t class_id, std::uint8_t level, std::string& cards)
{
    auto who = Play::character(1, class_id, {spell.id, id::duel}, level);
    who.rows.character_sheet->outfit_given = true;
    auto const put = [&](std::uint8_t slot, std::int32_t entry, std::int32_t count = 1) {
        link::msg::gen::ItemRow row;
        row.item_id = 1000 + std::ssize(who.rows.item);
        row.slot = slot;
        row.entry = entry;
        row.stack_count = count;
        row.durability = 100;
        who.rows.item.push_back(row);
    };
    if (spell.equipped_item_class >= 0 && spell.equipped_item_subclass != 0)
    {
        auto const subclass = std::countr_zero(static_cast<std::uint32_t>(spell.equipped_item_subclass));
        cards += std::format("{}\tHeld\t\titem_class={} item_subclass={} inventory_type=13 max_durability=100 delay_ms=2000\n", a_weapon, spell.equipped_item_class, subclass);
        for (std::uint8_t const slot : std::array<std::uint8_t, 3>{15, 16, 17})
            put(slot, a_weapon);
    }
    if ((spell.attributes & spells::attribute::ranged_slot) != 0)
    {
        if (spell.equipped_item_class < 0) // any that shoots
        {
            cards += std::format("{}\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 max_durability=100 delay_ms=2000\n", a_weapon);
            put(17, a_weapon);
        }
        auto const guns_alone = spell.equipped_item_subclass == 1 << 3;
        cards += std::format("{}\tShot\t\titem_class=6 item_subclass={} inventory_type=24 stackable=1000\n", what_it_shoots, guns_alone ? 3 : 2);
        put(24, what_it_shoots, 100);
        who.rows.character_sheet->ammo_entry = what_it_shoots;
    }
    std::uint8_t slot = 25;
    for (std::size_t i = 0; i < spell.reagent.size(); ++i)
        if (spell.reagent.at(i) > 0)
        {
            cards += std::format("{}\tUsed up\t\titem_class=5 stackable=200\n", spell.reagent.at(i));
            put(slot++, spell.reagent.at(i), 100);
        }
    for (auto const tool : spell.totem)
        if (tool != 0)
        {
            cards += std::format("{}\tA tool\t\titem_class=7\n", tool);
            put(slot++, static_cast<std::int32_t>(tool));
        }
    for (auto const category : spell.required_totem_category)
        if (category != 0)
        {
            cards += std::format("{}\tA tool\t\titem_class=7 totem_category={}\n", some_tools + category, category);
            put(slot++, some_tools + category);
        }
    return who;
}

std::string_view reason(int number, Expansion version)
{
    for (auto const& one : spells::detail::cast_results)
        if (one.numbers.at(static_cast<std::size_t>(version)) == number)
            return one.name;
    return "?";
}

} // namespace

BOOST_AUTO_TEST_SUITE(casts_of_real_spells)

BOOST_DATA_TEST_CASE(all_those_of_the_classes, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    auto const* const magic = tables->magic(version);
    BOOST_TEST_REQUIRE(magic != nullptr, tables->why_not(version));
    auto const all = active_spells(*magic);
    std::uint8_t const level = version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80;
    std::map<std::string, int> answers;
    std::map<std::string, int> checks;
    std::string said; // before the log, that writes in it from a thread of its own
    Play play{version};
    play.shared_tables = tables;
    play.log.add_function({.pattern = "%v", .channels = {}, .call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    for (auto const& [number, known] : all)
    {
        auto const& spell = *known.spell;
        std::string cards;
        auto who = ready_for(spell, known.class_id, level, cards);
        tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
        play.told.clear();
        play.open();
        play.enter(std::move(who));
        play.enter(2, priest, {}, level, home_x + 11);
        play.enter(3, priest, {}, level, home_x + 5);
        for (Guid const one : {1U, 3U})
            play.world->set_group(one, 21, 0, one == 1); // some are for one's own group alone
        play.turn();
        play.say(2, Opcode::CMSG_COMPLETE_CINEMATIC); // it may move from then on
        play.turn();
        play.cast(1, id::duel, 2);
        play.turn();
        auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        play.wait(3100ms);
        BOOST_TEST_REQUIRE(world::are_fighting(play.map(1), play.entity(1), play.entity(2)));
        world::cooldowns_of(play.map(1), play.entity(1)).clear_all();
        auto& m = play.map(1);
        for (auto const power : {Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_POWER2, Field::UNIT_FIELD_POWER4, Field::UNIT_FIELD_POWER7})
            m.set(play.entity(1), power, 20'000, {});
        if ((spell.attributes & spells::attribute::stealthed) != 0)
            world::put_by_itself(m, play.entity(1), stealth);
        if (spell.shapeshift_mask[0] != 0)
            m.registry().get<world::Auras>(play.entity(1)).form = static_cast<std::uint8_t>(std::countr_zero(spell.shapeshift_mask[0]) + 1);
        // Near enough for what strikes, where what is shot is not too near.
        if (auto const* const range = magic->spells.ranges.find(spell.range_index); range != nullptr && range->most <= 5)
        {
            play.move(2, home_x + 3, 0, Opcode::MSG_MOVE_STOP);
            play.turn(2);
        }
        if (world::is_finishing(spell))
            world::win_combo_points(m, play.entity(1), play.entity(2), 5, spell);
        play.told.clear();
        said.clear();
        client::CastRequest request;
        request.spell = number;
        request.count = version == Expansion::classic ? std::uint8_t{0} : std::uint8_t{1};
        auto const needed = spells::target_needed(spell);
        if (needed.where == spells::Where::target)
        {
            request.targets.mask = client::target_flag::unit;
            request.targets.object = needed.side == spells::Side::enemy || needed.side == spells::Side::any ? 2 : 3;
        }
        else if ((spell.targets & client::target_flag::to_place) != 0)
        {
            request.targets.mask = client::target_flag::to_place;
            request.targets.to = {.x = home_x + 5, .y = home_y, .z = home_z};
        }
        // What the checks say of it, whether or not it is done here yet.
        auto const on = needed.where == spells::Where::target ? play.entity(static_cast<Guid>(request.targets.object)) : entt::entity{entt::null};
        world::Situation now{m, play.entity(1), spell, on, request.targets};
        now.request.now = world::time_of(play.now);
        now.request.cast_ms = spells::cast_time(magic->spells, spell, now.caster);

        auto const checked = to_string(spells::check(magic->spells, spell, now.caster, now.state, world::cooldowns_of(m, play.entity(1)), now.request).result);
        ++checks[std::string{checked}];
        play.say(1, Opcode::CMSG_CAST_SPELL, client::write_cast_spell(request));
        play.log.flush();
        auto const refused = play.refused(1);
        std::string answer{refused == -1 ? std::string_view{play.heard(1, Opcode::SMSG_SPELL_START).empty() ? "nothing" : "begun"} : reason(refused, version)};
        ++answers[answer];
        if (std::getenv("CM_REAL_DETAILS") != nullptr)
            BOOST_TEST_MESSAGE("  " << link::to_string(version) << "\t" << number << "\t" << spell.name << "\t" << answer << "\t" << checked << "\t"
                                    << (said.contains("is refused: ") ? said.substr(said.find("is refused: ") + 12) : ""));
    }
    std::string told = std::format("{}: {} active spells of the classes, asked for once each:", link::to_string(version), all.size());
    for (auto const& [answer, count] : answers)
        told += std::format(" {} {},", answer, count);
    told += "\n  the checks alone:";
    for (auto const& [answer, count] : checks)
        told += std::format(" {} {},", answer, count);
    BOOST_TEST_MESSAGE(told);
    BOOST_TEST(answers["nothing"] == 0); // each has its answer
    BOOST_TEST(answers["begun"] > 100);
}

// Five spells for several, by the rows of the clients: one of a version is not for the same ones as that of another.
BOOST_DATA_TEST_CASE(on_a_raid, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    bool const wotlk = version == Expansion::wotlk;
    using Guids = std::vector<Guid>;
    Guids const all{1, 2, 3, 4};
    struct Case
    {
        std::uint32_t spell;
        std::uint8_t class_id;
        Guid on; // 0: nobody
        Guids reached;
    };
    // 1 and 2 are in the first party, 3 and 4 in the second; 2 and 3 are warriors.
    for (auto const& one : {Case{21562, priest, 4, wotlk ? all : Guids{4, 3}}, Case{21849, 11, 4, wotlk ? all : Guids{4, 3}}, Case{6673, warrior, 0, wotlk ? all : Guids{1, 2}},
             Case{596, priest, wotlk ? 4U : 0U, wotlk ? Guids{4, 3} : Guids{1, 2}}, Case{25782, 2, 3, Guids{3, 2}}})
        BOOST_TEST_CONTEXT("the spell " << one.spell)
        {
            Play play{version};
            play.shared_tables = tables;
            std::string cards;
            auto who = ready_for(*tables->magic(version)->spells.client.find(one.spell), one.class_id, 60, cards);
            tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
            play.open();
            play.enter(std::move(who));
            for (Guid const other : {2U, 3U, 4U})
                play.enter(other, other == 4 ? priest : warrior, {}, 60, home_x + static_cast<float>(other));
            for (Guid const member : all)
                play.world->set_group(member, 21, member > 2 ? 1 : 0, member == 1);
            play.turn(2);
            for (auto const power : {Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_POWER2})
                play.map(1).set(play.entity(1), power, 5'000, {});
            play.told.clear();
            play.cast(1, one.spell, one.on);
            play.wait(5000ms); // to the end of the longest
            auto const gone = play.heard(3, Opcode::SMSG_SPELL_GO);
            BOOST_TEST_REQUIRE(gone.size() == 1U, "refused: " << reason(play.refused(1), version));
            Guids hits;
            auto const its = client::read_spell_go(gone[0]).value();
            for (auto const guid : its.hits)
                hits.push_back(static_cast<Guid>(guid));
            BOOST_TEST(hits == one.reached, boost::test_tools::per_element());
            if (one.spell != 596)
                for (Guid const other : all)
                    BOOST_TEST(world::has_aura(play.map(other), play.entity(other), one.spell) == std::ranges::contains(one.reached, other));
        }
}

// What a paladin and a hunter lend, by the rows of the clients: to the party, to the raid in 3.3.5a.
BOOST_DATA_TEST_CASE(lent_to_a_raid, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    for (auto const& [spell, class_id] : {std::pair{465U, std::uint8_t{2}}, std::pair{19506U, std::uint8_t{3}}}) // Devotion Aura, Trueshot Aura
        BOOST_TEST_CONTEXT("the spell " << spell)
        {
            Play play{version};
            play.shared_tables = tables;
            play.open();
            play.enter(Play::character(1, class_id, {spell}, 60));
            for (Guid const other : {2U, 3U})
                play.enter(other, warrior, {}, 60, home_x + static_cast<float>(other));
            for (Guid const member : {1U, 2U, 3U})
                play.world->set_group(member, 21, member == 3 ? 1 : 0, member == 1);
            play.turn(2);
            play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 5'000, {});
            auto const armour = play.field(2, Field::UNIT_FIELD_RESISTANCES);
            play.cast(1, spell);
            play.turn(2);
            BOOST_TEST(play.refused(1) == -1);
            BOOST_TEST(world::has_aura(play.map(1), play.entity(1), spell));
            BOOST_TEST(world::has_aura(play.map(2), play.entity(2), spell));
            BOOST_TEST(world::has_aura(play.map(3), play.entity(3), spell) == (version == Expansion::wotlk));
            BOOST_TEST((play.field(2, Field::UNIT_FIELD_RESISTANCES) > armour) == (spell == 465));
        }
}

// One of each kind that is for several enemies, or that jumps, or that stays on the ground, by the rows of the clients.
BOOST_DATA_TEST_CASE(on_several_enemies, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    bool const classic = version == Expansion::classic;
    using Guids = std::vector<Guid>;
    enum class At : std::uint8_t
    {
        nothing,
        whom,
        place,
    };
    struct Case
    {
        std::uint32_t spell;
        std::uint8_t class_id;
        At at;
        Guids reached;       // told in its SMSG_SPELL_GO
        std::size_t strikes; // on the player 2, in ten seconds
        std::uint32_t casts = 0; // each time: told by itself
    };
    // 1 looks towards 2, 3 and 4, its enemies, 2, 4 and 6 yards ahead of it; 5 is its friend, 3 yards behind, and lacks health.
    std::vector<Case> const cases{
        {1449, 8, At::nothing, {2, 3, 4}, 1},                  // Arcane Explosion
        {122, 8, At::nothing, {2, 3, 4}, 1},                   // Frost Nova
        {120, 8, At::nothing, {2, 3, 4}, 1},                   // Cone of Cold
        {6343, 1, At::nothing, {2, 3, 4}, 1},                  // Thunder Clap
        {1680, 1, At::nothing, {2, 3, 4}, classic ? 1U : 2U},  // Whirlwind: since 2.4.3 of each hand
        {8122, 5, At::nothing, {2, 3}, 0},                     // Psychic Scream: two of them
        {5484, 9, At::nothing, {2, 3, 4}, 0},                  // Howl of Terror
        {421, 11, At::whom, {2, 3, 4}, 1},                     // Chain Lightning
        {1064, 11, At::whom, {5}, 0},                          // Chain Heal
        {20116, 2, At::nothing, {2, 3, 4}, 8},                 // Consecration
        {2120, 8, At::place, {2, 3, 4}, 5},                    // Flamestrike: at once, and four times
        {10, 8, At::place, classic ? Guids{} : Guids{1}, 8, classic ? 0U : 42208U},  // Blizzard
        {5740, 9, At::place, classic ? Guids{} : Guids{1}, 4, classic ? 0U : 42223U}, // Rain of Fire
    };
    for (auto const& one : cases)
        BOOST_TEST_CONTEXT("the spell " << one.spell)
        {
            Play play{version};
            play.shared_tables = tables;
            std::string cards;
            auto const& spell = *tables->magic(version)->spells.client.find(one.spell);
            auto who = ready_for(spell, one.class_id, 60, cards);
            tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
            play.open();
            play.enter(std::move(who));
            for (Guid const foe : {2U, 3U, 4U})
                play.enter(foe, warrior, {}, 60, home_x + static_cast<float>(foe - 1) * 2);
            play.enter(5, warrior, {}, 60, home_x - 3);
            auto& m = play.map(1);
            m.registry().ctx().emplace<world::Foes>().are = [&m](entt::entity a, entt::entity b) {
                auto const is_foe = [&](entt::entity x) { return m.ref(x).guid >= 2 && m.ref(x).guid <= 4; };
                return is_foe(a) != is_foe(b);
            };
            BOOST_TEST_REQUIRE(world::shared_of(*play.world).game.set(rules::Rule::regen_health, 0));
            play.turn(2);
            for (auto const power : {Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_POWER2})
                m.set(play.entity(1), power, 5'000, {});
            for (Guid const all : {1U, 2U, 3U, 4U, 5U})
            {
                m.set(play.entity(all), Field::UNIT_FIELD_MAXHEALTH, 20'000, {});
                m.set(play.entity(all), Field::UNIT_FIELD_HEALTH, all == 1 ? 20'000 : 15'000, {});
            }
            if (spell.shapeshift_mask[0] != 0)
                m.registry().get<world::Auras>(play.entity(1)).form = static_cast<std::uint8_t>(std::countr_zero(spell.shapeshift_mask[0]) + 1);
            play.told.clear();
            client::CastRequest request;
            request.spell = one.spell;
            request.count = classic ? std::uint8_t{0} : std::uint8_t{1};
            if (one.at == At::whom)
            {
                request.targets.mask = client::target_flag::unit;
                request.targets.object = one.spell == 1064 ? 5 : 2;
            }
            if (one.at == At::place)
            {
                request.targets.mask = client::target_flag::to_place;
                request.targets.to = {.transport = 0, .x = home_x + 4, .y = home_y, .z = home_z};
            }
            play.say(1, Opcode::CMSG_CAST_SPELL, client::write_cast_spell(request));
            play.wait(std::chrono::milliseconds{spells::cast_time(tables->magic(version)->spells, spell, {.level = 60})} + 10'200ms);
            std::size_t cast_by_it = 0;
            std::optional<Guids> hits;
            for (auto const& body : play.heard(5, Opcode::SMSG_SPELL_GO))
            {
                auto const its = client::read_spell_go(body).value();
                cast_by_it += its.head.spell == one.casts ? 1U : 0U;
                if (its.head.spell != one.spell)
                    continue;
                hits.emplace();
                for (auto const guid : its.hits)
                    hits->push_back(static_cast<Guid>(guid));
            }
            BOOST_TEST_REQUIRE(hits.has_value(), "refused: " << reason(play.refused(1), version));
            BOOST_TEST(*hits == one.reached, boost::test_tools::per_element());
            std::size_t strikes = 0;
            for (auto const& body : play.heard(5, Opcode::SMSG_SPELLNONMELEEDAMAGELOG))
                strikes += client::read_spell_damage(body).value().target == 2 ? 1U : 0U;
            for (auto const& body : play.heard(5, Opcode::SMSG_PERIODICAURALOG))
                strikes += client::read_periodic_damage_log(body).value().damage.target == 2 ? 1U : 0U;
            BOOST_TEST(strikes == one.strikes);
            if (one.casts != 0)
                BOOST_TEST(cast_by_it == one.strikes);
            BOOST_TEST((play.field(5, Field::UNIT_FIELD_HEALTH) > 15'000) == (one.spell == 1064));
        }
}

BOOST_AUTO_TEST_SUITE_END()
