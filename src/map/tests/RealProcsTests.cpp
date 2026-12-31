// SPDX-License-Identifier: MIT
// What real talents and auras of the real clients set off in a duel, when CM_REAL_CLIENT_DATA says where cm_extract wrote them; and of all those of the
// classes, how many set off something that is done here. CM_REAL_DETAILS: the reasons of the others.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/spells/Targets.h"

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

std::shared_ptr<Tables> real_tables(Expansion version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return nullptr;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->procs(version) != nullptr, tables->why_not(version));
    BOOST_TEST_MESSAGE(link::to_string(version) << ": " << tables->procs(version)->told());
    return tables;
}

constexpr std::uint32_t vengeance = 20049; // rank 1
constexpr std::uint32_t unbridled_wrath = 13002;
constexpr std::uint32_t its_rage = 12964;
constexpr std::uint32_t judgement_of_wisdom = 20186;

} // namespace

BOOST_AUTO_TEST_SUITE(real_auras_set_things_off)

BOOST_DATA_TEST_CASE(in_a_duel, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    Play play{version};
    play.shared_tables = tables;
    play.open();
    std::uint8_t const level = version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80;
    auto who = Play::character(1, warrior, {id::duel}, level);
    who.rows.character_sheet->outfit_given = true;
    auto const asked = static_cast<std::uint32_t>(tables->magic(version)->spells.find(unbridled_wrath)->equipped_item_subclass);
    tables->set_item_cards(version, gamedata::ItemCards::parse(std::format("900000\tHeld\t\titem_class=2 item_subclass={} inventory_type=13 max_durability=100 delay_ms=2000\n",
        asked == 0 ? 7 : std::countr_zero(asked))).value());
    link::msg::gen::ItemRow row;
    row.item_id = 1000;
    row.slot = 15;
    row.entry = 900'000;
    row.stack_count = 1;
    row.durability = 100;
    who.rows.item.push_back(row);
    play.enter(std::move(who));
    play.enter(2, priest, {}, level, home_x + 3);
    play.enter(3, priest, {}, level, home_x + 20);
    play.turn();
    play.cast(1, id::duel, 2);
    play.turn();
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    auto& m = play.map(1);
    BOOST_TEST_REQUIRE(world::may_strike(m, play.entity(1), play.entity(2)));
    for (auto const talent : {vengeance, unbridled_wrath})
        world::learn(m, play.entity(1), talent);
    world::put_aura(m, play.entity(1), {.spell = *world::spell_of(m, judgement_of_wisdom), .caster = 2, .level = level, .effects = 1, .harmful = true, .lasts = 60s});
    world::settle(m, play.entity(1)); // who strikes a warrior with it, a priest, has mana
    for (Guid const one : {1, 2})
        for (auto const field : {Field::UNIT_FIELD_MAXHEALTH, Field::UNIT_FIELD_HEALTH, Field::UNIT_FIELD_MAXPOWER1})
            m.set(play.entity(one), field, 5000, {});
    m.set(play.entity(2), Field::UNIT_FIELD_POWER1, 0, {});
    m.set(play.entity(1), Field::UNIT_FIELD_POWER2, 0, {});
    m.registry().ctx().get<world::Dice>().roll = [] { return 0.0F; };
    play.turn();
    play.told.clear();

    auto const hit = [&](bool critical) {
        world::strike(m, {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::weapon, .critical = critical, .damage = 10}},
            [&](world::MapCopy& at, world::Taken const&) { at.send(play.entity(3), Opcode::SMSG_ATTACKERSTATEUPDATE, {}); });
    };
    // Each spell that went, and the blow, in their order.
    auto const story = [&] {
        std::vector<std::uint32_t> out;
        for (auto const& one : play.told)
            if (one.session == 103 && one.opcode == Opcode::SMSG_ATTACKERSTATEUPDATE)
                out.push_back(0);
            else if (one.session == 103 && one.opcode == Opcode::SMSG_SPELL_GO)
                out.push_back(client::read_spell_go(one.body).value().head.spell);
        return out;
    };
    constexpr std::uint32_t stronger = 20050; // what Vengeance puts
    hit(false);
    play.wait(5s);
    auto told = story();
    BOOST_TEST(!std::ranges::contains(told, stronger));
    BOOST_TEST(std::ranges::contains(told, its_rage));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER2) > 0U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_START).empty());

    play.told.clear();
    hit(true);
    play.wait(5s);
    told = story();
    BOOST_TEST_REQUIRE(std::ranges::contains(told, stronger));
    BOOST_TEST_REQUIRE(std::ranges::contains(told, its_rage));
    auto const at = [&](std::uint32_t spell) { return std::ranges::find(told, spell) - told.begin(); };
    BOOST_TEST((at(stronger) < at(0)) == (version != Expansion::classic)); // its mark is not in the first client
    BOOST_TEST(at(0) < at(its_rage));

    play.told.clear();
    world::strike(m, {.by = play.entity(2), .on = play.entity(1), .hit = {.kind = world::Hit::Kind::weapon, .damage = 10}});
    play.wait(1s);
    auto const mana = play.heard(3, Opcode::SMSG_SPELLENERGIZELOG);
    BOOST_TEST_REQUIRE(mana.size() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_START).size() == 1U); // the client does not name it
    int won = 0; // the last word
    for (std::size_t i = 0; i < 4; ++i)
        won |= int{mana[0].at(mana[0].size() - 4 + i)} << (8 * i);
    auto const base = version == Expansion::wotlk ? static_cast<int>(tables->growth(version)->base.of(1, priest, level)->mana * 2 / 100) : 33; // two percent; before, so many
    BOOST_TEST(won == base);
}

BOOST_DATA_TEST_CASE(what_those_of_the_classes_set_off, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    auto const& magic = *tables->magic(version);
    std::set<std::uint32_t> of_the_classes;
    for (auto const& talent : magic.talents.talents.rows())
        for (auto const spell : talent.spells)
            of_the_classes.insert(spell);
    for (auto const& one : magic.spells.abilities.rows())
        if (auto const* const skill = magic.skills.lines.find(one.skill); skill != nullptr && skill->category == 7 && one.classes != 0)
            of_the_classes.insert(one.spell);
    int listens = 0;
    int done = 0;
    std::map<std::string, int> why_not;
    for (auto const id : of_the_classes)
    {
        auto const lines = tables->procs(version)->of(id);
        if (lines.empty())
            continue;
        ++listens;
        std::string why;
        for (auto const& line : lines)
            if (line.act != spells::ProcAct::spend && why.empty())
                why = world::not_set_off_here(*line.aura, line.effect, version, tables.get());
        if (why.empty())
            ++done;
        else
            ++why_not[why.starts_with("it sets off the spell ") ? why.substr(why.find("there ") + 6) : why];
    }
    BOOST_TEST_MESSAGE("  " << link::to_string(version) << ": " << listens << " spells of the classes set something off, " << done << " of them something that is done here");
    if (std::getenv("CM_REAL_DETAILS") != nullptr)
        for (auto const& [why, count] : why_not)
            BOOST_TEST_MESSAGE("    " << count << "\t" << why);
    BOOST_TEST(done > 50);
}

BOOST_AUTO_TEST_SUITE_END()
