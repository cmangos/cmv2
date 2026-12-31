// SPDX-License-Identifier: MIT
#include "game/spells/ProcTable.h"

#include "game/spells/Charges.h"
#include "game/spells/Targets.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <locale>
#include <sstream>

namespace cm::spells
{

namespace text
{
extern const std::string_view procs; // data/procs.txt
}

namespace
{

template <class T>
struct Word
{
    std::string_view word;
    T value;
};
constexpr std::array on_words{
    Word{"hit", proc_on::hit},         Word{"crit", proc_on::crit},     Word{"miss", proc_on::miss},     Word{"resist", proc_on::resist},
    Word{"dodge", proc_on::dodge},     Word{"parry", proc_on::parry},   Word{"block", proc_on::block},   Word{"evade", proc_on::evade},
    Word{"immune", proc_on::immune},   Word{"deflect", proc_on::deflect}, Word{"absorb", proc_on::absorb}, Word{"reflect", proc_on::reflect},
    Word{"empty", proc_on::empty},     Word{"cast", proc_on::cast},
};
constexpr std::array act_words{
    Word{"nothing", ProcAct::nothing}, Word{"cast", ProcAct::cast},     Word{"strike", ProcAct::strike}, Word{"spend", ProcAct::spend},
    Word{"breaks", ProcAct::breaks},   Word{"renew", ProcAct::renew},   Word{"script", ProcAct::script},
};
constexpr std::array of_words{
    Word{"nothing", ProcOf::nothing},  Word{"amount", ProcOf::amount},  Word{"damage", ProcOf::damage},  Word{"struck", ProcOf::struck},
    Word{"healed", ProcOf::healed},    Word{"gained", ProcOf::gained},  Word{"cost", ProcOf::cost},      Word{"health", ProcOf::health},
    Word{"mana", ProcOf::mana},        Word{"attack", ProcOf::attack},  Word{"weapon", ProcOf::weapon},  Word{"other_health", ProcOf::other_health},
    Word{"other_mana", ProcOf::other_mana},
};
constexpr std::array to_words{
    Word{"side", ProcTo::side}, Word{"self", ProcTo::self}, Word{"other", ProcTo::other}, Word{"caster", ProcTo::caster}, Word{"pet", ProcTo::pet},
};
constexpr std::array from_words{
    Word{"anyone", ProcFrom::anyone}, Word{"caster", ProcFrom::caster}, Word{"other", ProcFrom::other},
};

template <class T, std::size_t N>
bool read(std::array<Word<T>, N> const& words, std::string_view text, std::optional<T>& out)
{
    auto const at = std::ranges::find(words, text, &Word<T>::word);
    if (at == words.end())
        return false;
    out = at->value;
    return true;
}

template <class T>
bool read_number(std::string_view text, unsigned base, std::uint32_t most, std::optional<T>& out)
{
    if (text.empty() || text.size() > 10)
        return false;
    std::uint64_t value = 0;
    for (char const c : text)
    {
        auto const digit = c >= '0' && c <= '9' ? static_cast<unsigned>(c - '0') : c >= 'a' && c <= 'f' ? static_cast<unsigned>(c - 'a') + 10U : 99U;
        if (digit >= base)
            return false;
        value = value * base + digit;
    }
    if (value > most)
        return false;
    out = static_cast<T>(value);
    return true;
}

// Thousandths of a number written with a point, or without.
bool read_thousandths(std::string_view text, double most, std::optional<std::uint32_t>& out)
{
    if (text.empty() || text.find_first_not_of("0123456789.") != std::string_view::npos)
        return false;
    std::istringstream in{std::string{text}};
    in.imbue(std::locale::classic());
    double value = 0;
    if (!(in >> value) || in.peek() != std::istringstream::traits_type::eof() || value > most)
        return false;
    out = static_cast<std::uint32_t>(std::lround(value * 1000));
    return true;
}

// "3:c00017": up to 96 bits.
bool read_bits(std::string_view text, std::optional<ProcNote::Bits>& out)
{
    auto const colon = text.find(':');
    if (colon == std::string_view::npos)
        return false;
    std::optional<std::uint8_t> family;
    auto const digits = text.substr(colon + 1);
    if (!read_number(text.substr(0, colon), 10, 255, family) || digits.empty() || digits.size() > 24)
        return false;
    ProcNote::Bits bits{.family = *family};
    for (std::size_t word = 0; word * 8 < digits.size(); ++word)
    {
        auto const end = digits.size() - word * 8;
        auto const begin = end > 8 ? end - 8 : 0;
        std::optional<std::uint32_t> part;
        if (!read_number(digits.substr(begin, end - begin), 16, std::numeric_limits<std::uint32_t>::max(), part))
            return false;
        bits.mask.at(word) = *part;
    }
    if (bits == ProcNote::Bits{})
        return false; // no family and no bit
    out = bits;
    return true;
}

bool read_on(std::string_view text, std::optional<std::uint16_t>& out)
{
    std::uint16_t all = 0;
    while (true)
    {
        auto const comma = text.find(',');
        std::optional<std::uint16_t> one;
        if (!read(on_words, text.substr(0, comma), one))
            return false;
        all |= *one;
        if (comma == std::string_view::npos)
            break;
        text.remove_prefix(comma + 1);
    }
    out = all;
    return true;
}

bool read_yes(std::string_view text, std::optional<bool>& out)
{
    if (text != "0" && text != "1")
        return false;
    out = text == "1";
    return true;
}

bool read_key(std::string_view key, std::string_view value, ProcNote& note)
{
    constexpr auto any = std::numeric_limits<std::uint32_t>::max();
    if (key == "events") return read_number(value, 16, any, note.events);
    if (key == "mech") return read_number(value, 16, any, note.mechanics);
    if (key == "school") return read_number(value, 16, 0x7F, note.schools);
    if (key == "bits") return read_bits(value, note.bits);
    if (key == "cast_bits") return read_bits(value, note.cast_bits);
    if (key == "on") return read_on(value, note.on);
    if (key == "from") return read(from_words, value, note.from);
    if (key == "chance") return read_thousandths(value, 1000, note.chance);
    if (key == "ppm") return read_thousandths(value, 1000, note.ppm);
    if (key == "rest") return read_number(value, 10, 24U * 60 * 60 * 1000, note.rest_ms);
    if (key == "shared") return read_yes(value, note.shared);
    if (key == "once") return read_yes(value, note.once);
    if (key == "cast") return read_number(value, 10, 0xFFFFFF, note.cast);
    if (key == "of") return read(of_words, value, note.of);
    if (key == "part") return read_number(value, 10, 10000, note.part);
    if (key == "charges") return read_number(value, 10, 255, note.charges) && *note.charges != 0;
    if (key == "over") return read_number(value, 10, 255, note.over) && *note.over != 0;
    if (key == "most") return read_number(value, 10, 100, note.most);
    if (key == "to") return read(to_words, value, note.to);
    if (key == "do") return read(act_words, value, note.act);
    return false;
}

template <class T>
void over(std::optional<T>& below, std::optional<T> const& above)
{
    if (above)
        below = above;
}
void over(ProcNote& below, ProcNote const& above)
{
    over(below.events, above.events);
    over(below.mechanics, above.mechanics);
    over(below.rest_ms, above.rest_ms);
    over(below.chance, above.chance);
    over(below.ppm, above.ppm);
    over(below.cast, above.cast);
    over(below.bits, above.bits);
    over(below.cast_bits, above.cast_bits);
    over(below.on, above.on);
    over(below.part, above.part);
    over(below.charges, above.charges);
    over(below.schools, above.schools);
    over(below.over, above.over);
    over(below.most, above.most);
    over(below.shared, above.shared);
    over(below.once, above.once);
    over(below.act, above.act);
    over(below.of, above.of);
    over(below.to, above.to);
    over(below.from, above.from);
}

} // namespace

ProcNotes ProcNotes::own(link::Expansion version)
{
    ProcNotes notes{version};
    // It comes with the program, and a test reads it in the three versions.
    if (!notes.add(text::procs))
        return ProcNotes{version};
    return notes;
}

cm::expected<void, std::string> ProcNotes::add(std::string_view text)
{
    auto notes = m_notes;
    auto enchantments = m_enchantments;
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        auto const wrong = [&](std::string_view what) { return cm::unexpected(std::format("line {}: {}", number, what)); };
        std::string versions;
        std::string first;
        std::string second;
        if (!(words >> versions))
            continue;
        words >> first >> second;
        bool const enchantment = first == "enchant";
        auto const of = gamedata::text::set_of(versions, true);
        std::optional<std::uint32_t> spell;
        std::optional<std::uint8_t> effect;
        if (!of || !read_number(enchantment ? second : first, 10, 0xFFFFFF, spell) || (!enchantment && !read_number(second, 10, 2, effect)))
            return wrong("expected \"games spell effect what=...\", or \"games enchant spell ppm=...\"");
        ProcNote note;
        std::size_t said = 0;
        for (std::string word; words >> word; ++said)
        {
            auto const equal = word.find('=');
            auto const key = std::string_view{word}.substr(0, equal);
            if (equal == std::string::npos || !read_key(key, std::string_view{word}.substr(equal + 1), note))
                return wrong(std::format("\"{}\" is not understood", word));
        }
        if (said == 0)
            return wrong("it says nothing");
        if (enchantment && (said != 1 || !note.ppm))
            return wrong("of an enchantment, only ppm=");
        if (note.act == ProcAct::renew && !note.cast_bits)
            return wrong("do=renew needs cast_bits=");
        if ((*of >> static_cast<unsigned>(m_version) & 1U) == 0)
            continue;
        if (enchantment)
            enchantments[*spell] = *note.ppm;
        else
            over(notes[{*spell, *effect}], note);
    }
    m_notes = std::move(notes);
    m_enchantments = std::move(enchantments);
    return {};
}

cm::expected<void, std::string> ProcNotes::add_from(std::filesystem::path const& file)
{
    auto const all = gamedata::text::content(file);
    if (!all)
        return cm::unexpected(all.error());
    if (auto done = add(*all); !done)
        return cm::unexpected(gamedata::text::shown(file) + ", " + done.error());
    return {};
}

ProcNote const* ProcNotes::of(std::uint32_t spell, std::size_t effect) const
{
    auto const at = m_notes.find({spell, static_cast<std::uint8_t>(effect)});
    return at == m_notes.end() ? nullptr : &at->second;
}

std::optional<double> ProcNotes::enchantment_ppm(std::uint32_t spell) const
{
    auto const at = m_enchantments.find(spell);
    return at == m_enchantments.end() ? std::nullopt : std::optional{at->second / 1000.0};
}

namespace
{

namespace aura
{
constexpr std::uint16_t confuse = 5;
constexpr std::uint16_t dummy = 4;
constexpr std::uint16_t fear = 7;
constexpr std::uint16_t stun = 12;
constexpr std::uint16_t root = 26;
constexpr std::uint16_t cast_on_event = 42;
constexpr std::uint16_t strike_on_event = 43;
constexpr std::uint16_t pacify_silence = 60;
constexpr std::uint16_t flat_modifier = 107;
constexpr std::uint16_t percent_modifier = 108;
constexpr std::uint16_t class_script = 112;
constexpr std::uint16_t jump_on_event = 223; // to another of the group
constexpr std::uint16_t jump_with_value = 225;
constexpr std::uint16_t cast_with_value = 231;
} // namespace aura

constexpr std::uint32_t instant_target_procs = 0x00080000; // of attributes_ex_c
constexpr std::uint8_t add_extra_attacks = 19;             // an effect

constexpr bool casts(std::uint16_t type) noexcept
{
    return type == aura::cast_on_event || type == aura::cast_with_value;
}

ProcAct act_of(gamedata::Spell const& spell, std::size_t effect, bool cast_exists)
{
    constexpr auto breaking = proc_event::take_tick | proc_event::take_harmful_spell;
    auto const type = spell.effect_aura.at(effect);
    switch (type)
    {
    case aura::cast_on_event:
    case aura::cast_with_value: return cast_exists ? ProcAct::cast : ProcAct::script;
    case aura::strike_on_event: return ProcAct::strike;
    case aura::jump_on_event:
    case aura::jump_with_value:
    case aura::dummy: return ProcAct::script;
    case aura::class_script: // beside an effect that casts it only says when
        return std::ranges::any_of(spell.effect_aura, casts) ? ProcAct::nothing : ProcAct::script;
    case aura::flat_modifier:
    case aura::percent_modifier: return ProcAct::nothing; // the spell that used it spends its charge, not an event
    case aura::confuse:
    case aura::fear:
    case aura::stun:
    case aura::root:
    case aura::pacify_silence:
        if (spell.proc_charges == 0 && (spell.proc_type_mask & breaking) != 0)
            return ProcAct::breaks;
        break;
    default: break;
    }
    return spell.proc_charges != 0 && !spent_by_casts(spell) ? ProcAct::spend : ProcAct::nothing;
}

ProcTo to_of(gamedata::Spell const& cast)
{
    auto const needed = target_needed(cast);
    if (needed.where != Where::target)
        return ProcTo::self;
    return needed.side == Side::enemy ? ProcTo::other : ProcTo::side;
}

} // namespace

ProcTable::ProcTable(gamedata::SpellData const& data, ClassMasks const& masks, ProcNotes const& notes)
{
    auto const known = [&](std::uint32_t id) { return data.find(id) != nullptr; };
    for (auto const& [of, note] : notes.all())
        if (auto const* const spell = data.find(of.first); spell == nullptr || spell->effect_aura.at(of.second) == 0 || (note.cast && !known(*note.cast)))
            ++m_summary.unknown;
    for (auto const& row : data.client.rows())
    {
        auto const& spell = *data.find(row.id);
        auto const first = m_lines.size();
        bool script = false;
        for (std::size_t effect = 0; effect < 3; ++effect)
        {
            if (spell.effect_aura.at(effect) == 0)
                continue;
            static constexpr ProcNote none{};
            auto const* const written = notes.of(spell.id, effect);
            auto const& note = written != nullptr ? *written : none;
            ProcLine line;
            line.events = note.events.value_or(spell.proc_type_mask);
            if (line.events == 0)
                continue;
            auto const trigger = spell.effect_trigger_spell.at(effect);
            line.cast = note.cast.value_or(trigger > 0 ? static_cast<std::uint32_t>(trigger) : 0);
            auto const* const cast = data.find(line.cast);
            line.act = note.act.value_or(note.cast ? (cast != nullptr ? ProcAct::cast : ProcAct::script) : act_of(spell, effect, cast != nullptr));
            if (line.act == ProcAct::cast && cast == nullptr)
                line.act = ProcAct::script;
            script = script || line.act == ProcAct::script;
            if (line.act == ProcAct::nothing || line.act == ProcAct::script)
                continue;

            line.aura = &spell;
            line.effect = static_cast<std::uint8_t>(effect);
            line.mechanics = note.mechanics.value_or(0);
            line.rest_ms = note.rest_ms.value_or(0);
            line.chance = note.chance.value_or(spell.proc_chance * 1000U);
            line.ppm = note.ppm.value_or(0);
            line.family = note.bits ? note.bits->family : spell.spell_class_set;
            line.bits = note.bits ? note.bits->mask : masks.of(spell, effect);
            if (note.bits && line.bits == ClassMask{})
                line.flags |= ProcLine::family_only;
            line.on = note.on.value_or(0);
            line.schools = note.schools.value_or(0);
            line.part = note.part.value_or(0);
            line.over = note.over.value_or(1);
            line.most = note.most.value_or(0);
            line.from = note.from.value_or(ProcFrom::anyone);
            line.of = note.of.value_or(line.act == ProcAct::strike || spell.effect_aura.at(effect) == aura::cast_with_value ? ProcOf::amount : ProcOf::nothing);
            line.to = note.to.value_or(line.act == ProcAct::cast ? to_of(*cast) : line.act == ProcAct::strike ? ProcTo::other : ProcTo::self);
            if ((spell.attributes_ex_c & instant_target_procs) != 0)
                line.flags |= ProcLine::instant;
            if (note.shared.value_or((spell.attributes_ex_b & proc_attribute::miss_begins_rest) != 0 && line.rest_ms == 0))
                line.flags |= ProcLine::shared;
            if (note.once.value_or(false))
                line.flags |= ProcLine::once;
            if (line.act == ProcAct::cast && has_effect(*cast, add_extra_attacks))
                line.flags |= ProcLine::extra_swings;
            if (line.act == ProcAct::cast && line.cast != static_cast<std::uint32_t>(std::max(trigger, 0)))
                line.flags |= ProcLine::named;
            if (line.act == ProcAct::renew)
                m_renewed[{spell.id, line.effect}] = *note.cast_bits;
            m_summary.noted += written != nullptr ? 1U : 0U;
            m_lines.push_back(line);
        }
        if (script)
            m_scripts.push_back(spell.id);
        if (m_lines.size() != first)
            m_rows.push_back({spell.id, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(m_lines.size() - first)});
    }
    std::ranges::sort(m_rows, {}, &Row::spell);
    std::ranges::sort(m_scripts);
    m_lines.shrink_to_fit();
    m_summary.spells = m_rows.size();
    m_summary.lines = m_lines.size();
    m_summary.scripts = m_scripts.size();
}

std::span<const ProcLine> ProcTable::of(std::uint32_t spell) const noexcept
{
    auto const at = std::ranges::lower_bound(m_rows, spell, {}, &Row::spell);
    if (at == m_rows.end() || at->spell != spell)
        return {};
    return std::span{m_lines}.subspan(at->first, at->count);
}

ProcNote::Bits ProcTable::renewed_by(ProcLine const& line) const noexcept
{
    auto const at = line.aura == nullptr ? m_renewed.end() : m_renewed.find({line.aura->id, line.effect});
    return at == m_renewed.end() ? ProcNote::Bits{} : at->second;
}

std::string ProcTable::told() const
{
    if (m_summary.lines == 0)
        return "no aura listens to anything: the spells of the client are not there";
    auto out = std::format("{} auras go off on an event, {} wait for a script", m_summary.spells, m_summary.scripts);
    if (m_summary.noted == 0)
        out += "; only what the client says of them is known: some go off too often, or never rest";
    if (m_summary.unknown != 0)
        out += std::format("; {} lines written for effects this client has not", m_summary.unknown);
    return out;
}

} // namespace cm::spells
