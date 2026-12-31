// SPDX-License-Identifier: MIT
#include "map/world/Talents.h"

#include "game/client/packets/Talents.h"
#include "game/client/packets/World.h"
#include "game/spells/Attributes.h"
#include "game/stats/Sources.h"
#include "game/talents/Rules.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Chat.h"
#include "map/world/Effects.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <span>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;
using link::Expansion;
using talents::Rank;

namespace
{

constexpr std::array both_ways{63644U, 63645U}; // the spells that go to the second set, and back

struct Unmade // spells of talents said in the log already: of the map
{
    std::vector<std::uint32_t> said;
};

gen::CharacterRows& rows_of(MapCopy& m, entt::entity who)
{
    return m.registry().get<Character>(who).rows;
}
gen::CharacterRows const& rows_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Character>(who).rows;
}

std::uint8_t class_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Character>(who).identity.class_id;
}

std::int16_t set_in_use(gen::CharacterRows const& rows)
{
    return rows.character_sheet ? rows.character_sheet->active_spec : std::int16_t{0};
}

std::vector<Rank> learned(gen::CharacterRows const& rows, std::int16_t set)
{
    std::vector<Rank> out;
    for (auto const& row : rows.character_talent)
        if (row.spec == set)
            out.push_back({static_cast<std::uint32_t>(row.talent_id), static_cast<std::uint8_t>(row.talent_rank)});
    return out;
}

void write_rank(gen::CharacterRows& rows, std::int16_t set, Rank const& rank)
{
    gen::CharacterTalentRow const row{.spec = set, .talent_id = static_cast<std::int32_t>(rank.talent), .talent_rank = rank.rank};
    if (auto const at = std::ranges::find(rows.character_talent, row.key(), &gen::CharacterTalentRow::key); at != rows.character_talent.end())
        *at = row;
    else
        rows.character_talent.push_back(row);
}

void sort_out(std::vector<std::uint32_t>& all)
{
    std::ranges::sort(all);
    auto const twice = std::ranges::unique(all);
    all.erase(twice.begin(), twice.end());
}

// All the spells its talents and its glyphs give it, by their numbers.
std::vector<std::uint32_t> given(MapCopy const& m, entt::entity who)
{
    auto const& known = *magic(m);
    auto const& rows = rows_of(m, who);
    auto const set = set_in_use(rows);
    std::vector<std::uint32_t> out;
    for (auto const& rank : learned(rows, set))
        out.push_back(known.talents.spell_of(rank));
    for (auto const& row : rows.character_glyph)
        if (auto const* const glyph = row.spec == set ? known.talents.glyphs.find(static_cast<std::uint32_t>(row.glyph_id)) : nullptr)
            out.push_back(glyph->spell);
    for (std::size_t i = 0, own = out.size(); i < own; ++i) // some teach others
        if (auto const* const spell = spell_of(m, out.at(i)))
            for (std::size_t effect = 0; effect < 3; ++effect)
                if (spell->effect.at(effect) == spell_effect::learn && spell->effect_trigger_spell.at(effect) > 0)
                    out.push_back(static_cast<std::uint32_t>(spell->effect_trigger_spell.at(effect)));
    std::erase_if(out, [&](std::uint32_t spell) { return spell_of(m, spell) == nullptr; });
    sort_out(out);
    return out;
}

// Of a talent's spell, one that a trainer sells.
bool is_a_later_rank(gamedata::Spell const& later, gamedata::Spell const& first)
{
    bool bits = false;
    for (std::size_t i = 0; i < first.spell_class_mask.size(); ++i)
        bits = bits || (later.spell_class_mask.at(i) & first.spell_class_mask.at(i)) != 0;
    return later.id != first.id && later.name == first.name && later.spell_class_set == first.spell_class_set && later.spell_level > first.spell_level && bits &&
           !spells::is_passive(first);
}

BookChange between(MapCopy const& m, entt::entity who, std::vector<std::uint32_t> const& before, std::vector<std::uint32_t> const& after)
{
    BookChange out;
    std::ranges::set_difference(before, after, std::back_inserter(out.gone));
    std::ranges::set_difference(after, before, std::back_inserter(out.come));
    auto const& talents = magic(m)->talents;
    auto const later = [&](std::uint32_t spell, bool aside, std::vector<std::uint32_t>& into) {
        for (auto const& row : rows_of(m, who).character_spell)
            if (auto const id = static_cast<std::uint32_t>(row.spell_id); row.disabled == aside && !talents.rank_of(id, class_of(m, who)))
                if (auto const* const other = spell_of(m, id); other != nullptr && is_a_later_rank(*other, *spell_of(m, spell)))
                    into.push_back(id);
    };
    for (auto const spell : out.gone)
        later(spell, false, out.aside);
    for (std::size_t i = 0, own = out.come.size(); i < own; ++i)
        later(out.come.at(i), true, out.come);
    return out;
}

// What of this spell does nothing here; empty: it all does.
std::string unmade(MapCopy const& m, gamedata::Spell const& spell)
{
    if (!spells::is_passive(spell) && !spells::has_effect(spell, spell_effect::learn))
        return not_done_here(spell, m.shared().version, false, true, m.shared().tables.get());
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const effect = spell.effect.at(i);
        if (effect == 0 || effect == spell_effect::learn)
            continue;
        if (!puts_an_aura(effect))
            return std::format("nothing does its effect {} yet", effect);
        auto const kind = spell.effect_aura.at(i);
        std::vector<cm::stats::Contribution> lines;
        std::vector<cm::stats::SkillBonus> skills;
        cm::stats::AuraEffect const aura{.spell = spell.id, .effect = static_cast<std::uint8_t>(i), .type = kind, .misc = spell.effect_misc_value.at(i),
            .misc_b = spell.effect_misc_value_b.at(i), .amount = 1};
        bool const changes_spells = kind == aura_kind::modifies || kind == aura_kind::modifies_a_part;
        if (changes_spells && magic(m)->masks.of(spell, i) == spells::ClassMask{})
            return "which spells it changes is not known";
        if (!changes_spells && !is_handled(m.shared().version, kind) && !cm::stats::raise_skill(aura, skills) &&
            !cm::stats::aura_lines(m.shared().version, aura, {cm::stats::Source::Kind::passive, spell.id}, lines))
            if (auto why = not_set_off_here(spell, i, m.shared().version, m.shared().tables.get()); !why.empty())
                return why;
    }
    return {};
}

void say_unmade(MapCopy& m, std::vector<std::uint32_t> const& come)
{
    auto& said = m.registry().ctx().emplace<Unmade>().said;
    for (auto const id : come)
        if (auto const* const spell = spell_of(m, id); spell != nullptr && !std::ranges::contains(said, id))
            if (auto const why = unmade(m, *spell); !why.empty())
            {
                said.push_back(id);
                m.shared().log.info("the talent or glyph {} ({}) is learned, but {}", id, spell->name, why);
            }
}

void show(MapCopy& m, entt::entity who)
{
    m.set(who, Field::PLAYER_CHARACTER_POINTS1, points_left(m, who), m.by(who));
    if (client::before(Expansion::wotlk))
        return;
    auto const& rows = rows_of(m, who);
    m.set(who, Field::PLAYER_GLYPHS_ENABLED, talents::open_sockets(level_of(m, who)), m.by(who));
    std::array<std::uint32_t, talents::sockets> glyphs{};
    for (auto const& row : rows.character_glyph)
        if (row.spec == set_in_use(rows) && row.glyph_slot >= 0 && static_cast<std::size_t>(row.glyph_slot) < glyphs.size())
            glyphs.at(static_cast<std::size_t>(row.glyph_slot)) = static_cast<std::uint32_t>(row.glyph_id);
    for (std::size_t i = 0; i < glyphs.size(); ++i)
    {
        m.set(who, Field::PLAYER_FIELD_GLYPHS_1, glyphs.at(i), m.by(who), static_cast<std::uint16_t>(i));
        auto const* const socket = magic(m) == nullptr ? nullptr : magic(m)->talents.socket(i);
        m.set(who, Field::PLAYER_FIELD_GLYPH_SLOTS_1, socket == nullptr ? 0 : socket->id, m.by(who), static_cast<std::uint16_t>(i));
    }
}

void tell(MapCopy const& m, entt::entity who)
{
    if (auto const body = talents_told(m.registry().get<Character>(who)))
        m.send(who, Opcode::SMSG_TALENT_UPDATE, *body);
}

// Its rows changed: its book follows, its client is told.
void follow(MapCopy& m, entt::entity who, std::vector<std::uint32_t> const& before)
{
    auto const change = between(m, who, before, given(m, who));
    change_book(m, who, change);
    say_unmade(m, change.come);
    show(m, who);
    tell(m, who);
}

void learn_all(MapCopy& m, entt::entity who, std::span<const client::TalentWanted> wanted)
{
    auto const* const known = magic(m);
    if (known == nullptr)
        return;
    auto const before = given(m, who);
    auto& rows = rows_of(m, who);
    auto const set = set_in_use(rows);
    auto const knows_a_rank = [&](std::uint32_t spell) { // one a better took the place of counts
        return std::ranges::any_of(rows.character_spell, [&](auto const& row) { return !row.disabled && row.spell_id == static_cast<std::int32_t>(spell); });
    };
    for (auto const& one : wanted)
    {
        if (one.rank >= talents::points_a_tier) // it does not fit in a rank either
            continue;
        Rank const rank{one.talent, static_cast<std::uint8_t>(one.rank)};
        if (talents::check(known->talents, class_of(m, who), learned(rows, set), talents::points_at(level_of(m, who)), rank, knows_a_rank) == talents::Refusal::none)
            write_rank(rows, set, rank);
    }
    follow(m, who, before); // though nothing was: in 3.3.5a its client asks for no other before it is told
}

void on_learn(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const wanted = client::read_learn_talent(packet.body))
        learn_all(m, who, std::array{*wanted});
}

void on_learn_several(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const wanted = client::read_learn_talents(packet.body))
        learn_all(m, who, *wanted);
}

void on_remove_glyph(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const socket = client::read_remove_glyph(packet.body); socket && magic(m) != nullptr)
        put_glyph(m, who, 0, *socket);
}

// .resettalents
void on_forget(MapCopy& m, entt::entity who, Arguments& /*words*/)
{
    if (magic(m) == nullptr)
        return system_line(m, who, "The talents are in the client's data, which are not here: cm extract.");
    forget_talents(m, who);
    system_line(m, who, std::format("You have {} points for your talents.", points_left(m, who)));
}

// .talentsets 2
void on_sets(MapCopy& m, entt::entity who, Arguments& words)
{
    if (client::before(Expansion::wotlk))
        return system_line(m, who, "There is but one set of talents in this version.");
    if (magic(m) == nullptr)
        return system_line(m, who, "The talents are in the client's data, which are not here: cm extract.");
    auto const count = words.number<std::uint32_t>();
    if (!count || !words.rest().empty() || *count < 1 || *count > talents::most_specs)
        return system_line(m, who, ".talentsets 1 or 2: how many sets of talents you have");
    give_sets(m, who, static_cast<std::uint8_t>(*count));
    system_line(m, who, *count == 1 ? "You have one set of talents." : "You have two sets of talents.");
}

bool overspent(MapCopy const& m, entt::entity who, std::int16_t set)
{
    return talents::spent(learned(rows_of(m, who), set)) > talents::points_at(level_of(m, who));
}

// What its level does not allow any more goes from its rows.
void bound(MapCopy& m, entt::entity who)
{
    auto& rows = rows_of(m, who);
    for (std::int16_t set = 0; set < talents::most_specs; ++set)
        if (overspent(m, who, set))
            std::erase_if(rows.character_talent, [set](auto const& row) { return row.spec == set; });
    auto const open = talents::open_sockets(level_of(m, who));
    std::erase_if(rows.character_glyph, [open](auto const& row) {
        return row.glyph_slot < 0 || static_cast<std::size_t>(row.glyph_slot) >= talents::sockets || (open >> row.glyph_slot & 1U) == 0;
    });
}

// Its book as its rows say, before anything is made of it: its client was told nothing yet.
void enter(MapCopy& m, entt::entity who)
{
    auto const* const known = magic(m);
    if (known == nullptr)
        return show(m, who);
    auto& rows = rows_of(m, who);
    auto const class_id = class_of(m, who);
    auto const& talents = known->talents;
    auto const wrong = std::erase_if(rows.character_talent, [&](auto const& row) {
        auto const* const talent = talents.talents.find(static_cast<std::uint32_t>(row.talent_id));
        return talent == nullptr || !talents.is_for(*talent, class_id) || row.talent_rank >= talent->ranks();
    });
    if (wrong != 0)
        m.shared().log.info("{} talents of the character {} are none of its class: they are gone", wrong, m.ref(who).guid);
    if (rows.character_sheet)
    {
        auto& sheet = *rows.character_sheet;
        sheet.spec_count = std::clamp<std::int16_t>(sheet.spec_count, 1, client::since(Expansion::wotlk) ? talents::most_specs : 1);
        sheet.active_spec = std::clamp<std::int16_t>(sheet.active_spec, 0, static_cast<std::int16_t>(sheet.spec_count - 1));
    }
    // A spell of a talent it was taught otherwise is the talent.
    auto const set = set_in_use(rows);
    for (auto const& row : rows.character_spell)
        if (auto const rank = row.disabled ? std::nullopt : talents.rank_of(static_cast<std::uint32_t>(row.spell_id), class_id))
            if (auto const has = learned(rows, set); std::ranges::none_of(has, [&](Rank const& one) { return one.talent == rank->talent && one.rank >= rank->rank; }))
                write_rank(rows, set, *rank);
    bound(m, who);
    auto gives = given(m, who);
    if (client::since(Expansion::wotlk) && level_of(m, who) >= talents::both_specs_level)
        std::ranges::copy_if(both_ways, std::back_inserter(gives), [&](std::uint32_t spell) { return spell_of(m, spell) != nullptr; });
    sort_out(gives);
    std::erase_if(rows.character_spell, [&](auto const& row) {
        auto const id = static_cast<std::uint32_t>(row.spell_id);
        return !std::ranges::binary_search(gives, id) &&
               (talents.rank_of(id, class_id) || std::ranges::contains(talents.glyphs.rows(), id, &talents::Glyph::spell));
    });
    for (auto const spell : gives)
    {
        auto const at = std::ranges::find(rows.character_spell, static_cast<std::int32_t>(spell), &gen::CharacterSpellRow::spell_id);
        if (at != rows.character_spell.end())
            at->disabled = false;
        else if (rows.character_spell.size() < gen::character_spell_domain.max_rows)
            rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(spell), .active = true, .disabled = false});
    }
    say_unmade(m, gives);
    show(m, who);
}

// With both sets or one, it knows how to go from one to the other from this level on.
void both_ways_at_level(MapCopy& m, entt::entity who)
{
    if (client::before(Expansion::wotlk))
        return;
    BookChange change;
    auto& to = level_of(m, who) >= talents::both_specs_level ? change.come : change.gone;
    to.assign(both_ways.begin(), both_ways.end());
    change_book(m, who, change);
}

} // namespace

std::uint32_t points_left(MapCopy const& m, entt::entity who)
{
    auto const& rows = rows_of(m, who);
    auto const all = talents::points_at(level_of(m, who));
    return all - std::min(all, talents::spent(learned(rows, set_in_use(rows))));
}

bool learn_talent_spell(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const known = magic(m);
    auto const rank = known == nullptr ? std::nullopt : known->talents.rank_of(spell, class_of(m, who));
    if (!rank)
        return false;
    auto& rows = rows_of(m, who);
    auto const set = set_in_use(rows);
    auto const has = learned(rows, set);
    if (std::ranges::any_of(has, [&](Rank const& one) { return one.talent == rank->talent && one.rank >= rank->rank; }))
        return false;
    auto const before = given(m, who);
    write_rank(rows, set, *rank);
    follow(m, who, before);
    return true;
}

bool forget_talent_spell(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const known = magic(m);
    auto const rank = known == nullptr ? std::nullopt : known->talents.rank_of(spell, class_of(m, who));
    if (!rank)
        return false;
    auto const before = given(m, who);
    auto& rows = rows_of(m, who);
    auto const gone = std::erase_if(rows.character_talent, [&, set = set_in_use(rows)](auto const& row) {
        return row.spec == set && row.talent_id == static_cast<std::int32_t>(rank->talent) && row.talent_rank == rank->rank;
    });
    if (gone == 0)
        return false;
    follow(m, who, before);
    return true;
}

void forget_talents(MapCopy& m, entt::entity who)
{
    if (magic(m) == nullptr)
        return;
    auto const before = given(m, who);
    auto& rows = rows_of(m, who);
    std::erase_if(rows.character_talent, [set = set_in_use(rows)](auto const& row) { return row.spec == set; });
    follow(m, who, before);
}

void talents_at_level(MapCopy& m, entt::entity who)
{
    if (magic(m) == nullptr)
        return show(m, who);
    auto const before = given(m, who);
    bound(m, who);
    both_ways_at_level(m, who);
    follow(m, who, before);
}

std::uint8_t sets_of_talents(MapCopy const& m, entt::entity who)
{
    auto const& sheet = rows_of(m, who).character_sheet;
    return sheet ? static_cast<std::uint8_t>(std::clamp<std::int16_t>(sheet->spec_count, 1, talents::most_specs)) : std::uint8_t{1};
}

void give_sets(MapCopy& m, entt::entity who, std::uint8_t count)
{
    auto& rows = rows_of(m, who);
    if (client::before(Expansion::wotlk) || magic(m) == nullptr || !rows.character_sheet || count < 1 || count > talents::most_specs ||
        count == sets_of_talents(m, who))
        return;
    if (count == 1)
    {
        use_set(m, who, 0);
        auto const second = [](auto const& row) { return row.spec > 0; };
        std::erase_if(rows.character_talent, second);
        std::erase_if(rows.character_glyph, second);
        std::erase_if(rows.character_action, second);
    }
    else // the bar of the first, no talent, no glyph
        for (std::size_t i = 0, all = rows.character_action.size(); i < all; ++i)
            if (auto row = rows.character_action.at(i); row.spec == 0)
            {
                row.spec = 1;
                rows.character_action.push_back(row);
            }
    rows.character_sheet->spec_count = count;
    tell(m, who);
}

void use_set(MapCopy& m, entt::entity who, std::uint8_t set)
{
    auto& rows = rows_of(m, who);
    if (magic(m) == nullptr || !rows.character_sheet || set >= sets_of_talents(m, who) || set == set_in_use(rows))
        return;
    auto const bar = [&](cm::expected<Bytes, std::string> const& body) {
        if (body)
            m.send(who, Opcode::SMSG_ACTION_BUTTONS, *body);
    };
    // Emptied first: else its client would take out of the new bar each spell that goes.
    bar(client::write_action_buttons_away());
    auto const before = given(m, who);
    rows.character_sheet->active_spec = set;
    follow(m, who, before);
    bar(client::write_action_buttons(bar_of(rows), client::BarTold::other_talents));
    auto const power = power_kind(m, who);
    change_power(m, who, power, -std::int64_t{power_now(m, who, power)}); // it begins again from nothing
}

spells::Refusal glyph_refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t socket)
{
    using spells::CastResult;
    for (std::size_t i = 0; i < 3; ++i)
    {
        if (spell.effect.at(i) != spell_effect::glyph)
            continue;
        auto const& talents = magic(m)->talents;
        auto const* const glyph = talents.glyphs.find(static_cast<std::uint32_t>(spell.effect_misc_value.at(i)));
        auto const* const place = socket < talents::sockets ? talents.socket(socket) : nullptr;
        if (glyph == nullptr)
            return {CastResult::invalid_glyph};
        if (place == nullptr || (talents::open_sockets(level_of(m, who)) >> socket & 1U) == 0)
            return {CastResult::glyph_socket_locked};
        if (place->kind != glyph->kind)
            return {CastResult::invalid_glyph};
        auto const& rows = rows_of(m, who);
        if (std::ranges::any_of(rows.character_glyph,
                [&](auto const& row) { return row.spec == set_in_use(rows) && row.glyph_id == static_cast<std::int32_t>(glyph->id); }))
            return {CastResult::unique_glyph};
    }
    return {};
}

void put_glyph(MapCopy& m, entt::entity who, std::uint32_t glyph, std::uint32_t socket)
{
    if (magic(m) == nullptr || client::before(Expansion::wotlk) || socket >= talents::sockets)
        return;
    auto& rows = rows_of(m, who);
    gen::CharacterGlyphRow const row{
        .spec = set_in_use(rows), .glyph_slot = static_cast<std::int16_t>(socket), .glyph_id = static_cast<std::int32_t>(glyph)};
    auto const before = given(m, who);
    auto const gone = std::erase_if(rows.character_glyph, [&](auto const& other) { return other.key() == row.key(); });
    if (glyph == 0 && gone == 0)
        return;
    if (glyph != 0)
        rows.character_glyph.push_back(row);
    follow(m, who, before);
}

void talents(Subjects& to)
{
    to.packet(Opcode::CMSG_LEARN_TALENT, &on_learn);
    to.packet(Opcode::CMSG_LEARN_TALENT_GROUP, &on_learn_several);
    to.packet(Opcode::CMSG_REMOVE_GLYPH, &on_remove_glyph);
    to.command({"resettalents", &on_forget});
    to.command({"talentsets", &on_sets});
    to.enters(&enter);
}

} // namespace cm::map::world
