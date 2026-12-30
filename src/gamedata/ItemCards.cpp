// SPDX-License-Identifier: MIT
#include "gamedata/ItemCards.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <locale>
#include <map>
#include <sstream>
#include <type_traits>
#include <utility>

namespace cm::gamedata
{

namespace
{

using client::ItemNumbers;

constexpr std::size_t word_count = sizeof(ItemNumbers) / sizeof(std::uint32_t);
constexpr std::size_t mask_words = (word_count + 31) / 32;
using Words = std::array<std::uint32_t, word_count>;
static_assert(std::is_trivially_copyable_v<ItemNumbers> && sizeof(Words) == sizeof(ItemNumbers) && alignof(ItemNumbers) == alignof(std::uint32_t));
constexpr Words defaults = std::bit_cast<Words>(ItemNumbers{});

enum class Kind : std::uint8_t
{
    natural,
    whole, // may be below 0
    real,
};
struct Member
{
    std::string_view name;
    Kind kind = Kind::natural;
};
// The members of ItemNumbers, in their order. Several names together: a structure; `times`: an array of it.
struct Group
{
    std::array<Member, 6> members{};
    std::size_t times = 0; // 0: one, whose name has no place
};
constexpr Group one(std::string_view name, Kind kind = Kind::natural)
{
    return {{Member{name, kind}}, 0};
}
constexpr std::array groups{
    one("item_class"), one("item_subclass"), one("sound_override_subclass", Kind::whole), one("display_id"), one("quality"), one("flags"), one("flags_2"),
    one("buy_price"), one("sell_price"), one("inventory_type"), one("class_mask", Kind::whole), one("race_mask", Kind::whole), one("item_level"),
    one("required_level"), one("required_skill"), one("required_skill_rank"), one("required_spell"), one("required_honor_rank"), one("required_city_rank"),
    one("required_reputation_faction"), one("required_reputation_rank"), one("max_count", Kind::whole), one("stackable", Kind::whole),
    one("container_slots"), one("stats_count"),
    Group{{Member{"stat_type", Kind::whole}, Member{"stat_value", Kind::whole}}, 10},
    one("scaling_stat_distribution"), one("scaling_stat_value"),
    Group{{Member{"damage_min", Kind::real}, Member{"damage_max", Kind::real}, Member{"damage_school"}}, 5},
    one("armor", Kind::whole), Group{{Member{"resistance", Kind::whole}}, 6}, one("delay_ms"), one("ammo_type"), one("ranged_mod_range", Kind::real),
    Group{{Member{"spell"}, Member{"spell_trigger"}, Member{"spell_charges", Kind::whole}, Member{"spell_cooldown_ms", Kind::whole},
              Member{"spell_category"}, Member{"spell_category_cooldown_ms", Kind::whole}}, 5},
    one("bonding"), one("page_text"), one("language"), one("page_material"), one("start_quest"), one("lock"), one("material", Kind::whole), one("sheath"),
    one("random_property"), one("random_suffix"), one("block"), one("item_set"), one("max_durability"), one("area"), one("map"), one("bag_family"),
    one("totem_category"), Group{{Member{"socket"}}, 3}, one("socket_bonus"), one("gem_properties"), one("required_disenchant_skill", Kind::whole),
    one("armor_damage_modifier", Kind::real), one("duration_s"), one("limit_category"), one("holiday")};

constexpr std::size_t described()
{
    std::size_t out = 0;
    for (auto const& group : groups)
        out += static_cast<std::size_t>(std::ranges::count_if(group.members, [](Member const& m) { return !m.name.empty(); })) * std::max<std::size_t>(group.times, 1);
    return out;
}
static_assert(described() == word_count, "a number of ItemNumbers has no name here");

struct Named
{
    std::size_t word = 0;
    Kind kind = Kind::natural;
};
std::map<std::string, Named, std::less<>> const& names()
{
    static auto const all = [] {
        std::map<std::string, Named, std::less<>> out;
        std::size_t word = 0;
        for (auto const& group : groups)
            for (std::size_t n = 1; n <= std::max<std::size_t>(group.times, 1); ++n)
                for (auto const& member : group.members)
                    if (!member.name.empty())
                        out.emplace(group.times == 0 ? std::string{member.name} : std::format("{}_{}", member.name, n), Named{word++, member.kind});
        return out;
    }();
    return all;
}

template <class T>
std::optional<T> number(std::string_view text)
{
    T value{};
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional{value} : std::nullopt;
}

std::optional<std::uint32_t> word_of(std::string_view text, Kind kind)
{
    if (kind == Kind::natural)
        return number<std::uint32_t>(text);
    if (kind == Kind::whole)
    {
        auto const value = number<std::int32_t>(text);
        return value ? std::optional{std::bit_cast<std::uint32_t>(*value)} : std::nullopt;
    }
    std::istringstream in{std::string{text}}; // from_chars has no reals everywhere
    in.imbue(std::locale::classic());
    float value = 0;
    if (!(in >> value) || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value))
        return std::nullopt;
    return std::bit_cast<std::uint32_t>(value);
}

// What is before the next of these signs, taken out of `text` with it.
std::string_view cut(std::string_view& text, char sign)
{
    auto const at = std::min(text.find(sign), text.size());
    auto const out = text.substr(0, at);
    text.remove_prefix(std::min(at + 1, text.size()));
    return out;
}

} // namespace

cm::expected<ItemCards, std::string> ItemCards::parse(std::string_view text)
{
    constexpr std::uint32_t last_entry = 0x7FFFFFFF; // the highest bit says that there is no such item
    constexpr std::size_t longest = 0xFFFF;
    ItemCards out;
    std::size_t line_number = 0;
    while (!text.empty())
    {
        ++line_number;
        auto line = cut(text, '\n');
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (line.empty() || line.starts_with('#'))
            continue;
        auto const wrong = [&](std::string const& why) { return cm::unexpected(std::format("line {}: {}", line_number, why)); };
        auto const entry = number<std::uint32_t>(cut(line, '\t'));
        if (!entry || *entry == 0 || *entry > last_entry)
            return wrong("expected the number of an item, its name, its description and its numbers, between tabulations");
        Row row;
        row.entry = *entry;
        auto const keep = [&out](std::string_view what) {
            Text kept{static_cast<std::uint32_t>(out.m_texts.size()), static_cast<std::uint32_t>(what.size())};
            out.m_texts += what;
            return kept;
        };
        auto const name = cut(line, '\t');
        auto const description = cut(line, '\t');
        if (name.size() > longest || description.size() > longest || line.contains('\t'))
            return wrong("a text too long, or one too many");
        row.name = keep(name);
        row.description = keep(description);
        auto words = defaults;
        while (!line.empty())
        {
            auto value = cut(line, ' ');
            if (value.empty())
                continue;
            auto const key = cut(value, '=');
            if (key == "buy_count")
            {
                auto const count = number<std::uint32_t>(value);
                if (!count)
                    return wrong(std::format("{} is not a number", value));
                row.buy_count = *count;
                continue;
            }
            auto const named = names().find(key);
            if (named == names().end())
                return wrong(std::format("no number of an item is named {}", key));
            auto const word = word_of(value, named->second.kind);
            if (!word)
                return wrong(std::format("{} cannot be {}", key, value));
            words[named->second.word] = *word;
        }
        row.words = static_cast<std::uint32_t>(out.m_words.size());
        out.m_words.resize(out.m_words.size() + mask_words, 0);
        for (std::size_t i = 0; i < word_count; ++i)
            if (words[i] != defaults[i])
            {
                out.m_words[row.words + (i / 32)] |= 1U << (i % 32);
                out.m_words.push_back(words[i]);
            }
        out.m_rows.push_back(row);
    }
    std::ranges::sort(out.m_rows, {}, &Row::entry);
    if (auto const twice = std::ranges::adjacent_find(out.m_rows, {}, &Row::entry); twice != out.m_rows.end())
        return cm::unexpected(std::format("the item {} is there twice", twice->entry));
    out.m_rows.shrink_to_fit();
    out.m_words.shrink_to_fit();
    out.m_texts.shrink_to_fit();
    return out;
}

cm::expected<ItemCards, std::string> ItemCards::read(std::filesystem::path const& file)
{
    constexpr std::uintmax_t most = 256UL * 1024 * 1024;
    auto const all = text::content(file, most);
    if (!all)
        return cm::unexpected(all.error());
    auto out = parse(*all);
    if (!out)
        return cm::unexpected(text::shown(file) + ", " + out.error());
    return out;
}

std::optional<ItemCard> ItemCards::find(std::uint32_t entry) const
{
    auto const row = std::ranges::lower_bound(m_rows, entry, {}, &Row::entry);
    if (row == m_rows.end() || row->entry != entry)
        return std::nullopt;
    auto words = defaults;
    auto next = std::size_t{row->words} + mask_words;
    for (std::size_t m = 0; m < mask_words; ++m)
        for (auto mask = m_words[row->words + m]; mask != 0; mask &= mask - 1)
            words[(32 * m) + static_cast<std::size_t>(std::countr_zero(mask))] = m_words[next++];
    auto const text = [this](Text const& of) { return std::string_view{m_texts}.substr(of.first, of.size); };
    ItemCard card;
    card.entry = entry;
    card.name = text(row->name);
    card.description = text(row->description);
    card.numbers = std::bit_cast<ItemNumbers>(words);
    card.buy_count = row->buy_count;
    return card;
}

std::size_t ItemCards::memory() const noexcept
{
    return (m_rows.capacity() * sizeof(Row)) + (m_words.capacity() * sizeof(std::uint32_t)) + m_texts.capacity();
}

} // namespace cm::gamedata
