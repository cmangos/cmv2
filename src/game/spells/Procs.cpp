// SPDX-License-Identifier: MIT
#include "game/spells/Procs.h"

#include "game/spells/Attributes.h"

#include <algorithm>
#include <limits>

namespace cm::spells
{

namespace
{

// The bits that only this asks, by the field that has them.
namespace of_attributes
{
constexpr std::uint32_t miss_burns_charge = 0x00000001;
}
namespace of_ex_c
{
constexpr std::uint32_t whatever_is_worn = 0x00000002;
constexpr std::uint32_t not_a_proc = 0x00000200;         // though another spell cast it
constexpr std::uint32_t nothing_for_caster = 0x00010000; // it sets nothing off
constexpr std::uint32_t nothing_for_target = 0x00020000;
constexpr std::uint32_t only_outdoors = 0x00200000;
constexpr std::uint32_t by_procs_too = 0x04000000;
constexpr std::uint32_t only_on_caster = 0x08000000;
} // namespace of_ex_c
namespace of_ex_d
{
constexpr std::uint32_t while_sitting = 0x00080000;
constexpr std::uint32_t no_weapon_procs = 0x00800000;
} // namespace of_ex_d
namespace of_ex_f
{
constexpr std::uint32_t is_weapon_proc = 0x00000080;
}
namespace of_ex_g
{
constexpr std::uint32_t though_nothing_for_target = 0x40000000;
}

constexpr std::uint8_t hunter = 9; // of Spell::spell_class_set
constexpr ClassMask traps{0x0000001C, 0x00002000, 0x00040000};
constexpr std::int8_t weapon_class = 2; // of items
constexpr std::int8_t armour_class = 4;
constexpr std::uint8_t melee_defense = 2; // of Spell::defense_type
constexpr std::uint8_t ranged_defense = 3;
constexpr auto landed = static_cast<std::uint16_t>(proc_on::hit | proc_on::crit);
constexpr auto frequency = static_cast<Op>(26); // of what goes off, in percent: 3.3.5a

struct Sides
{
    std::uint32_t done = 0;
    std::uint32_t taken = 0;
};

Sides sides_of_spell(ProcEvent const& event) noexcept
{
    using namespace proc_event;
    auto const& spell = *event.spell;
    Sides out;
    bool const shot = is_auto_repeat(spell);
    bool const is_ability = (spell.attributes & attribute::ability) != 0;
    if (spell.defense_type == melee_defense)
        out = {deal_melee_ability | (event.hand == ProcEvent::Hand::off ? off_hand : main_hand), take_melee_ability};
    else if (spell.defense_type == ranged_defense)
        out = shot ? Sides{deal_shot, take_shot} : Sides{deal_ranged_ability, take_ranged_ability};
    else if (event.helpful)
        out = is_ability ? Sides{deal_helpful_ability, take_helpful_ability} : Sides{deal_helpful_spell, take_helpful_spell};
    else if (shot) // a wand
        out = {deal_shot, take_shot};
    else
        out = is_ability ? Sides{deal_harmful_ability, take_harmful_ability} : Sides{deal_harmful_spell, take_harmful_spell};
    if (is_set_off_by(hunter, traps, spell))
        out.done |= trap;
    if (is_next_swing(spell))
    {
        out.done |= deal_swing;
        out.taken |= take_swing;
    }
    if ((spell.attributes_ex_c & of_ex_c::nothing_for_caster) != 0)
        out.done = 0;
    return out;
}

Sides sides_of(ProcEvent const& event) noexcept
{
    using namespace proc_event;
    switch (event.kind)
    {
    case ProcEvent::Kind::kill: return {kill, 0};
    case ProcEvent::Kind::death: return {0, death};
    case ProcEvent::Kind::heartbeat: return {heartbeat, 0};
    case ProcEvent::Kind::tick: return {deal_tick, take_tick};
    case ProcEvent::Kind::blow:
    case ProcEvent::Kind::cast: break;
    }
    if (event.spell != nullptr)
        return sides_of_spell(event);
    if (event.hand == ProcEvent::Hand::ranged)
        return {deal_shot, take_shot};
    return {deal_swing | (event.hand == ProcEvent::Hand::off ? off_hand : main_hand), take_swing};
}

// The ticks have one bit for good and bad: the other bits of the aura say which it means.
bool wants_tick(std::uint32_t wanted, std::uint32_t events, ProcEvent const& event) noexcept
{
    using namespace proc_event;
    bool const done = (events & deal_tick) != 0;
    auto const only = done ? deal_tick : take_tick;
    auto const good = done ? deal_helpful_spell | deal_helpful_ability : take_helpful_spell | take_helpful_ability;
    auto const bad = done ? deal_harmful_spell | deal_harmful_ability : take_harmful_spell | take_harmful_ability;
    if ((wanted & ~only) == 0)
        return !event.helpful || (done && event.spell != nullptr && event.spell->spell_class_set != 0);
    return (wanted & (event.helpful ? good : bad)) != 0;
}

bool accepts(ProcLine const& line, ProcEvent const& event) noexcept
{
    if (event.kind == ProcEvent::Kind::cast)
        return (line.on & proc_on::cast) != 0;
    auto const how = static_cast<std::uint16_t>(event.on | (event.absorbed != 0 ? proc_on::absorb : 0U) | (event.blocked != 0 ? proc_on::block : 0U));
    // `empty` alone says nothing of how it lands.
    auto const wanted = (line.on & ~proc_on::empty) != 0 ? line.on : static_cast<std::uint16_t>(line.on | landed);
    if ((how & landed) == 0)
        return (how & wanted) != 0;
    if (event.damage != 0 || event.healed != 0)
        return (how & wanted) != 0;
    if (event.absorbed != 0 || event.blocked != 0) // nothing got through
        return (how & wanted & (proc_on::absorb | proc_on::block)) != 0;
    bool const choosy = line.bits != ClassMask{} && event.spell != nullptr;
    return (choosy || (line.on & proc_on::empty) != 0) && (how & wanted) != 0;
}

std::uint32_t mechanics_of(gamedata::Spell const& spell) noexcept
{
    std::uint32_t out = 0;
    auto const add = [&](std::uint8_t mechanic) { out |= mechanic != 0 && mechanic <= 32 ? 1U << (mechanic - 1U) : 0U; };
    add(spell.mechanic);
    std::ranges::for_each(spell.effect_mechanic, add);
    return out;
}

// What the aura asks to be worn, for what one does oneself.
bool is_worn(gamedata::Spell const& aura, ProcEvent::Hand hand, std::span<const Equipped> worn) noexcept
{
    constexpr std::uint8_t main_slot = 15;
    constexpr std::uint8_t off_slot = 16;
    constexpr std::uint8_t ranged_slot = 17;
    if (aura.equipped_item_class != weapon_class && aura.equipped_item_class != armour_class)
        return true;
    auto const slot = aura.equipped_item_class == armour_class   ? off_slot // a shield
                      : hand == ProcEvent::Hand::main ? main_slot
                      : hand == ProcEvent::Hand::off  ? off_slot
                                                      : ranged_slot;
    auto const mask = static_cast<std::uint32_t>(aura.equipped_item_subclass);
    return std::ranges::any_of(worn, [&](Equipped const& item) {
        return item.slot == slot && item.item_class == static_cast<std::uint8_t>(aura.equipped_item_class) && item.subclass < 32 &&
               (mask == 0 || (mask >> item.subclass & 1U) != 0);
    });
}

// What the aura itself and the spell of the event forbid, whatever the effect.
bool forbidden(gamedata::Spell const& aura, std::uint64_t caster, ProcSide side, ProcEvent const& event, ProcBearer const& self) noexcept
{
    if (self.sitting && (aura.attributes & attribute::while_sitting) == 0 && (aura.attributes_ex_d & of_ex_d::while_sitting) == 0)
        return true;
    if ((aura.attributes_ex_c & of_ex_c::only_outdoors) != 0 && self.outdoors == false)
        return true;
    if ((aura.attributes_ex_c & of_ex_c::only_on_caster) != 0 && caster != self.id)
        return true;
    if (side == ProcSide::done && self.player && (aura.attributes_ex_c & of_ex_c::whatever_is_worn) == 0 && !is_worn(aura, event.hand, self.worn))
        return true;
    if (event.spell == nullptr)
        return false;
    auto const& spell = *event.spell;
    // What puts an aura does not set it off; its own ticks may.
    if (spell.id == aura.id && (aura.proc_type_mask & proc_event::take_tick) == 0)
        return true;
    if (side == ProcSide::taken && (spell.attributes_ex_c & of_ex_c::nothing_for_target) != 0 &&
        (aura.attributes_ex_g & of_ex_g::though_nothing_for_target) == 0)
        return true;
    if ((aura.attributes_ex_f & of_ex_f::is_weapon_proc) != 0 && (spell.attributes_ex_d & of_ex_d::no_weapon_procs) != 0)
        return true;
    return event.by_a_proc && event.kind != ProcEvent::Kind::tick && (spell.attributes_ex_c & of_ex_c::not_a_proc) == 0 && (aura.attributes_ex_c & of_ex_c::by_procs_too) == 0;
}

// What it comes to; nothing: it gives nothing, and does not go off.
std::optional<std::int32_t> amount_of(ProcLine const& line, std::int32_t own, ProcEvent const& event, ProcBearer const& self, ProcOther const& other) noexcept
{
    std::int64_t whole = 0;
    switch (line.of)
    {
    case ProcOf::nothing: return 0;
    case ProcOf::amount: whole = own; break;
    case ProcOf::damage: whole = event.damage; break;
    case ProcOf::struck: whole = std::int64_t{event.damage} + event.absorbed; break;
    case ProcOf::healed: whole = event.healed; break;
    case ProcOf::gained: whole = event.gained; break;
    case ProcOf::cost: whole = event.cost; break;
    case ProcOf::health: whole = self.health; break;
    case ProcOf::mana: whole = self.mana; break;
    case ProcOf::attack: whole = self.attack_power; break;
    case ProcOf::weapon: whole = self.weapon_damage.at(static_cast<std::size_t>(event.hand)); break;
    case ProcOf::other_health: whole = other.health; break;
    case ProcOf::other_mana: whole = other.mana; break;
    }
    if (line.part != 0)
        whole = whole * line.part / 100;
    else if (line.of != ProcOf::amount)
        whole = whole * own / 100;
    whole /= line.over;
    if (line.most != 0)
        whole = std::min(whole, std::int64_t{self.health} * line.most / 100);
    constexpr std::int64_t most = std::numeric_limits<std::int32_t>::max();
    whole = std::clamp(whole, -most, most);
    // An amount written as it is may be anything; a part of nothing is nothing.
    if (whole == 0 || (whole < 0 && line.of != ProcOf::amount))
        return std::nullopt;
    return static_cast<std::int32_t>(whole);
}

ProcTo settled(ProcTo to, std::uint32_t events) noexcept
{
    if (to != ProcTo::side)
        return to;
    return (events & (proc_event::deal_helpful_spell | proc_event::deal_helpful_ability)) != 0 ? ProcTo::other : ProcTo::self;
}

} // namespace

std::uint32_t events_of(ProcEvent const& event, ProcSide side, link::Expansion version) noexcept
{
    auto const sides = sides_of(event);
    std::uint32_t events = 0;
    if (side == ProcSide::done)
    {
        events = sides.done;
        if (version == link::Expansion::classic)
            events &= ~(proc_event::main_hand | proc_event::off_hand);
    }
    else
        events = sides.taken | (event.damage != 0 && event.kind <= ProcEvent::Kind::tick ? proc_event::take_damage : 0U);
    return events;
}

bool is_for(ProcLine const& line, std::uint32_t events, ProcEvent const& event) noexcept
{
    using namespace proc_event;
    auto const common = line.events & events;
    if (common == 0)
        return false;
    if (event.kind >= ProcEvent::Kind::kill)
        return true;
    if (event.kind == ProcEvent::Kind::tick && (common & ~take_damage) != 0 && !wants_tick(line.events, events, event))
        return false;
    if (line.schools != 0 && (line.schools & event.schools) == 0)
        return false;
    if (event.spell != nullptr) // a blow of a weapon is of no family, and nothing keeps it out
    {
        if ((line.flags & ProcLine::family_only) != 0 && event.spell->spell_class_set != line.family)
            return false;
        if (line.bits != ClassMask{} && !is_set_off_by(line.family, line.bits, *event.spell))
            return false;
    }
    if (line.mechanics != 0 && (event.spell == nullptr || (mechanics_of(*event.spell) & line.mechanics) == 0))
        return false;
    if ((line.flags & ProcLine::extra_swings) != 0 && event.by_a_proc && event.spell == nullptr)
        return false;
    return accepts(line, event);
}

double chance_of(ProcLine const& line, ProcSide side, ProcEvent const& event, ProcBearer const& self) noexcept
{
    double percent = line.chance / 1000.0;
    if (line.ppm != 0 && side == ProcSide::done)
        percent = 100 * per_minute(line.ppm / 1000.0, self.weapon_ms.at(static_cast<std::size_t>(event.hand)));
    if (self.modifiers != nullptr && line.aura != nullptr)
    {
        percent = self.modifiers->apply(*line.aura, Op::chance, percent);
        percent = self.modifiers->apply(*line.aura, frequency, percent);
    }
    if ((line.flags & ProcLine::shared) != 0 && event.shares > 1)
        percent /= event.shares;
    return percent / 100;
}

void Procs::count_events() noexcept
{
    m_events = 0;
    for (auto const& entry : m_auras)
        m_events |= entry.events;
}

void Procs::put(Aura const& aura)
{
    std::uint64_t rests_until = 0;
    auto at = std::ranges::lower_bound(m_auras, aura.place, std::greater{}, [](Entry const& entry) { return entry.aura.place; });
    if (at != m_auras.end() && at->aura.place == aura.place)
    {
        if (at->aura.lines.data() == aura.lines.data())
            rests_until = at->rests_until;
        at = m_auras.erase(at);
    }
    Entry entry{.aura = aura, .rests_until = rests_until};
    for (auto const& line : aura.lines)
        if ((aura.effects >> line.effect & 1U) != 0)
            entry.events |= line.events;
    if (entry.events != 0 || entry.rests_until != 0)
        m_auras.insert(at, entry);
    count_events();
}

void Procs::take(std::uint16_t place)
{
    if (std::erase_if(m_auras, [&](Entry const& entry) { return entry.aura.place == place; }) != 0)
        count_events();
}

void Procs::clear() noexcept
{
    m_auras.clear();
    m_events = 0;
}

std::uint16_t Procs::charges(std::uint16_t place) const noexcept
{
    auto const at = std::ranges::find(m_auras, place, [](Entry const& entry) { return entry.aura.place; });
    return at == m_auras.end() ? std::uint16_t{0} : at->aura.charges;
}

void Procs::happen(link::Expansion version, ProcSide side, ProcEvent const& event, ProcBearer const& self, ProcOther const& other, std::uint64_t now,
                   Dice const& dice, std::vector<Proc>& out)
{
    if (m_events == 0)
        return;
    auto const events = events_of(event, side, version);
    if ((events & m_events) == 0)
        return;
    bool silenced = false; // an aura spent its last charge
    for (auto& entry : m_auras)
    {
        if ((entry.events & events) == 0 || now < entry.rests_until)
            continue;
        auto const& spell = *entry.aura.lines.front().aura;
        std::optional<double> thrown;
        bool asked = false;
        std::size_t const before = out.size();
        std::uint32_t rest = 0;
        for (auto const& line : entry.aura.lines)
        {
            if ((entry.aura.effects >> line.effect & 1U) == 0 || !is_for(line, events, event))
                continue;
            if (!asked && forbidden(spell, entry.aura.caster, side, event, self))
                break;
            asked = true;
            if (line.act == ProcAct::spend && out.size() != before)
                continue; // one is enough
            if ((events & proc_event::kill) != 0 && self.player && !event.rewarding)
                continue;
            if ((line.from == ProcFrom::caster && other.id != entry.aura.caster) || (line.from == ProcFrom::other && other.id == self.id))
                continue;
            if ((line.flags & ProcLine::once) != 0 && event.cast != 0 && event.cast == entry.last_cast)
                continue;
            auto const amount = amount_of(line, entry.aura.amounts.at(line.effect), event, self, other);
            if (!amount)
                continue;
            // Of those a miss puts to rest, a whole cast throws the dice once, however far apart its shots are.
            bool const one_throw = (spell.attributes_ex_b & proc_attribute::miss_begins_rest) != 0 && line.rest_ms != 0;
            if (one_throw && !thrown && event.cast != 0 && event.cast == entry.last_throw)
                continue;
            if (!thrown)
                thrown = dice();
            rest = std::max(rest, line.rest_ms);
            if (*thrown >= chance_of(line, side, event, self))
                continue;
            Proc proc{.line = &line,
                      .place = entry.aura.place,
                      .act = line.act,
                      .to = settled(line.to, events),
                      .instant = (line.flags & ProcLine::instant) != 0,
                      .named = (line.flags & ProcLine::named) != 0,
                      .cast = line.act == ProcAct::cast ? line.cast : 0};
            if (line.of != ProcOf::nothing)
                proc.amount = amount;
            out.push_back(proc);
        }
        if (!thrown)
            continue;
        entry.last_throw = event.cast;
        bool const won = out.size() != before;
        if (won || (spell.attributes_ex_b & proc_attribute::miss_begins_rest) != 0)
            entry.rests_until = rest != 0 ? now + rest : entry.rests_until;
        if (won)
            entry.last_cast = event.cast;
        if (entry.aura.charges == 0 || (!won && (spell.attributes & of_attributes::miss_burns_charge) == 0))
            continue;
        if (!won)
            out.push_back({.place = entry.aura.place, .act = ProcAct::spend});
        out[before].spends = true;
        if (--entry.aura.charges == 0)
        {
            entry.events = 0;
            silenced = true;
        }
    }
    if (silenced)
        count_events();
}

bool may_set_off_enchantments(ProcEvent const& event) noexcept
{
    if (event.kind != ProcEvent::Kind::blow || (event.on & landed) == 0 || event.helpful)
        return false;
    if (event.spell == nullptr)
        return true;
    return event.spell->equipped_item_class == weapon_class && (event.spell->attributes_ex_d & of_ex_d::no_weapon_procs) == 0;
}

} // namespace cm::spells
