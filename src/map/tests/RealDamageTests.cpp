// SPDX-License-Identifier: MIT
// The spells of the real clients that harm at once, when CM_REAL_CLIENT_DATA says where cm_extract wrote them: which are done, and one cast in a duel.
#include "map/tests/FightPlay.h"
#include "map/tests/SwordPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/ComboPoints.h"
#include "map/world/SpellDamage.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

// The spell is cast by one of this class, of level 60, on a priest beside it: both asked for the duel by its real spell.
std::unique_ptr<Play> in_a_duel(std::shared_ptr<Tables const> const& tables, Expansion version, std::uint8_t class_id, std::uint32_t spell)
{
    auto out = std::make_unique<Play>(version);
    auto& play = *out;
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    play.open();
    play.enter(1, class_id, {spell, id::duel}, 60);
    play.enter(2, priest, {}, 60, home_x + 10);
    play.turn(2);
    std::string said;
    auto const listener = play.log.add_function({.call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.cast(1, id::duel, 2);
    play.turn();
    BOOST_TEST_REQUIRE(play.refused(1) == -1, said);
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    play.told.clear();
    play.cast(1, spell, 2);
    play.log.remove(listener);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, said);
    return out;
}

} // namespace

namespace cm::map::test
{

// One with a sword and a shield, in a duel with a priest three yards away.
struct Real : Play
{
    Real(std::shared_ptr<Tables> const& tables, Expansion given, std::uint8_t class_id, std::vector<std::uint32_t> spells) : Play(given)
    {
        shared_tables = tables;
        open();
        spells.push_back(id::duel);
        auto who = character(1, class_id, spells, 60);
        who.rows.character_sheet->outfit_given = true;
        for (auto const skill : {43, 95, 162})
            who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
        for (auto const& [slot, entry] : {std::pair{main_hand, 100}, std::pair{off_hand, 105}})
        {
            link::msg::gen::ItemRow row;
            row.item_id = 1000 + slot;
            row.slot = slot;
            row.entry = entry;
            row.durability = 20;
            who.rows.item.push_back(row);
        }
        enter(std::move(who));
        enter(2, priest, {2050}, 60, home_x + 3);
        turn(2);
        cast(1, id::duel, 2);
        turn();
        auto const flag_guid = field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag_guid));
        wait(3100ms);
        told.clear();
    }
    // What it did, by its log; nothing: refused, and why.
    std::optional<client::SpellDamage> use(std::uint32_t spell, bool harms = true)
    {
        wait(1500ms);
        told.clear();
        std::string said;
        auto const listener = log.add_function({.call = [&said](cm::log::Level, std::string_view line) { said += line; }});
        cast(1, spell, 2);
        log.remove(listener);
        BOOST_TEST_REQUIRE(refused(1) == -1, spell << ": " << said);
        turn();
        auto const all = heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
        BOOST_TEST_REQUIRE(all.size() == (harms ? 1U : 0U), spell);
        return harms ? std::optional{client::read_spell_damage(all[0]).value()} : std::nullopt;
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(damage_of_real_spells)

// By the spells that teach it alone: to speak a language, or to dispel, is another matter.
BOOST_DATA_TEST_CASE(who_parries, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    constexpr std::uint32_t parry = 3127;
    constexpr std::uint32_t common = 668;
    constexpr std::uint32_t dispel_magic = 527;
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    play.open();
    play.enter(1, warrior, {parry}, 10);
    play.enter(2, priest, {common, dispel_magic}, 10);
    play.turn(2);
    BOOST_TEST(play.field(1, Field::PLAYER_PARRY_PERCENTAGE) != 0U);
    BOOST_TEST(play.field(2, Field::PLAYER_PARRY_PERCENTAGE) == 0U);
}

BOOST_DATA_TEST_CASE(of_the_classes, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = Tables::read(paths::from_utf8(where));
    auto const* const magic = tables->magic(version);
    BOOST_TEST_REQUIRE(magic != nullptr, tables->why_not(version));
    constexpr std::uint32_t of_a_class = 7; // the category of these skills
    std::set<std::uint32_t> all;
    for (auto const& one : magic->spells.abilities.rows())
        if (auto const* const skill = magic->skills.lines.find(one.skill); one.classes != 0 && skill != nullptr && skill->category == of_a_class)
            all.insert(one.spell);
    for (auto const& talent : magic->talents.talents.rows())
        for (auto const spell : talent.spells)
            if (spell != 0)
                all.insert(spell);
    std::size_t active = 0;
    std::size_t done = 0;
    std::map<std::string, int> harm; // by name
    std::map<std::string, int> not_done;
    for (auto const number : all)
    {
        auto const* const spell = magic->spells.client.find(number);
        if (spell == nullptr || spells::is_passive(*spell))
            continue;
        ++active;
        auto const why = world::not_done_here(*spell, version, true, true);
        done += why.empty() ? 1U : 0U;
        if (spells::has_effect(*spell, world::spell_effect::damage))
            ++(why.empty() ? harm[std::string{spell->name}] : not_done[std::string{spell->name} + ": " + why]);
    }
    std::string told = std::format("{}: {} of {} active spells of the classes are done; that harm at once:", link::to_string(version), done, active);
    std::size_t harming = 0;
    for (auto const& [name, count] : harm)
    {
        told += std::format(" {} {},", name, count);
        harming += static_cast<std::size_t>(count);
    }
    BOOST_TEST_MESSAGE(told << " " << harming << " in all");
    if (std::getenv("CM_REAL_DETAILS") != nullptr)
        for (auto const& [name, count] : not_done)
            BOOST_TEST_MESSAGE("  not done, " << count << ": " << name);
    BOOST_TEST(harming > 80U);
    auto const refused = [&](std::uint32_t spell) { return !world::not_done_here(*magic->spells.client.find(spell), version, true, true).empty(); };
    for (std::uint32_t const spell : {116U, 403U, 686U, 585U, 8092U, 8056U}) // frostbolt, lightning bolt, shadow bolt, smite, mind blast, frost shock
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {589U, 172U, 348U, 133U, 8050U, 8921U, 689U}) // shadow word: pain, corruption, immolate, fireball, flame shock, moonfire, drain life
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {1752U, 53U, 2098U, 1943U, 703U, 12294U, 7373U, 1822U, 5221U, 78U, 3044U, 1079U}) // of a rogue, a warrior, a cat, a hunter: sinister strike to rip
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {845U, 2643U, 421U, 1449U, 120U, 20116U, 10U}) // for several: cleave, multi-shot, chain lightning, arcane explosion, cone of cold, consecration, blizzard
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {17U, 75U}) // power word: shield, auto shot
        BOOST_TEST(!refused(spell), spell);
    BOOST_TEST(refused(772) == (version != Expansion::classic)); // rend: the weapon has a part in it since 2.4.3
    for (std::uint32_t const spell : {100U, 980U, 603U, 23881U, 5308U}) // charge, curse of agony, curse of doom, bloodthirst, execute
        BOOST_TEST(refused(spell), spell);

    // A frostbolt of the first rank, from a mage of level 60.
    constexpr std::uint8_t mage = 8;
    constexpr std::uint8_t warlock = 9;
    {
        auto const play = in_a_duel(tables, version, mage, 116);
        play->wait(3s);
        auto const told_of = play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
        BOOST_TEST_REQUIRE(told_of.size() == 1U);
        auto const damage = client::read_spell_damage(told_of[0]).value();
        BOOST_TEST(damage.damage >= 18U);
        BOOST_TEST(damage.damage <= 40U); // of rank 1: 18 to 20 and little more
        BOOST_TEST(int{damage.schools} == 16);
        BOOST_TEST(world::has_aura(play->map(2), play->entity(2), 116));
    }

    // Those that harm for a time, of the first rank: as many ticks and as much as their own words say.
    struct Lasting
    {
        std::uint8_t class_id = 0;
        std::uint32_t spell = 0;
        std::size_t ticks = 0;
        std::uint32_t each = 0;
        std::uint8_t school = 0;
        bool strikes_too = false;
    };
    for (auto const& it : {Lasting{warlock, 172, 4, 10, 32, false}, Lasting{priest, 589, 6, 5, 32, false}, Lasting{warlock, 348, 5, 4, 4, true}, Lasting{mage, 133, 2, 1, 4, true}})
    {
        auto const play = in_a_duel(tables, version, it.class_id, it.spell);
        play->wait(25s);
        auto const told_of = play->heard(2, Opcode::SMSG_PERIODICAURALOG);
        BOOST_TEST(told_of.size() == it.ticks, it.spell);
        for (auto const& body : told_of)
        {
            auto const tick = client::read_periodic_damage_log(body).value().damage;
            BOOST_TEST(tick.spell == it.spell);
            BOOST_TEST(tick.damage == it.each, it.spell);
            BOOST_TEST(int{tick.schools} == int{it.school}, it.spell);
        }
        BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).size() == (it.strikes_too ? 1U : 0U), it.spell);
        BOOST_TEST(!world::has_aura(play->map(2), play->entity(2), it.spell));
    }
    // One that a priest holds, before 3.3.5a: three ticks. A warlock's drain: five, each for itself too.
    if (version != Expansion::wotlk)
    {
        auto const play = in_a_duel(tables, version, priest, 15407);
        play->wait(10s);
        BOOST_TEST(play->heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 3U);
    }
    auto const play = in_a_duel(tables, version, warlock, 689);
    play->wait(10s);
    BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).size() == 5U);
    BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLHEALLOG).size() == 5U);
}

// A rogue, then a warrior, with a sword and a shield, on a priest three yards away.
BOOST_DATA_TEST_CASE(with_a_weapon, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr);
    tables->set_item_cards(version, gamedata::ItemCards::parse(weapons).value());
    constexpr std::uint8_t rogue = 4;
    constexpr std::uint32_t sinister_strike = 1752;
    constexpr std::uint32_t eviscerate = 2098;
    constexpr std::uint32_t slice_and_dice = 5171;
    constexpr std::uint32_t kick = 1766;
    constexpr std::uint32_t mortal_strike = 12294;
    constexpr std::uint32_t shield_bash = 72;
    constexpr std::uint32_t battle_stance = 2457;
    constexpr std::uint32_t lesser_heal = 2050;
    {
        Real play{tables, version, rogue, {sinister_strike, eviscerate, slice_and_dice, kick}};
        auto const energy = [&] { return play.field(1, Field::UNIT_FIELD_POWER4); };
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER4, 100, {});
        play.cast(1, eviscerate, 2);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::no_combo_points));
        auto const first = play.use(sinister_strike);
        BOOST_TEST(energy() == 55U);
        BOOST_TEST(first->damage > 50U); // a sword of 100, less the armour
        BOOST_TEST(first->damage < 200U);
        BOOST_TEST(int{first->schools} == 1);
        play.use(sinister_strike);
        BOOST_TEST(int{world::combo_points(play.map(1), play.entity(1), play.entity(2))} == 2);
        play.wait(10s);
        auto const before = energy();
        auto const finish = play.use(eviscerate);
        BOOST_TEST(finish->damage > 5U);
        BOOST_TEST(finish->damage < 80U); // of rank 1
        BOOST_TEST(energy() <= before);
        BOOST_TEST(int{world::combo_points(play.map(1), play.entity(1))} == 0);
        // In 3.3.5a what the attack power adds for each point is thrown: from 3 to 7 parts in a hundred of it.
        auto const with_dice = [&](double dice) {
            spells::Caster how;
            how.combo_points = 5;
            return world::damage_of(play.map(1), play.entity(1), *world::spell_of(play.map(1), eviscerate), 0, how, 0, false, dice);
        };
        auto const power = world::stats_of(play.map(1), play.entity(1))->attack_power.total;
        BOOST_TEST(with_dice(0) == 0.15 * power, boost::test_tools::tolerance(0.001));
        BOOST_TEST(with_dice(1) == (version == Expansion::wotlk ? 0.35 : 0.15) * power, boost::test_tools::tolerance(0.001));
        // Thrown when it leaves, after its hit and its amount.
        std::array<std::uint32_t, 2> of_the_dice{};
        for (std::size_t i = 0; i < of_the_dice.size(); ++i)
        {
            play.wait(10s);
            play.use(sinister_strike);
            play.wait(1500ms);
            play.dice(1, {0.999F, 0, i == 0 ? 0.0F : 0.999F});
            play.told.clear();
            play.cast(1, eviscerate, 2);
            play.turn();
            of_the_dice.at(i) = client::read_spell_damage(play.heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).at(0)).value().damage;
            play.dice(1, {});
        }
        BOOST_TEST((of_the_dice[1] > of_the_dice[0]) == (version == Expansion::wotlk));
        // There too, the ticks of a Rupture may be critical, those of a Garrote may not.
        for (auto const& [spell, may_be] : {std::pair{1943U, version == Expansion::wotlk}, std::pair{703U, false}})
        {
            play.dice(1, {0});
            BOOST_TEST(world::is_critical_tick(play.map(1), play.entity(1), play.entity(2), *world::spell_of(play.map(1), spell)) == may_be, spell);
            play.dice(1, {});
        }
        play.wait(10s);
        play.use(sinister_strike);
        play.use(slice_and_dice, false);
        BOOST_TEST(world::has_aura(play.map(1), play.entity(1), slice_and_dice));
        BOOST_TEST(play.map(1).registry().get<world::Auras>(play.entity(1)).all.back().lasts->count() == 9000); // 6 seconds, and 3 for the point
        play.wait(10s);
        play.cast(2, lesser_heal, 2);
        BOOST_TEST_REQUIRE(world::is_casting(play.map(2), play.entity(2)));
        play.told.clear();
        play.cast(1, kick, 2);
        BOOST_TEST_REQUIRE(play.refused(1) == -1);
        play.turn();
        BOOST_TEST(!world::is_casting(play.map(2), play.entity(2)));
        BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_COOLDOWN).size() == 1U);
        BOOST_TEST(play.heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).size() == (version == Expansion::wotlk ? 0U : 1U));
    }
    Real play{tables, version, warrior, {mortal_strike, shield_bash, battle_stance}};
    auto const angry = [&] { play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER2, 1000, {}); };
    play.cast(1, battle_stance);
    play.wait(2s);
    angry();
    auto const mortal = play.use(mortal_strike);
    BOOST_TEST(mortal->damage > 85U); // the sword and 85, less the armour
    BOOST_TEST(mortal->damage < 320U);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), mortal_strike));
    if (version == Expansion::classic) // since then it dazes too, by another spell
    {
        angry();
        BOOST_TEST(play.use(shield_bash)->damage > 0U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
