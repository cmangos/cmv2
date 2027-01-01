// SPDX-License-Identifier: MIT
#include "map/world/Situation.h"

#include "game/items/Kinds.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Bodies.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Controls.h"
#include "map/world/ComboPoints.h"
#include "map/world/Death.h"
#include "map/world/Dispels.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Groups.h"
#include "map/world/Items.h"
#include "map/world/Moves.h"
#include "map/world/Objects.h"
#include "map/world/Reaching.h"
#include "map/world/Reputation.h"
#include "map/world/Runes.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace cm::map::world
{

namespace f = client::move_flag;
using client::Field;
using link::Expansion;

namespace
{

namespace kind // Spell::effect_aura
{
constexpr std::uint16_t possessed = 2;
constexpr std::uint16_t confused = 5;
constexpr std::uint16_t charmed = 6;
constexpr std::uint16_t fears = 7;
constexpr std::uint16_t stunned = 12;
constexpr std::uint16_t stealth = 16;
constexpr std::uint16_t pacified = 25;
constexpr std::uint16_t silenced = 27;
constexpr std::uint16_t pacified_and_silenced = 60;
constexpr std::uint16_t charmed_around = 177;
constexpr std::uint16_t any_state = 262; // of its caster and of its target, for the spells it is for
constexpr std::uint16_t any_form = 275;
} // namespace kind

constexpr std::uint32_t walks = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::falling_far;
constexpr std::uint32_t on_a_flight = 0x00100000; // UNIT_FIELD_FLAGS

class HasAuras final : public spells::Auras
{
public:
    HasAuras(MapCopy const& m, entt::entity who) : m_map(m), m_who(who) {}
    [[nodiscard]] bool has(std::uint32_t spell) const override
    {
        return has_aura(m_map, m_who, spell) ||
               std::ranges::any_of(companions(m_map).meant_by(spell), [&](std::uint32_t one) { return has_aura(m_map, m_who, one); });
    }
    // A corpse has none, and other fields at this place.
    [[nodiscard]] std::uint32_t states() const override { return m_map.registry().all_of<Player>(m_who) ? m_map.get(m_who, Field::UNIT_FIELD_AURASTATE) : 0; }

private:
    MapCopy const& m_map;
    entt::entity m_who;
};

// Neither in the bank nor in the window of a trade.
bool at_hand(items::Holdings const& all, items::Held const& item)
{
    return item.placed && !item.shown && !all.of_bank(item.place);
}

class Things final : public spells::Belongings
{
public:
    Things(MapCopy& m, entt::entity who) : m_all(holdings(m, who))
    {
        constexpr std::uint8_t main_hand = 15; // then the other one, and what shoots
        auto const disarmed = static_cast<std::uint32_t>(disarmed_hands(m, who)) << main_hand;
        for (auto const& one : world::worn(m, who).items)
            if (!one.broken && one.item != nullptr && one.slot < visible_slots && (disarmed >> one.slot & 1U) == 0)
                m_worn.push_back({.slot = one.slot, .item_class = one.item->item_class, .subclass = one.item->item_subclass});
        for (auto const& item : m_all.items())
            if (auto const card = at_hand(m_all, item) ? m.shared().tables->item_cards(m.shared().version)->find(item.kind->entry) : std::nullopt;
                card && card->numbers.totem_category != 0)
                if (auto const* const tool = magic(m)->spells.totem_categories.find(card->numbers.totem_category))
                    m_tools.push_back(*tool);
    }
    [[nodiscard]] std::uint32_t count(std::uint32_t item) const override
    {
        std::uint32_t out = 0;
        for (auto const& one : m_all.items())
            if (one.kind->entry == item && at_hand(m_all, one))
                out += one.count;
        return out;
    }
    [[nodiscard]] bool has_tool(std::uint32_t type, std::uint32_t mask) const override
    {
        return std::ranges::any_of(m_tools, [&](auto const& tool) { return tool.type == type && (tool.mask & mask) == mask; });
    }
    [[nodiscard]] std::span<const spells::Equipped> worn() const override { return m_worn; }

private:
    items::Holdings m_all;
    std::vector<spells::Equipped> m_worn;
    std::vector<gamedata::TotemCategory> m_tools;
};

// The weapon it shoots or throws with.
struct Launcher
{
    link::msg::gen::ItemRow const* row = nullptr;
    gamedata::ItemCard card;
    [[nodiscard]] bool is_thrown() const noexcept { return card.numbers.item_subclass == 16; }
    [[nodiscard]] bool is_loaded() const noexcept // a bow, a gun, a crossbow
    {
        auto const its = card.numbers.item_subclass;
        return its == 2 || its == 3 || its == 18;
    }
};
std::optional<Launcher> launcher(MapCopy const& m, entt::entity who)
{
    constexpr std::uint8_t ranged = 17;
    auto const& rows = m.registry().get<Character>(who).rows.item;
    auto const at = std::ranges::find_if(rows, [](auto const& row) { return row.container == 0 && row.slot == ranged; });
    if (at == rows.end())
        return std::nullopt;
    auto const card = m.shared().tables->item_cards(m.shared().version)->find(static_cast<std::uint32_t>(at->entry));
    if (!card || card->numbers.item_class != items::item_class::weapon)
        return std::nullopt;
    return Launcher{.row = &*at, .card = *card};
}

// Whether it has what that takes.
struct Shooting
{
    bool loaded = true;
    float range = 100; // of its weapon, in hundredths
};
Shooting shooting(MapCopy& m, entt::entity who)
{
    constexpr std::uint32_t gun = 3;
    constexpr std::uint8_t arrow = 2; // subclasses of what is shot
    constexpr std::uint8_t bullet = 3;
    auto const with = launcher(m, who);
    if (!with)
        return {};
    Shooting out;
    if (with->card.numbers.ranged_mod_range > 0)
        out.range = with->card.numbers.ranged_mod_range;
    if (!with->is_loaded())
        return out; // a wand, what is thrown
    auto const* const ammunition = worn(m, who).ammunition;
    out.loaded = ammunition != nullptr && ammunition->item_class == items::item_class::projectile &&
                 ammunition->item_subclass == (with->card.numbers.item_subclass == gun ? bullet : arrow);
    return out;
}

// One arrow, one bullet; one of what is thrown, where they are a stack.
bool use_up_a_shot(MapCopy& m, entt::entity who, Deal& deal)
{
    auto const with = launcher(m, who);
    if (!with)
        return true;
    if (with->is_thrown())
    {
        if (with->card.numbers.stackable > 1)
            deal.losses.push_back({.item = static_cast<std::uint64_t>(with->row->item_id), .count = 1});
        return true;
    }
    if (!with->is_loaded())
        return true;
    auto const all = holdings(m, who);
    auto const entry = m.get(who, Field::PLAYER_AMMO_ID);
    auto const at = std::ranges::find_if(all.items(), [&](auto const& item) { return item.kind->entry == entry && at_hand(all, item); });
    if (entry == 0 || at == all.items().end())
        return false;
    deal.losses.push_back({.item = at->id, .count = 1});
    return true;
}

float distance(float x, float y, float z)
{
    return std::sqrt((x * x) + (y * y) + (z * z));
}

// Half of what is around `of`, on the side it is turned to.
bool is_in_front(Place const& of, Place const& what)
{
    auto const angle = std::atan2(what.y - of.y, what.x - of.x) - of.orientation;
    return std::cos(angle) >= 0;
}

spells::TargetState target_state(MapCopy const& m, entt::entity who, entt::entity on, gamedata::Spell const& spell)
{
    auto const& r = m.registry();
    auto const& here = m.place(who);
    auto const& there = m.place(on);
    spells::TargetState out;
    bool const itself = who == on;
    auto const* const other = r.try_get<Player>(on);
    auto const* const corpse = r.try_get<Corpse>(on);
    out.aimed.itself = itself;
    // By its side alone, dead or not: that it is dead has its own sentence.
    out.aimed.attackable = may_strike(m, who, on);
    out.aimed.helpable = !out.aimed.attackable && (other != nullptr ? other->side : corpse->side) == r.get<Player>(who).side;
    out.aimed.in_party = itself || same_subgroup(m, who, on);
    out.aimed.in_raid = itself || same_group(m, who, on);
    out.aimed.alive = other != nullptr && life_of(m, on) == Life::alive;
    out.level = other != nullptr ? m.get(on, Field::UNIT_FIELD_LEVEL) : 1;
    out.player = true; // or what is left of one
    out.in_combat = other != nullptr && in_combat(m, on);
    out.on_taxi = other != nullptr && (m.get(on, Field::UNIT_FIELD_FLAGS) & on_a_flight) != 0;
    out.seen = itself || contains(r.get<Sight>(who).seen, m.ref(on).guid);
    out.in_sight = itself || in_line_of_sight(m, here, there);
    out.in_front = itself || is_in_front(here, there);
    out.behind = itself || !is_in_front(there, here);
    if (std::ranges::any_of(spell.effect, takes_auras_away))
        out.to_dispel = would_take_away(m, who, on, spell);
    out.better_aura = other != nullptr && has_a_better(m, on, spell, m.ref(who).guid);
    out.distance = distance(here.x - there.x, here.y - there.y, here.z - there.z);
    out.aim.friendly = out.aimed.helpable;
    out.aim.target_is_player = out.player;
    auto const runs = [&](entt::entity one) {
        auto const flags = r.get<Motion>(one).last.flags;
        return (flags & (f::forward | f::strafe_left | f::strafe_right)) != 0 && (flags & f::walk) == 0;
    };
    out.aim.both_run = !itself && r.all_of<Motion>(on) && runs(who) && runs(on);
    auto const reach = [&](entt::entity one) { return std::bit_cast<float>(m.get(one, Field::UNIT_FIELD_COMBATREACH)); };
    out.aim.caster_reach = reach(who);
    out.aim.target_reach = other != nullptr ? reach(on) : out.aim.caster_reach;
    return out;
}

struct FacingUnknown // said in the log: of the map
{
};

// Of a later client, for the first one.
std::uint8_t facing_of(MapCopy& m, gamedata::Spell const& spell)
{
    if (m.shared().version != Expansion::classic)
        return 0; // its own row says it
    auto const* const later = m.shared().tables->magic(Expansion::tbc);
    if (later == nullptr)
    {
        if (auto& said = m.registry().ctx(); said.find<FacingUnknown>() == nullptr)
        {
            said.emplace<FacingUnknown>();
            m.shared().log.info("the client's data of 2.4.3 are not there, which say what 1.12.1's do not: no spell is refused for not facing its target");
        }
        return 0;
    }
    auto const* const same = later->spells.client.find(spell.id);
    return same == nullptr ? std::uint8_t{0} : same->facing_caster_flags;
}

} // namespace

spells::Caster caster_of(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    auto const& known = *magic(m);
    auto const& identity = m.registry().get<Character>(who).identity;
    spells::Caster out;
    std::optional<std::uint32_t> skill;
    if (auto const from = spells::skill_of(known.spells, spell.id, identity.race, identity.class_id); from && known.skills.is_profession(*from))
        skill = skill_value(m, who, *from);
    out.level = spells::spell_level(spell, level_of(m, who), skill);
    if (auto const* const stats = stats_of(m, who))
    {
        out.cast_speed = stats->cast_time_factor;
        out.ranged_attack_ms = stats->attacks[cm::stats::attack::ranged].time_ms;
        constexpr std::uint8_t with_a_weapon = 3; // Spell::defense_type. A wand takes its half second whatever its haste (measured)
        if (auto const written = armed(m, who).hands[cm::stats::attack::ranged].written_ms; written != 0 && spell.defense_type == with_a_weapon)
            out.ranged_speed = static_cast<float>(out.ranged_attack_ms) / static_cast<float>(written);
    }
    out.modifiers = modifiers_of(m, who);
    return out;
}

bool in_line_of_sight(MapCopy const& m, Place const& from, Place const& to)
{
    // From eyes to eyes, whoever they are: the size of a player is not known here.
    constexpr double eyes = 2;
    auto const eyes_of = [](Place const& at) { return terrain::Vec{static_cast<double>(at.x), static_cast<double>(at.y), static_cast<double>(at.z) + eyes}; };
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    return (terrain == nullptr || terrain->sees(m.key().map, eyes_of(from), eyes_of(to))) && !an_object_hides(m, eyes_of(from), eyes_of(to));
}

spells::Powers powers_of(MapCopy const& m, entt::entity who)
{
    spells::Powers out;
    out.health = m.get(who, Field::UNIT_FIELD_HEALTH);
    out.base_health = m.get(who, Field::UNIT_FIELD_BASE_HEALTH);
    out.base_mana = m.get(who, Field::UNIT_FIELD_BASE_MANA);
    for (std::uint8_t power = 0; power < out.now.size(); ++power)
        out.now.at(power) = power_now(m, who, power);
    return out;
}

// By the client's own rule. In a building, a flag of the group one stands in (a court, a balcony have it): not the same one in 3.3.5a. On the ground there,
// a few areas say it.
std::optional<bool> is_outdoors(MapCopy const& m, entt::entity who)
{
    constexpr std::uint32_t in_the_open = 0x8000;
    constexpr std::uint32_t in_the_open_since_wotlk = 0x8;
    constexpr std::uint32_t area_outdoors = 0x04000000;
    constexpr std::uint32_t area_indoors = 0x02000000;
    auto const& shared = m.shared();
    auto const* const terrain = shared.tables->terrain(shared.version);
    if (terrain == nullptr)
        return std::nullopt;
    auto const& here = m.place(who);
    auto const at = terrain->at(m.key().map, here.x, here.y, here.z);
    bool const wotlk = shared.version >= Expansion::wotlk;
    if (at.room)
        return (*at.room & (wotlk ? in_the_open_since_wotlk : in_the_open)) != 0;
    if (at.building || at.ground == terrain::Ground::building || at.ground == terrain::Ground::none)
        return std::nullopt;
    if (auto const* const area = wotlk ? shared.tables->areas(shared.version).find(at.area) : nullptr; area != nullptr)
        return (area->flags & area_outdoors) != 0 || (area->flags & area_indoors) == 0;
    return true;
}

std::optional<client::Ammunition> what_it_shoots(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    if ((spell.attributes & spells::attribute::ranged_slot) == 0 || !items_known(m.shared()))
        return std::nullopt;
    auto const with = launcher(m, who);
    if (!with || (!with->is_thrown() && !with->is_loaded()))
        return std::nullopt;
    auto const shown = with->is_thrown() ? std::optional{with->card} : m.shared().tables->item_cards(m.shared().version)->find(m.get(who, Field::PLAYER_AMMO_ID));
    if (!shown)
        return std::nullopt;
    return client::Ammunition{.display = shown->numbers.display_id, .inventory_type = shown->numbers.inventory_type};
}

bool use_up(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Deal& deal)
{
    if (!items_known(m.shared()) || (spell.attributes_ex_f & spells::attribute_ex_f::takes_nothing) != 0)
        return true;
    if ((spell.attributes & spells::attribute::ranged_slot) != 0 && !use_up_a_shot(m, who, deal))
        return false;
    std::optional<items::Holdings> all;
    for (std::size_t i = 0; i < spell.reagent.size(); ++i)
    {
        if (spell.reagent.at(i) <= 0 || spell.reagent_count.at(i) <= 0)
            continue;
        if (!all)
            all.emplace(holdings(m, who));
        auto left = static_cast<std::uint32_t>(spell.reagent_count.at(i));
        for (auto const& item : all->items())
        {
            if (left == 0)
                break;
            if (item.kind->entry != static_cast<std::uint32_t>(spell.reagent.at(i)) || !at_hand(*all, item))
                continue;
            // The item that casts it may be one of them: what goes with the cast is not there twice.
            auto const gone = std::ranges::find(deal.losses, item.id, &Deal::Loss::item);
            auto const there = item.count - (gone == deal.losses.end() ? 0U : std::min(gone->count, item.count));
            auto const taken = std::min(left, there);
            if (taken == 0)
                continue;
            if (gone == deal.losses.end())
                deal.losses.push_back({.item = item.id, .count = taken});
            else
                gone->count += taken;
            left -= taken;
        }
        if (left != 0)
            return false;
    }
    return true;
}

Situation::~Situation() = default;

Situation::Situation(MapCopy& m, entt::entity who, gamedata::Spell const& spell, entt::entity on, client::SpellTargets const& targets)
    : caster(caster_of(m, who, spell)), m_own(std::make_unique<HasAuras>(m, who))
{
    auto const& r = m.registry();
    auto const flags = r.get<Motion>(who).last.flags;
    auto const* const cast = r.try_get<Cast>(who);
    state.known = knows(m, who, spell.id);
    state.casting = cast != nullptr && !cast->channels;
    state.alive = life_of(m, who) == Life::alive;
    state.standing = stand_state(m, who) == 0;
    state.in_combat = in_combat(m, who);
    state.form = r.get<Auras>(who).form;
    state.class_id = r.get<Character>(who).identity.class_id;
    state.combo_points = combo_points(m, who, on == who ? entt::entity{entt::null} : on) != 0; // of a spell for itself: on whomever they are
    state.moving = (flags & (m.shared().version == Expansion::classic ? walks : walks | f::ascending | f::descending)) != 0;
    state.swimming = (flags & f::swimming) != 0;
    state.on_taxi = (m.get(who, Field::UNIT_FIELD_FLAGS) & on_a_flight) != 0;
    state.mounted = state.on_taxi || m.get(who, Field::UNIT_FIELD_MOUNTDISPLAYID) != 0;
    state.powers = powers_of(m, who);
    if (auto const runes = runes_of(m, who))
        state.runes = *runes;
    state.auras = m_own.get();
    look_at_what_holds_it(m, who, spell);
    look_at_the_place(m, who, spell, targets);

    float weapon_range = 100;
    if (items_known(m.shared()))
    {
        bool const shoots = (spell.attributes & spells::attribute::ranged_slot) != 0;
        if (shoots)
        {
            auto const with = shooting(m, who);
            state.ammunition = with.loaded;
            weapon_range = with.range;
        }
        // To look at all it has takes a while: for those that ask something of it.
        if (shoots || spell.equipped_item_class >= 0 || spell.totem != decltype(spell.totem){} || spell.required_totem_category != decltype(spell.required_totem_category){} ||
            std::ranges::any_of(spell.reagent, [](auto const item) { return item > 0; }))
            m_things = std::make_unique<Things>(m, who);
        state.belongings = m_things.get();
    }
    if (on != entt::null)
    {
        target = target_state(m, who, on, spell);
        m_its = std::make_unique<HasAuras>(m, on);
        target->auras = m_its.get();
        target->aim.ranged_weapon = weapon_range;
        request.target = &*target;
    }
    request.early_ms = static_cast<std::uint32_t>(time_of(m, rules::Rule::cast_early).count());
    request.facing_caster_flags = facing_of(m, spell);
}

void Situation::look_at_what_holds_it(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    auto const look = [&](gamedata::Spell const& its, std::size_t i) {
        bool holds = true;
        switch (its.effect_aura.at(i))
        {
        case kind::possessed:
        case kind::charmed:
        case kind::charmed_around: state.charmed = true; break;
        case kind::stunned: state.stunned = true; break;
        case kind::pacified: state.pacified = true; break;
        case kind::silenced: state.silenced = true; break;
        case kind::pacified_and_silenced: state.pacified = state.silenced = true; break;
        case kind::fears: state.fleeing = true; break;
        case kind::confused: state.confused = true; break;
        default: holds = false; break;
        }
        if (holds)
            m_holds.push_back({.spell = &its, .effect = static_cast<std::uint8_t>(i)});
        else if (its.effect_aura.at(i) == kind::stealth)
            state.stealthed = true;
        else if (its.effect_aura.at(i) == kind::any_state)
            state.any_state = state.any_state || magic(m)->masks.aims_at(its, i, spell);
        else if (its.effect_aura.at(i) == kind::any_form)
            state.any_form = state.any_form || magic(m)->masks.aims_at(its, i, spell);
    };
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const its = spell_of(m, aura.spell); its != nullptr && acts(m, who, aura, *its))
            for (std::size_t i = 0; i < its->effect_aura.size(); ++i)
                if ((aura.effects >> i & 1U) != 0)
                    look(*its, i);
    state.holds = m_holds;
}

void Situation::look_at_the_place(MapCopy& m, entt::entity who, gamedata::Spell const& spell, client::SpellTargets const& targets)
{
    auto const& here = m.place(who);
    if ((spell.attributes & (spells::attribute::indoors | spells::attribute::outdoors)) != 0)
        state.outdoors = is_outdoors(m, who);
    if (spell.min_faction != 0)
        state.reputation = static_cast<std::uint8_t>(faction_rank(m, who, spell.min_faction));
    if (auto const* const terrain = m.shared().tables->terrain(m.shared().version);
        terrain != nullptr && spell.required_areas > 0 && m.shared().version == Expansion::tbc)
        if (auto const at = terrain->at(m.key().map, here.x, here.y, here.z); at.area != 0)
            if (auto const asked = static_cast<std::uint32_t>(spell.required_areas); at.area != asked && at.zone != asked)
                state.area_needed = asked;
    auto const at = aimed_at(m, targets);
    if (!at)
        return;
    request.place_distance = distance(here.x - at->x, here.y - at->y, here.z - at->z);
    request.place_in_sight = in_line_of_sight(m, here, {at->x, at->y, at->z, 0});
}

} // namespace cm::map::world
