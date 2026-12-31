// SPDX-License-Identifier: MIT
// The auras that serve a number of times: how many are left, who uses them up and when, what the clients are told and shown of it.
#include "map/tests/SwordPlay.h"

#include "map/world/AuraRules.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace cm::map::test::charged
{

inline constexpr std::uint32_t presence = 60600; // on oneself: the next heal is instant; its recovery begins then
inline constexpr std::uint32_t clear = 60601;    // twice: a heal, a renewal costs nothing
inline constexpr std::uint32_t exposed = 60602;  // twice: who strikes one does half as much again
inline constexpr std::uint32_t trance = 60603;   // once: but its client does not say so
inline constexpr std::uint32_t itself_too = 60604; // it is for its own class of spells too
inline constexpr std::uint32_t burning = 60605;  // for three critical strikes
inline constexpr std::uint32_t bold = 60606;     // twice: a renewal is freer, and one is easier to harm

inline Magic with_charges(Expansion version)
{
    constexpr std::uint32_t heal = 0x400; // of the class 6: SpellsPlay.h
    constexpr std::uint32_t renewal = 0x40;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::string_view name, std::uint32_t mask, std::uint32_t charges, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto one = spell(number, name);
        for (auto const& effect : effects)
            add(one, effect);
        one.duration_index = 30;
        one.start_recovery_time = 0;
        one.start_recovery_category = 0;
        one.proc_charges = charges;
        one.spell_class_set = 6;
        one.effect_item_type[0] = mask;
        one.effect_spell_class_mask_a = {mask, 0, 0};
        if (version == Expansion::classic)
            one.school_mask = 0;
        return all.emplace_back(one);
    };
    all.reserve(all.size() + 8);
    auto& quick = make(presence, "Presence", heal | renewal, 1, {{.effect = 6, .target = 1, .amount = -100, .aura = 108, .misc = 10}});
    quick.attributes = 0x02000000;
    quick.recovery_time = 180'000;
    make(clear, "Clearcasting", heal | renewal, 2, {{.effect = 6, .target = 1, .amount = -100, .aura = 108, .misc = 14}}).duration_index = 8;
    auto& open = make(exposed, "Exposed", 0, 2, {{.effect = 6, .target = 1, .amount = 50, .aura = 87, .misc = 127}});
    open.proc_type_mask = 0x8;
    open.proc_chance = 100;
    make(trance, "Trance", heal, 0, {{.effect = 6, .target = 1, .amount = -100, .aura = 108, .misc = 14}}).cumulative_aura = 1; // as a Hot Streak: no pile
    auto& own = make(itself_too, "Itself Too", renewal, 1, {{.effect = 6, .target = 1, .amount = -50, .aura = 108, .misc = 14}});
    own.spell_class_mask = {renewal, 0, 0};
    own.mana_cost = 10;
    make(burning, "Burning", heal, 3, {{.effect = 6, .target = 1, .amount = 50, .aura = 108, .misc = 15}});
    auto& both = make(bold, "Bold", renewal, 2, {{.effect = 6, .target = 1, .amount = -10, .aura = 107, .misc = 14}, {.effect = 6, .target = 1, .amount = 50, .aura = 87, .misc = 127}});
    both.proc_type_mask = 0x8;
    both.proc_chance = 100;
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    return magic;
}

template <class Base>
class Charged : public Base
{
public:
    template <class... T>
    explicit Charged(Expansion given, T&&... rest) : Base(given, std::forward<T>(rest)...)
    {
    }
    [[nodiscard]] world::Aura const* aura(Guid who, std::uint32_t spell)
    {
        for (auto const& one : this->map(who).registry().template get<world::Auras>(this->entity(who)).all)
            if (one.spell == spell)
                return &one;
        return nullptr;
    }
    [[nodiscard]] int charges(Guid who, std::uint32_t spell) // -1: it has it not
    {
        auto const* const its = aura(who, spell);
        return its == nullptr ? -1 : its->charges;
    }
    // Before 3.3.5a: what the byte of its slot says.
    [[nodiscard]] unsigned shown(Guid who, std::uint32_t spell)
    {
        auto const slot = aura(who, spell)->slot;
        auto const word = this->word(who, Field::UNIT_FIELD_AURAAPPLICATIONS, static_cast<std::uint16_t>(slot / 4));
        return ((word >> (8U * (slot % 4U)) & 0xFFU) + 1U) & 0xFFU;
    }
};

class Healer : public Charged<Play>
{
public:
    explicit Healer(Expansion given) : Charged(given)
    {
        shared_tables->set_magic(given, with_charges(given), std::string{small_procs} + "* 60603 0 charges=1\n");
        open();
        auto who = character(1, priest, {id::lesser_heal, id::renew, id::fortitude, presence, clear, trance, itself_too, burning, bold});
        enter(std::move(who));
        enter(2, priest, {}, 10, home_x + 5);
        turn(2);
        told.clear();
    }
    [[nodiscard]] std::uint32_t mana() { return field(1, Field::UNIT_FIELD_POWER1); }
    void put(std::uint32_t spell)
    {
        wait(1500ms);
        cast(1, spell);
        turn();
        BOOST_TEST_REQUIRE(refused(1) == -1);
        told.clear();
    }
    // What one spell more costs.
    [[nodiscard]] std::uint32_t price(std::uint32_t spell)
    {
        wait(1600ms);
        auto const before = mana();
        cast(1, spell, 1);
        turn();
        wait(1500ms);
        return before - mana();
    }
};

} // namespace cm::map::test::charged

using namespace cm::map::test::charged;

BOOST_AUTO_TEST_SUITE(charges)

BOOST_DATA_TEST_CASE(the_next_heal_is_instant, each_version, version)
{
    Healer play{version};
    play.put(presence);
    BOOST_TEST(play.charges(1, presence) == 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).empty());
    play.cast(1, id::renew, 1); // it is instant by itself
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.charges(1, presence) == 1);
    play.wait(1600ms);
    play.cast(1, id::fortitude, 1); // not one of those it is for
    BOOST_TEST(play.charges(1, presence) == 1);
    play.wait(1600ms);
    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.charges(1, presence) == -1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).size() == 1U);
    // All of it is told after the spell went.
    auto const names = play.names(1);
    BOOST_TEST(names.find("SMSG_SPELL_GO") < names.find("SMSG_COOLDOWN_EVENT"), names);
    BOOST_TEST(names.find("SMSG_COOLDOWN_EVENT") < names.find("SMSG_SET_PCT_SPELL_MODIFIER"), names);
    if (version == Expansion::wotlk)
        BOOST_TEST(names.find("SMSG_SPELL_GO") < names.find("SMSG_AURA_UPDATE"), names);
    for (auto const& body : play.heard(1, Opcode::SMSG_SET_PCT_SPELL_MODIFIER))
        BOOST_TEST((body.at(1) == 10 && body.at(2) == 0));
    play.wait(1600ms);
    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
}

BOOST_DATA_TEST_CASE(two_heals_for_nothing, each_version, version)
{
    Healer play{version};
    play.put(clear);
    auto const mana = play.mana();
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.charges(1, clear) == 2); // it only began
    play.turn(3);
    play.move(1, home_x + 0.5F);
    play.turn();
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
    play.move(1, home_x + 0.5F, 0, Opcode::MSG_MOVE_STOP);
    play.turn();
    BOOST_TEST(play.charges(1, clear) == 2);
    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    play.wait(1600ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.charges(1, clear) == 1);
    BOOST_TEST(play.mana() == mana);
    // What the world casts takes none.
    world::cast_by_itself(play.map(1), play.entity(1), id::renew);
    BOOST_TEST(play.charges(1, clear) == 1);
    play.cast(1, id::renew, 1);
    BOOST_TEST(play.charges(1, clear) == -1);
    play.turn();
    BOOST_TEST(play.mana() == mana);
    BOOST_TEST(play.price(id::renew) == 30U);
}

BOOST_DATA_TEST_CASE(what_is_shown, each_version, version)
{
    Healer play{version};
    play.wait(1500ms);
    play.told.clear();
    play.cast(1, clear);
    play.turn();
    auto const slot = play.aura(1, clear)->slot;
    if (version == Expansion::wotlk)
        BOOST_TEST(int{play.heard(2, Opcode::SMSG_AURA_UPDATE).at(0).at(9)} == 2); // packed 1, slot, spell, flags, level, count
    else
        BOOST_TEST(play.shown(1, clear) == 2U);
    play.told.clear();
    play.cast(1, id::renew, 1);
    play.turn();
    if (version == Expansion::wotlk)
    {
        auto const all = play.heard(2, Opcode::SMSG_AURA_UPDATE);
        auto const its = std::ranges::find_if(all, [&](Bytes const& body) { return body.at(2) == slot; });
        BOOST_TEST_REQUIRE((its != all.end()));
        BOOST_TEST(int{its->at(9)} == 1);
    }
    else
        BOOST_TEST(play.shown(1, clear) == 1U);
    // Its time is not told again: none of it was won. That of the renewal is.
    for (auto const& body : play.heard(1, Opcode::SMSG_UPDATE_AURA_DURATION))
        BOOST_TEST(int{body.at(0)} != int{slot});
    BOOST_TEST(play.heard(1, Opcode::SMSG_SET_EXTRA_AURA_INFO).size() == (version == Expansion::tbc ? 1U : 0U));
    // One whose client says nothing of its charge shows none.
    play.told.clear();
    play.put(trance);
    BOOST_TEST(play.charges(1, trance) == 1);
    if (version != Expansion::wotlk)
        BOOST_TEST(play.shown(1, trance) == 1U); // its byte is 0, as that of an aura that counts nothing
    play.wait(1500ms);
    play.told.clear();
    play.cast(1, trance);
    play.turn();
    if (version == Expansion::wotlk)
        BOOST_TEST(int{play.heard(2, Opcode::SMSG_AURA_UPDATE).at(0).at(9)} == 0);
    BOOST_TEST(play.price(id::lesser_heal) == 0U);
    BOOST_TEST(play.charges(1, clear) == -1); // the oldest first, and one is enough
    BOOST_TEST(play.charges(1, trance) == 1);
    BOOST_TEST(play.price(id::lesser_heal) == 0U);
    BOOST_TEST(play.charges(1, trance) == -1);
    BOOST_TEST(play.price(id::lesser_heal) == 30U);
}

BOOST_DATA_TEST_CASE(one_that_comes_meanwhile, each_version, version)
{
    Healer play{version};
    play.wait(1500ms);
    play.cast(1, id::lesser_heal, 1);
    play.turn();
    auto const& quick = *world::spell_of(play.map(1), presence);
    world::put_aura(play.map(1), play.entity(1), {.spell = quick, .caster = 1, .effects = 1, .amounts = {-100}});
    play.map(1).registry().get<world::Auras>(play.entity(1)).all.back().charges = 1;
    world::settle(play.map(1), play.entity(1));
    play.wait(1600ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.charges(1, presence) == 1); // the cast did not go faster
}

BOOST_DATA_TEST_CASE(not_by_the_spell_that_puts_it, each_version, version)
{
    Healer play{version};
    play.put(itself_too);
    BOOST_TEST(play.charges(1, itself_too) == 1);
    BOOST_TEST(play.price(id::renew) == 15U);
    BOOST_TEST(play.charges(1, itself_too) == -1);
}

BOOST_DATA_TEST_CASE(they_are_kept, each_version, version)
{
    Healer play{version};
    play.put(clear);
    play.cast(1, id::renew, 1);
    play.turn();
    auto kept = play.state(1);
    auto const its = std::ranges::find(kept.rows.character_aura, static_cast<std::int32_t>(clear), &link::msg::gen::CharacterAuraRow::spell_id);
    BOOST_TEST_REQUIRE((its != kept.rows.character_aura.end()));
    BOOST_TEST(int{its->charges} == 1);
    play.world->remove(1);
    play.enter(std::move(kept));
    BOOST_TEST(play.charges(1, clear) == 1);
    play.turn(2);
    BOOST_TEST(play.price(id::renew) == 0U); // it changes its spells, and is spent, as before
    BOOST_TEST(play.charges(1, clear) == -1);
}

BOOST_DATA_TEST_CASE(by_the_blows_it_takes, each_version, version)
{
    Charged<Swordplay> play{version};
    play.shared_tables->set_magic(version, with_charges(version), small_procs);
    auto const put = [&](std::uint32_t what) {
        auto& m = play.map(2);
        world::put_aura(m, play.entity(2), {.spell = *world::spell_of(m, what), .caster = 2, .level = 60, .effects = world::aura_effects(*world::spell_of(m, what)),
            .amounts = what == exposed ? std::array<std::int32_t, 3>{50} : std::array<std::int32_t, 3>{-10, 50}, .lasts = 1800s});
        m.registry().get<world::Auras>(play.entity(2)).all.back().charges = 2;
        world::settle(m, play.entity(2));
        play.turn();
        play.told.clear();
    };
    auto const hit = [&] {
        world::strike(play.here(), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::weapon, .damage = 10}});
        play.wait(1s);
    };
    put(exposed);
    hit();
    BOOST_TEST(play.charges(2, exposed) == 1);
    if (version != Expansion::wotlk)
        BOOST_TEST(play.shown(2, exposed) == 1U);
    hit();
    BOOST_TEST(play.charges(2, exposed) == -1);
    // One that the spells of its player spend: no blow does.
    put(bold);
    hit();
    BOOST_TEST(play.charges(2, bold) == 2);
}

BOOST_DATA_TEST_CASE(those_nothing_would_spend, each_version, version)
{
    std::string said; // before the log, that writes in it until it ends
    Healer play{version};
    play.log.add_function({.pattern = "%v\n", .channels = {}, .call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.wait(1500ms);
    play.cast(1, burning);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
    play.log.flush();
    BOOST_TEST(said.contains("60605 (Burning) is refused: its charges are for critical strikes"), said);
}

BOOST_AUTO_TEST_SUITE_END()
