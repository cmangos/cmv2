// SPDX-License-Identifier: MIT
#include "web/gamedata/SpellText.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>

namespace cm::web
{

namespace
{

constexpr int max_depth = 8;               // of texts inside texts, of brackets inside brackets
constexpr std::size_t max_out = 16U << 10U; // of a whole text

bool is_digit(char c) noexcept
{
    return c >= '0' && c <= '9';
}
bool is_letter(char c) noexcept
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
char lower(char c) noexcept
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// "12", "0.25", ".5", taken from the text. (std::from_chars has no fractions in every standard library.)
std::optional<double> take_number(std::string_view& text) noexcept
{
    double out = 0;
    std::size_t at = 0;
    std::size_t digits = 0;
    for (; at < text.size() && is_digit(text[at]); ++at, ++digits)
        out = out * 10 + (text[at] - '0');
    if (at < text.size() && text[at] == '.')
    {
        double part = 1;
        for (++at; at < text.size() && is_digit(text[at]); ++at, ++digits)
            out += (text[at] - '0') * (part /= 10);
    }
    if (digits == 0)
        return std::nullopt;
    text.remove_prefix(at);
    return out;
}

// 12, 1.5, 0.25: two decimals at most.
std::string shown(double value, int decimals = 2)
{
    if (!std::isfinite(value) || std::abs(value) > 1e15)
        return "?";
    auto out = std::format("{:.{}f}", value, decimals);
    if (out.contains('.'))
    {
        out.erase(out.find_last_not_of('0') + 1);
        if (out.ends_with('.'))
            out.pop_back();
    }
    return out == "-0" ? "0" : out;
}

// What a "$..." is worth: one number, or two.
struct Worth
{
    double min = 0;
    double max = 0;
    std::string text;   // instead of them, outside of a sum
    bool known = true; // false: a name, in `text`
};

class Writer
{
public:
    Writer(SpellNumbers const& numbers, OtherSpell const& other, SpellWords const& words) : m_numbers(numbers), m_other(other), m_words(words) {}

    std::string write(std::string_view text, int depth = 0)
    {
        std::string out;
        for (std::size_t at = 0; at < text.size() && out.size() < max_out;)
        {
            if (text[at] == '|')
            {
                at = skip_mark(text, at, out);
                continue;
            }
            if (text[at] != '$')
            {
                if (text[at] != '\r')
                    out += text[at];
                ++at;
                continue;
            }
            m_rest = text.substr(at + 1);
            auto const before = m_rest.size();
            out += variable(depth);
            at += 1 + (before - m_rest.size());
        }
        return out;
    }

private:
    // "|cFFFFFFFF", "|r", "|n", "|Tpicture|t": how the client colors its texts.
    static std::size_t skip_mark(std::string_view text, std::size_t at, std::string& out)
    {
        auto const what = at + 1 < text.size() ? text[at + 1] : '\0';
        if (what == 'c' && at + 10 <= text.size())
            return at + 10;
        if (what == 'r')
            return at + 2;
        if (what == 'n')
        {
            out += '\n';
            return at + 2;
        }
        if (what == 'T')
            if (auto const end = text.find("|t", at); end != std::string_view::npos)
                return end + 2;
        out += '|';
        return at + 1;
    }

    bool took(char c)
    {
        if (!m_rest.starts_with(c))
            return false;
        m_rest.remove_prefix(1);
        return true;
    }
    std::optional<std::string_view> until(char end)
    {
        auto const at = m_rest.find(end);
        if (at == std::string_view::npos)
            return std::nullopt;
        auto const out = m_rest.substr(0, at);
        m_rest.remove_prefix(at + 1);
        return out;
    }
    // "{...}", with others inside.
    std::optional<std::string_view> between(char open, char close)
    {
        int inside = 0;
        for (std::size_t at = 0; at < m_rest.size(); ++at)
        {
            inside += m_rest[at] == open ? 1 : m_rest[at] == close ? -1 : 0;
            if (inside == 0)
            {
                if (at == 0)
                    return std::nullopt;
                auto const out = m_rest.substr(1, at - 1);
                m_rest.remove_prefix(at + 1);
                return out;
            }
        }
        return std::nullopt;
    }
    std::optional<std::uint32_t> number()
    {
        std::uint32_t out = 0;
        auto const [end, error] = std::from_chars(m_rest.data(), m_rest.data() + m_rest.size(), out);
        if (error != std::errc{})
            return std::nullopt;
        m_rest.remove_prefix(static_cast<std::size_t>(end - m_rest.data()));
        return out;
    }

    // m_rest is what follows the '$'; what is used of it is taken.
    std::string variable(int depth)
    {
        if (m_rest.empty() || depth > max_depth)
            return "$";
        auto const first = m_rest.front();
        if (first == '{')
            return sum(depth);
        if (first == '<')
        {
            took('<');
            auto const name = until('>');
            return name ? std::string{*name} : "<";
        }
        if (first == '?')
            return choice(depth);
        if (lower(first) == 'l' || lower(first) == 'g')
            if (auto const parts = m_rest.find(':'), end = m_rest.find(';'); parts != std::string_view::npos && end != std::string_view::npos && parts < end)
            {
                auto const one = m_rest.substr(1, parts - 1);
                auto const two = m_rest.substr(parts + 1, end - parts - 1);
                m_rest.remove_prefix(end + 1);
                return std::string{lower(first) == 'l' && std::abs(m_last) != 1 ? two : one};
            }
        auto const worth = value();
        if (!worth)
            return "$";
        if (!worth->text.empty())
            return worth->text;
        m_last = worth->max;
        auto const min = std::abs(worth->min);
        auto const max = std::abs(worth->max);
        return min == max ? shown(max) : std::format("{}{}{}", shown(std::min(min, max)), m_words.to, shown(std::max(min, max)));
    }

    // "s1", "/10;s1", "12345s1", "/10;12345s1", "d".
    std::optional<Worth> value()
    {
        auto const all = m_rest;
        double factor = 1;
        if (m_rest.starts_with('/') || m_rest.starts_with('*'))
        {
            bool const divides = m_rest.front() == '/';
            m_rest.remove_prefix(1);
            auto const by = until(';');
            auto text = by.value_or(std::string_view{});
            auto const given = take_number(text).value_or(0);
            if (given == 0)
            {
                m_rest = all;
                return std::nullopt;
            }
            factor = divides ? 1 / given : given;
        }
        std::optional<SpellNumbers> another;
        if (!m_rest.empty() && is_digit(m_rest.front()))
        {
            auto const id = number();
            another = id && m_other ? m_other(*id) : std::nullopt;
            if (!another)
                another.emplace();
        }
        auto const& of = another ? *another : m_numbers;
        if (m_rest.empty() || !is_letter(m_rest.front()))
        {
            m_rest = all;
            return std::nullopt;
        }
        auto const letter = m_rest.front();
        // "AP", "MWB", "SPS"...: of who casts it.
        if (m_rest.size() > 1 && is_letter(m_rest[1]) && letter >= 'A' && letter <= 'Z' && m_rest[1] >= 'A' && m_rest[1] <= 'Z')
        {
            m_rest = all;
            return name();
        }
        m_rest.remove_prefix(1);
        std::size_t which = 0;
        if (!m_rest.empty() && m_rest.front() >= '1' && m_rest.front() <= '3')
        {
            which = static_cast<std::size_t>(m_rest.front() - '1');
            m_rest.remove_prefix(1);
        }
        auto const one = [factor](double given) { return Worth{given * factor, given * factor, {}, true}; };
        auto const& effect = of.effects[which];
        switch (lower(letter))
        {
        case 's': return Worth{effect.min * factor, effect.max * factor, {}, true};
        case 'm': return one(letter == 'M' ? effect.max : effect.min);
        case 'o':
        {
            auto const ticks = effect.period_ms > 0 && of.duration_ms > 0 ? std::floor(static_cast<double>(of.duration_ms) / static_cast<double>(effect.period_ms)) : 1;
            return Worth{effect.min * ticks * factor, effect.max * ticks * factor, {}, true};
        }
        case 'd':
            if (factor != 1)
                return one(static_cast<double>(of.duration_ms) / 1000);
            m_last = static_cast<double>(of.duration_ms) / 1000;
            return Worth{m_last, m_last, how_long(of.duration_ms), true};
        case 't': return one(static_cast<double>(effect.period_ms) / 1000);
        case 'a': return one(effect.radius);
        case 'r': return one(of.range);
        case 'x': return one(static_cast<double>(effect.targets));
        case 'n': return one(static_cast<double>(of.charges));
        case 'h': return one(static_cast<double>(of.chance));
        case 'u': return one(static_cast<double>(of.stack));
        case 'i': return one(static_cast<double>(of.max_targets));
        case 'v': return one(static_cast<double>(of.max_target_level));
        case 'q': return one(static_cast<double>(effect.misc));
        case 'b': return one(effect.per_combo);
        case 'e': return one(effect.amplitude);
        case 'f': return one(effect.chain_amplitude);
        default: break;
        }
        m_rest = all;
        return name();
    }
    // One we do not know, by its name.
    std::optional<Worth> name()
    {
        std::size_t size = 0;
        while (size < m_rest.size() && (is_letter(m_rest[size]) || is_digit(m_rest[size])))
            ++size;
        if (size == 0)
            return std::nullopt;
        auto const out = m_rest.substr(0, size);
        m_rest.remove_prefix(size);
        return Worth{0, 0, std::string{out}, false};
    }

    [[nodiscard]] std::string how_long(std::int64_t ms) const
    {
        if (ms < 0)
            return std::string{m_words.until_cancelled};
        auto const seconds = static_cast<double>(ms) / 1000;
        if (seconds < 60)
            return shown(seconds) + std::string{m_words.seconds};
        if (seconds < 3600)
            return shown(seconds / 60) + std::string{m_words.minutes};
        return seconds < 86400 ? shown(seconds / 3600) + std::string{m_words.hours} : shown(seconds / 86400) + std::string{m_words.days};
    }

    // "?s123[with it][without]", "?a1[..]?a2[..][else]": the last one, which asks for nothing.
    std::string choice(int depth)
    {
        std::string_view last;
        while (true)
        {
            auto const open = m_rest.find('[');
            // Its condition: "?(s123|a456)", "!s123"... A text that goes on is not one.
            if (open > 64) // npos too
                break;
            m_rest.remove_prefix(open);
            auto const inside = between('[', ']');
            if (!inside)
            {
                m_rest = {};
                break;
            }
            last = *inside;
            if (!m_rest.starts_with('[') && !m_rest.starts_with('?'))
                break;
        }
        auto const after = m_rest;
        auto out = write(last, depth + 1);
        m_rest = after;
        return out;
    }

    // "{$m1*5/2}" and ".1", how many decimals.
    std::string sum(int depth)
    {
        auto const inside = between('{', '}');
        if (!inside)
            return "$";
        int decimals = 0;
        if (m_rest.size() > 1 && m_rest[0] == '.' && is_digit(m_rest[1]))
        {
            decimals = std::min(m_rest[1] - '0', 4);
            m_rest.remove_prefix(2);
        }
        auto const after = m_rest;
        // Its variables first, each one by a number.
        std::string plain;
        bool known = true;
        for (std::size_t at = 0; at < inside->size() && plain.size() < max_out;)
        {
            if ((*inside)[at] != '$')
            {
                plain += (*inside)[at++];
                continue;
            }
            m_rest = inside->substr(at + 1);
            auto const before = m_rest.size();
            if (m_rest.starts_with('<') || m_rest.starts_with('{') || m_rest.starts_with('?'))
            {
                auto const given = variable(depth + 1);
                std::string_view left = given;
                known = known && take_number(left) && left.empty();
                plain += given;
            }
            else if (auto const worth = value())
            {
                known = known && worth->known;
                plain += worth->known ? shown(worth->min, 4) : worth->text;
            }
            else
                known = false;
            at += 1 + (before - m_rest.size());
        }
        m_rest = after;
        if (known)
            if (auto const result = Sum{plain}.result())
            {
                m_last = *result;
                return shown(std::abs(*result), decimals);
            }
        return plain;
    }

    // + - * / and brackets.
    class Sum
    {
    public:
        explicit Sum(std::string_view text) : m_text(text) {}
        std::optional<double> result()
        {
            auto const out = terms(0);
            space();
            return m_good && m_text.empty() && std::isfinite(out) ? std::optional{out} : std::nullopt;
        }

    private:
        void space()
        {
            while (m_text.starts_with(' ') || m_text.starts_with('\n') || m_text.starts_with('\r'))
                m_text.remove_prefix(1);
        }
        bool took(char c)
        {
            space();
            if (!m_text.starts_with(c))
                return false;
            m_text.remove_prefix(1);
            return true;
        }
        double terms(int depth)
        {
            auto out = factors(depth);
            while (m_good)
                if (took('+'))
                    out += factors(depth);
                else if (took('-'))
                    out -= factors(depth);
                else
                    break;
            return out;
        }
        double factors(int depth)
        {
            auto out = one(depth);
            while (m_good)
                if (took('*'))
                    out *= one(depth);
                else if (took('/'))
                    out /= one(depth);
                else
                    break;
            return out;
        }
        double one(int depth)
        {
            if (depth > max_depth)
                m_good = false;
            if (!m_good)
                return 0;
            if (took('-'))
                return -one(depth + 1);
            if (took('('))
            {
                auto const out = terms(depth + 1);
                m_good = m_good && took(')');
                return out;
            }
            space();
            auto const out = take_number(m_text);
            m_good = out.has_value();
            return out.value_or(0);
        }

        std::string_view m_text;
        bool m_good = true;
    };

    SpellNumbers const& m_numbers;
    OtherSpell const& m_other;
    SpellWords const& m_words;
    std::string_view m_rest;
    double m_last = 0; // "$lpoint:points;" is about the number before it
};

} // namespace

SpellWords spell_words(std::string_view locale) noexcept
{
    if (locale == "frFR")
        return {" à ", " s", " min", " h", " j", "jusqu’à annulation"};
    if (locale == "deDE")
        return {" bis ", " Sek.", " Min.", " Std.", " Tage", "bis Abbruch"};
    if (locale == "esES" || locale == "esMX")
        return {" a ", " s", " min", " h", " días", "hasta que se cancele"};
    return {};
}

std::string spell_text(std::string_view text, SpellNumbers const& numbers, OtherSpell const& other, SpellWords const& words)
{
    return Writer{numbers, other, words}.write(text);
}

} // namespace cm::web
