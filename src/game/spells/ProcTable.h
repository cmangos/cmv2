// SPDX-License-Identifier: MIT
// What each aura listens for, and what it then does: read once for a version, in numbers only, a line for each effect of each aura that listens
// ("proc", the players say). Who bears them, and what happens to it: Procs.h.
//
// The client's row says most of it: the events (proc_type_mask), the chance, the charges, the spell it casts, what forbids it. The rest is
// written, one line for each effect, # begins a remark; data/procs.txt is in the program, and whoever runs the server may have one more beside
// client.db, whose words go over those of the first:
//
//     wotlk 51128 0 ppm=3                   the games (vanilla, tbc, wotlk; * for all), the spell (each rank), its effect from 0, what is so
//     tbc,wotlk enchant 28093 ppm=1         the spell of an enchantment of a weapon
//
//     events=, school=, mech=   masks in hexadecimal: of the events (proc_event), of the schools and the mechanics (a bit each, its number less one)
//                               of the spell that sets it off
//     bits=3:c00017             which spells set it off: those of that family with one of these bits, in hexadecimal; bits=3:0, any of the family
//     on=hit,crit               how it must have landed, when it is not as here; the words are those of proc_on
//     from=caster, from=other   only by who put the aura; not by oneself
//     chance= (in percent), ppm= (times a minute, by the speed of the weapon), rest= (ms before it may happen again)
//     shared=1, once=1          the chance is for the whole cast, however often it strikes; it goes off once for a cast
//     cast=12654                the spell it casts, when the client does not say
//     of=damage                 with an amount, a part of: the words are those of ProcOf
//     part=40, over=2, most=50  that part in percent (without it, the amount of the effect); shared between so many ticks; no more than so many
//                               percent of the health of who has the aura
//     to=self                   who gets it, when the spell it casts does not say: self, other, caster, pet
//     do=script                 script: nobody wrote what it does, and nothing goes off; nothing: it is not for that; spend, breaks: see ProcAct
//     do=renew                  the auras of `cast_bits` that who has the aura put on `to` last as long as when they came
//     cast_bits=6:8000
//     charges=1                 how many times the aura serves, when the client does not say: it is asked of its spell, not of the effect (Charges.h)
//
// Without any of it the table is made of what the client says: most auras go off, some too often. summary() says how it was made.
#pragma once

#include "game/spells/ClassMasks.h"
#include "gamedata/SpellTables.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::spells
{

// The events, as Spell::proc_type_mask has them: the same in the three versions, the two hands since 2.4.3.
namespace proc_event
{
inline constexpr std::uint32_t heartbeat = 0x00000001;
inline constexpr std::uint32_t kill = 0x00000002;
inline constexpr std::uint32_t deal_swing = 0x00000004;
inline constexpr std::uint32_t take_swing = 0x00000008;
inline constexpr std::uint32_t deal_melee_ability = 0x00000010;
inline constexpr std::uint32_t take_melee_ability = 0x00000020;
inline constexpr std::uint32_t deal_shot = 0x00000040; // by itself: a bow, a wand
inline constexpr std::uint32_t take_shot = 0x00000080;
inline constexpr std::uint32_t deal_ranged_ability = 0x00000100;
inline constexpr std::uint32_t take_ranged_ability = 0x00000200;
inline constexpr std::uint32_t deal_helpful_ability = 0x00000400;
inline constexpr std::uint32_t take_helpful_ability = 0x00000800;
inline constexpr std::uint32_t deal_harmful_ability = 0x00001000;
inline constexpr std::uint32_t take_harmful_ability = 0x00002000;
inline constexpr std::uint32_t deal_helpful_spell = 0x00004000;
inline constexpr std::uint32_t take_helpful_spell = 0x00008000;
inline constexpr std::uint32_t deal_harmful_spell = 0x00010000;
inline constexpr std::uint32_t take_harmful_spell = 0x00020000;
inline constexpr std::uint32_t deal_tick = 0x00040000;
inline constexpr std::uint32_t take_tick = 0x00080000;
inline constexpr std::uint32_t take_damage = 0x00100000; // of any kind
inline constexpr std::uint32_t trap = 0x00200000;
inline constexpr std::uint32_t main_hand = 0x00400000;
inline constexpr std::uint32_t off_hand = 0x00800000;
inline constexpr std::uint32_t death = 0x01000000;
} // namespace proc_event

// How it landed. Nothing written: `hit` or `crit`, with something that got through.
namespace proc_on
{
inline constexpr std::uint16_t hit = 0x0001;
inline constexpr std::uint16_t crit = 0x0002;
inline constexpr std::uint16_t miss = 0x0004;
inline constexpr std::uint16_t resist = 0x0008;
inline constexpr std::uint16_t dodge = 0x0010;
inline constexpr std::uint16_t parry = 0x0020;
inline constexpr std::uint16_t block = 0x0040;
inline constexpr std::uint16_t evade = 0x0080;
inline constexpr std::uint16_t immune = 0x0100;
inline constexpr std::uint16_t deflect = 0x0200;
inline constexpr std::uint16_t absorb = 0x0400;
inline constexpr std::uint16_t reflect = 0x0800;
inline constexpr std::uint16_t empty = 0x1000; // it landed, and has neither damage nor healing: a curse, a snare
inline constexpr std::uint16_t cast = 0x2000;  // the end of a cast, before anything lands
} // namespace proc_on

// Of Spell::attributes_ex_b: a miss begins the rest too. Without any rest, its chance is that of a whole channel, shared between its shots.
namespace proc_attribute
{
inline constexpr std::uint32_t miss_begins_rest = 0x00800000;
}

enum class ProcAct : std::uint8_t
{
    nothing,
    cast,   // a spell, with an amount of its own or not
    strike, // the amount of the effect as damage, of the school of the aura (43)
    spend,  // only a charge
    breaks, // damage may end it: what decides is the total of it, not this table
    renew,  // makes an aura last again
    script, // only a script could say
};
enum class ProcOf : std::uint8_t
{
    nothing,     // no amount: the spell as it is
    amount,      // the amount of the effect itself
    damage,      // what the blow, the spell or the tick took
    struck,      // likewise, with what was absorbed
    healed,      // what it healed, all of it
    gained,      // what of it was not too much
    cost,        // what the spell cost
    health,      // all the health of who has the aura
    mana,        // all its mana; without mana nothing goes off
    attack,      // its attack power
    weapon,      // a blow of its weapon, on the average
    other_health,
    other_mana,  // what the class of the other one has at its level, without what it wears
};
enum class ProcTo : std::uint8_t
{
    side,   // by the event: who was helped, or oneself
    self,   // who has the aura
    other,  // who struck, or was struck
    caster, // who put the aura
    pet,
};
enum class ProcFrom : std::uint8_t
{
    anyone,
    caster, // of the aura
    other,  // not oneself
};

// What is written of an effect; what is not is as the client says.
struct ProcNote
{
    struct Bits
    {
        std::uint8_t family = 0;
        ClassMask mask{};

        friend bool operator==(Bits const&, Bits const&) = default;
    };
    std::optional<std::uint32_t> events{};
    std::optional<std::uint32_t> mechanics{};
    std::optional<std::uint32_t> rest_ms{};
    std::optional<std::uint32_t> chance{}; // thousandths of a percent
    std::optional<std::uint32_t> ppm{};    // thousandths
    std::optional<std::uint32_t> cast{};
    std::optional<Bits> bits{};
    std::optional<Bits> cast_bits{};
    std::optional<std::uint16_t> on{};
    std::optional<std::uint16_t> part{};
    std::optional<std::uint16_t> charges{};
    std::optional<std::uint8_t> schools{};
    std::optional<std::uint8_t> over{};
    std::optional<std::uint8_t> most{};
    std::optional<bool> shared{};
    std::optional<bool> once{};
    std::optional<ProcAct> act{};
    std::optional<ProcOf> of{};
    std::optional<ProcTo> to{};
    std::optional<ProcFrom> from{};
};

class ProcNotes
{
public:
    explicit ProcNotes(link::Expansion version = link::Expansion::classic) noexcept : m_version{version} {}
    // Those that come with the server.
    [[nodiscard]] static ProcNotes own(link::Expansion version);

    // What a line says goes over what was said before it, word by word. An error names the line; nothing is taken then.
    [[nodiscard]] cm::expected<void, std::string> add(std::string_view text);
    [[nodiscard]] cm::expected<void, std::string> add_from(std::filesystem::path const& file);

    [[nodiscard]] ProcNote const* of(std::uint32_t spell, std::size_t effect) const;
    [[nodiscard]] std::map<std::pair<std::uint32_t, std::uint8_t>, ProcNote> const& all() const noexcept { return m_notes; }
    // Of the spell of an enchantment, how many times a minute; nothing: the client says its chance.
    [[nodiscard]] std::optional<double> enchantment_ppm(std::uint32_t spell) const;
    [[nodiscard]] link::Expansion version() const noexcept { return m_version; }

private:
    link::Expansion m_version;
    std::map<std::pair<std::uint32_t, std::uint8_t>, ProcNote> m_notes;
    std::map<std::uint32_t, std::uint32_t> m_enchantments;
};

// An effect of an aura that listens.
struct ProcLine
{
    enum Flag : std::uint8_t
    {
        instant = 0x01,      // before the event itself is told; without it, at the next batch of the server
        shared = 0x02,
        once = 0x04,
        extra_swings = 0x08, // what it casts gives more swings: those never give more
        family_only = 0x10,  // any spell of the family
        named = 0x20,        // the client does not say what it casts, or says another: a script of the official servers casts it, and tells its start too
    };
    gamedata::Spell const* aura = nullptr; // of the tables it was made of: they must outlive it
    std::uint32_t cast = 0;
    std::uint32_t events = 0;
    std::uint32_t mechanics = 0;
    std::uint32_t rest_ms = 0;
    std::uint32_t chance = 0; // thousandths of a percent
    std::uint32_t ppm = 0;    // thousandths; 0: the chance
    ClassMask bits{};         // none: any spell. For `renew`, cast_bits are what is made to last
    std::uint16_t on = 0;     // 0: as said above
    std::uint16_t part = 0;   // percent; 0: the amount of the effect
    std::uint8_t family = 0;
    std::uint8_t schools = 0; // 0: any
    std::uint8_t effect = 0;
    std::uint8_t over = 1;
    std::uint8_t most = 0;
    ProcAct act = ProcAct::nothing;
    ProcOf of = ProcOf::nothing;
    ProcTo to = ProcTo::side;
    ProcFrom from = ProcFrom::anyone;
    std::uint8_t flags = 0;
};

// Whether a spell is one of those: the one place that says it, for the auras that listen.
[[nodiscard]] constexpr bool is_set_off_by(std::uint8_t family, ClassMask const& bits, gamedata::Spell const& spell) noexcept
{
    return (family == 0 || family == spell.spell_class_set) &&
           ((bits[0] & spell.spell_class_mask[0]) | (bits[1] & spell.spell_class_mask[1]) | (bits[2] & spell.spell_class_mask[2])) != 0;
}

class ProcTable
{
public:
    ProcTable() = default;
    // Of every spell of the client. `data` must outlive it.
    ProcTable(gamedata::SpellData const& data, ClassMasks const& masks, ProcNotes const& notes);

    // The lines of an aura, by effect; none: it listens to nothing, or a script would have to.
    [[nodiscard]] std::span<const ProcLine> of(std::uint32_t spell) const noexcept;
    [[nodiscard]] std::span<const ProcLine> lines() const noexcept { return m_lines; }
    [[nodiscard]] ProcNote::Bits renewed_by(ProcLine const& line) const noexcept; // for ProcAct::renew
    // The auras that wait for a script, by number: nothing goes off for them.
    [[nodiscard]] std::span<const std::uint32_t> scripts() const noexcept { return m_scripts; }

    struct Summary
    {
        std::size_t spells = 0;
        std::size_t lines = 0;
        std::size_t noted = 0;   // lines for which something was written
        std::size_t scripts = 0; // spells
        std::size_t unknown = 0; // written of an effect the client has not
    };
    [[nodiscard]] Summary const& summary() const noexcept { return m_summary; }
    [[nodiscard]] std::string told() const; // for the log

private:
    struct Row
    {
        std::uint32_t spell = 0;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };
    std::vector<ProcLine> m_lines;
    std::vector<Row> m_rows; // by spell
    std::vector<std::uint32_t> m_scripts;
    std::map<std::pair<std::uint32_t, std::uint8_t>, ProcNote::Bits> m_renewed;
    Summary m_summary;
};

} // namespace cm::spells
