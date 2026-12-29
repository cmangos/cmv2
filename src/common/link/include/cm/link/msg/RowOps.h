// SPDX-License-Identifier: MIT
// Operations on a character's rows in memory, the same for both sides: the canonical
// order of an image (every list sorted by its key), a difference applied to an image exactly as the store applies it
// to its tables (the cascades of its foreign keys included: a parent row deleted or replaced takes its children with
// it), and the difference between two images. The store keeps its cache of images with apply(); a map (the fake map,
// later the game side's) computes what to write with difference().
//
//     auto changes = msg::rows::difference(last_sent, now);   // what changed, cascades accounted for
//     msg::rows::apply(cached, changes);                       // cached == now (in the canonical order)
#pragma once

#include <cm/link/msg/gen/CharacterRows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

namespace cm::link::msg::rows
{

// Every domain of the registry, in its order (gen::all_row_domains): X(name) for a member of gen::CharacterRows and
// gen::CharacterChanges, and the descriptor gen::<name>_domain. A domain added to the description must be added
// here too (the static_assert below says so).
#define CM_LINK_ROW_DOMAINS(X)                                                                                         \
    X(character_place)                                                                                                 \
    X(character_progress)                                                                                              \
    X(character_sheet)                                                                                                 \
    X(character_outfit)                                                                                                \
    X(character_bits)                                                                                                  \
    X(character_quest_done)                                                                                            \
    X(character_quest)                                                                                                 \
    X(character_quest_objective)                                                                                       \
    X(character_quest_periodic)                                                                                        \
    X(character_spell)                                                                                                 \
    X(character_talent)                                                                                                \
    X(character_glyph)                                                                                                 \
    X(character_spell_cooldown)                                                                                        \
    X(character_aura)                                                                                                  \
    X(character_aura_effect)                                                                                           \
    X(character_skill)                                                                                                 \
    X(character_skill_forgotten)                                                                                       \
    X(character_reputation)                                                                                            \
    X(character_action)                                                                                                \
    X(character_taxi_node)                                                                                             \
    X(character_taxi_path)                                                                                             \
    X(character_currency)                                                                                              \
    X(character_achievement)                                                                                           \
    X(character_criteria_progress)                                                                                     \
    X(character_equipment_set)                                                                                         \
    X(character_equipment_set_item)                                                                                    \
    X(character_battleground)                                                                                          \
    X(character_random_bg_win)                                                                                         \
    X(character_corpse)                                                                                                \
    X(character_honor_kill)                                                                                            \
    X(item)                                                                                                            \
    X(item_enchantment)                                                                                                \
    X(item_spell_charge)                                                                                               \
    X(item_gift)                                                                                                       \
    X(item_loot)                                                                                                       \
    X(pet)                                                                                                             \
    X(pet_spell)                                                                                                       \
    X(pet_taught_spell)                                                                                                \
    X(pet_spell_cooldown)                                                                                              \
    X(pet_aura)                                                                                                        \
    X(pet_aura_effect)                                                                                                 \
    X(pet_action)                                                                                                      \
    X(pet_declined_name)

// The item domains (gen::ItemRows: an order's items, an economy action's).
#define CM_LINK_ITEM_DOMAINS(X)                                                                                        \
    X(item)                                                                                                            \
    X(item_enchantment)                                                                                                \
    X(item_spell_charge)                                                                                               \
    X(item_gift)                                                                                                       \
    X(item_loot)

namespace detail
{
#define CM_LINK_COUNT_DOMAIN(name) +1 // NOLINT(bugprone-macro-parentheses): a term of a sum
inline constexpr std::size_t listed_domains = 0 CM_LINK_ROW_DOMAINS(CM_LINK_COUNT_DOMAIN);
#undef CM_LINK_COUNT_DOMAIN
static_assert(listed_domains == gen::all_row_domains.size(), "CM_LINK_ROW_DOMAINS misses a domain of the registry");

template <class T>
inline constexpr bool is_vector = gen::wire::is_vector<T>;
template <class T>
inline constexpr bool is_optional = gen::wire::is_optional<T>;
template <class T>
inline constexpr bool has_key = requires(T const& row) { row.key(); };
template <class T>
inline constexpr bool has_parent_key = requires(T const& row) { row.parent_key(); };

template <class T>
struct is_rows_change : std::false_type
{
};
template <class R, class K, std::size_t N>
struct is_rows_change<gen::RowsChange<R, K, N>> : std::true_type
{
};
template <class T>
struct is_set_change : std::false_type
{
};
template <class R, std::size_t N>
struct is_set_change<gen::SetChange<R, N>> : std::true_type
{
};
template <class T>
struct is_child_set_change : std::false_type
{
};
template <class R, class K, std::size_t N>
struct is_child_set_change<gen::ChildSetChange<R, K, N>> : std::true_type
{
};
template <class T>
struct is_one_change : std::false_type
{
};
template <class R>
struct is_one_change<gen::OneChange<R>> : std::true_type
{
};

template <class Row>
void sort_rows(std::vector<Row>& rows)
{
    if constexpr (has_key<Row>)
        std::ranges::stable_sort(rows, [](Row const& a, Row const& b) { return a.key() < b.key(); });
}

template <class T>
void sort_any(T& value)
{
    if constexpr (is_vector<T>)
        sort_rows(value);
}

template <class Key>
[[nodiscard]] bool contains(std::vector<Key> const& sorted, Key const& key)
{
    return std::ranges::binary_search(sorted, key);
}

// Rows of `rows` whose parent key is in `parents`, removed, as the cascade of a foreign key would; then their own
// children, recursively.
template <class Rows, class Key>
void cascade(Rows& all, std::uint8_t parent, std::vector<Key> parents);

template <class Rows, class Row, class Key>
void cascade_into(Rows& all, gen::RowDomain const& domain, std::vector<Row>& rows, std::uint8_t parent,
    std::vector<Key> const& parents)
{
    if constexpr (has_parent_key<Row>)
    {
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(std::declval<Row const&>().parent_key())>, Key>)
        {
            if (domain.parent != parent || parents.empty())
                return;
            std::vector<decltype(std::declval<Row const&>().key())> removed;
            std::erase_if(rows, [&](Row const& row) {
                if (!contains(parents, row.parent_key()))
                    return false;
                removed.push_back(row.key());
                return true;
            });
            cascade(all, domain.id, std::move(removed));
        }
    }
}

template <class Rows, class Key>
void cascade(Rows& all, std::uint8_t parent, std::vector<Key> parents)
{
    if (parents.empty())
        return;
    std::ranges::sort(parents);
#define CM_LINK_CASCADE(name)                                                                                          \
    if constexpr (requires { all.name; } && is_vector<std::remove_cvref_t<decltype(all.name)>>)                        \
        cascade_into(all, gen::name##_domain, all.name, parent, parents);
    if constexpr (std::is_same_v<Rows, gen::CharacterRows>)
    {
        CM_LINK_ROW_DOMAINS(CM_LINK_CASCADE)
    }
    else
    {
        CM_LINK_ITEM_DOMAINS(CM_LINK_CASCADE)
    }
#undef CM_LINK_CASCADE
}

template <class Rows, class Image, class Change>
void apply_domain(Rows& all, gen::RowDomain const& domain, Image& image, Change const& change)
{
    if constexpr (is_optional<Image> && is_optional<Change>)
    {
        if (change)
            image = change;
    }
    else if constexpr (is_one_change<Change>::value)
    {
        if (change.op == gen::OneOp::put)
            image = change.row;
        else if (change.op == gen::OneOp::deleted)
            image.reset();
    }
    else if constexpr (std::is_same_v<Change, gen::CharacterBitsChange>)
    {
        if (change.empty())
            return;
        if (!image)
            image.emplace();
        if (change.explored_areas)
            image->explored_areas = *change.explored_areas;
        if (change.known_titles)
            image->known_titles = *change.known_titles;
    }
    else if constexpr (is_rows_change<Change>::value)
    {
        using Row = typename Image::value_type;
        using Key = std::remove_cvref_t<decltype(std::declval<Row const&>().key())>;
        if (change.empty())
            return;
        std::vector<Key> deleted{change.deleted.begin(), change.deleted.end()};
        std::ranges::sort(deleted);
        std::vector<Key> put;
        put.reserve(change.put.size());
        for (auto const& row : change.put)
            put.push_back(row.key());
        std::ranges::sort(put);
        std::vector<Key> removed;
        std::erase_if(image, [&](Row const& row) {
            auto const key = row.key();
            if (contains(deleted, key))
            {
                removed.push_back(key);
                return true;
            }
            return contains(put, key); // put again: an update, its children stay
        });
        image.insert(image.end(), change.put.begin(), change.put.end());
        cascade(all, domain.id, std::move(removed));
    }
    else if constexpr (is_set_change<Change>::value)
    {
        using Row = typename Image::value_type;
        if (!change.replaced)
            return;
        std::vector<decltype(std::declval<Row const&>().key())> removed;
        removed.reserve(image.size());
        for (auto const& row : image)
            removed.push_back(row.key());
        image = change.rows;
        cascade(all, domain.id, std::move(removed));
    }
    else if constexpr (is_child_set_change<Change>::value)
    {
        using Row = typename Image::value_type;
        if (change.empty())
            return;
        auto parents = change.replaced;
        std::ranges::sort(parents);
        std::vector<decltype(std::declval<Row const&>().key())> removed;
        std::erase_if(image, [&](Row const& row) {
            if (!contains(parents, row.parent_key()))
                return false;
            removed.push_back(row.key());
            return true;
        });
        cascade(all, domain.id, std::move(removed));
        image.insert(image.end(), change.rows.begin(), change.rows.end());
    }
    else
        static_assert(sizeof(Change) == 0, "a change of an unknown kind");
}

// What changes `from` into `to` for one domain, as if nothing else changed (no cascade accounted for).
template <class Image, class Change>
void naive(Image const& from, Image const& to, Change& change)
{
    if constexpr (is_optional<Image> && is_optional<Change>)
    {
        change.reset();
        if (to && from != to)
            change = to;
    }
    else if constexpr (is_one_change<Change>::value)
    {
        change = {};
        if (to && from != to)
            change = {gen::OneOp::put, *to};
        else if (!to && from)
            change.op = gen::OneOp::deleted;
    }
    else if constexpr (std::is_same_v<Change, gen::CharacterBitsChange>)
    {
        change = {};
        gen::CharacterBitsRow const none{};
        auto const& a = from ? *from : none;
        auto const& b = to ? *to : none;
        if (a.explored_areas != b.explored_areas || (to && !from))
            change.explored_areas = b.explored_areas;
        if (a.known_titles != b.known_titles || (to && !from))
            change.known_titles = b.known_titles;
    }
    else if constexpr (is_rows_change<Change>::value)
    {
        change = {};
        auto a = from;
        auto b = to;
        sort_rows(a);
        sort_rows(b);
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < a.size() || j < b.size())
        {
            if (j == b.size() || (i < a.size() && a[i].key() < b[j].key()))
                change.deleted.push_back(a[i++].key());
            else if (i == a.size() || b[j].key() < a[i].key())
                change.put.push_back(b[j++]);
            else
            {
                if (!(a[i] == b[j]))
                    change.put.push_back(b[j]);
                ++i;
                ++j;
            }
        }
    }
    else if constexpr (is_set_change<Change>::value)
    {
        change = {};
        auto a = from;
        auto b = to;
        sort_rows(a);
        sort_rows(b);
        if (a != b)
            change = {true, b};
    }
    else if constexpr (is_child_set_change<Change>::value)
    {
        change = {};
        using Row = typename Image::value_type;
        using Key = std::remove_cvref_t<decltype(std::declval<Row const&>().parent_key())>;
        std::set<Key> parents;
        for (auto const& row : from)
            parents.insert(row.parent_key());
        for (auto const& row : to)
            parents.insert(row.parent_key());
        for (auto const& parent : parents)
        {
            std::vector<Row> a;
            std::vector<Row> b;
            for (auto const& row : from)
                if (row.parent_key() == parent)
                    a.push_back(row);
            for (auto const& row : to)
                if (row.parent_key() == parent)
                    b.push_back(row);
            sort_rows(a);
            sort_rows(b);
            if (a == b)
                continue;
            change.replaced.push_back(parent);
            change.rows.insert(change.rows.end(), b.begin(), b.end());
        }
    }
}

// Adds to `change` what `repair` (the naive difference from an applied image to the wanted one) says is still
// missing: rows a cascade took away.
template <class Image, class Change>
void merge(Image const& to, Change& change, Change const& repair)
{
    if constexpr (is_optional<Change>)
    {
        if (repair)
            change = repair;
    }
    else if constexpr (is_one_change<Change>::value || is_set_change<Change>::value)
    {
        if (!repair.empty())
            change = repair;
    }
    else if constexpr (std::is_same_v<Change, gen::CharacterBitsChange>)
    {
        if (repair.explored_areas)
            change.explored_areas = repair.explored_areas;
        if (repair.known_titles)
            change.known_titles = repair.known_titles;
    }
    else if constexpr (is_rows_change<Change>::value)
    {
        for (auto const& row : repair.put)
        {
            std::erase_if(change.put, [&](auto const& other) { return other.key() == row.key(); });
            change.put.push_back(row);
        }
        for (auto const& key : repair.deleted)
            if (std::ranges::find(change.deleted, key) == change.deleted.end())
                change.deleted.push_back(key);
    }
    else if constexpr (is_child_set_change<Change>::value)
    {
        for (auto const& parent : repair.replaced)
            if (std::ranges::find(change.replaced, parent) == change.replaced.end())
                change.replaced.push_back(parent);
        change.rows.clear();
        for (auto const& row : to)
            if (std::ranges::find(change.replaced, row.parent_key()) != change.replaced.end())
                change.rows.push_back(row);
    }
}
} // namespace detail

// The canonical order: every list sorted by its key (the store reads, caches and compares images this way).
inline void sort(gen::CharacterRows& rows)
{
#define CM_LINK_SORT(name) detail::sort_any(rows.name);
    CM_LINK_ROW_DOMAINS(CM_LINK_SORT)
#undef CM_LINK_SORT
}

inline void sort(gen::ItemRows& rows)
{
#define CM_LINK_SORT(name) detail::sort_rows(rows.name);
    CM_LINK_ITEM_DOMAINS(CM_LINK_SORT)
#undef CM_LINK_SORT
}

// Applies a difference to an image, as the store applies it to its tables: the domains in the registry's order (parents
// first), each by its operation; a parent row deleted, or replaced by a set, takes its children with it. The image
// stays in the canonical order.
inline void apply(gen::CharacterRows& image, gen::CharacterChanges const& changes)
{
#define CM_LINK_APPLY(name) detail::apply_domain(image, gen::name##_domain, image.name, changes.name);
    CM_LINK_ROW_DOMAINS(CM_LINK_APPLY)
#undef CM_LINK_APPLY
    sort(image);
}

// The items (and their children) of an image whose durable id is in `ids`, removed (an item that left in a trade).
inline void remove_items(gen::CharacterRows& image, std::set<std::uint64_t> const& ids)
{
    std::vector<gen::ItemKey> removed;
    std::erase_if(image.item, [&](gen::ItemRow const& row) {
        if (!ids.contains(static_cast<std::uint64_t>(row.item_id)))
            return false;
        removed.push_back(row.key());
        return true;
    });
    detail::cascade(image, gen::domain::item, std::move(removed));
}

// What changed from `from` to `to`: apply(from, difference(from, to)) gives `to` (in the canonical order). A set that
// is replaced, or the rows of a parent replaced as a set, take their children with them: they are sent again.
inline gen::CharacterChanges difference(gen::CharacterRows const& from, gen::CharacterRows const& to)
{
    gen::CharacterChanges changes;
#define CM_LINK_NAIVE(name) detail::naive(from.name, to.name, changes.name);
    CM_LINK_ROW_DOMAINS(CM_LINK_NAIVE)
#undef CM_LINK_NAIVE
    auto wanted = to;
    sort(wanted);
    for (int round = 0; round < 8; ++round)
    {
        auto applied = from;
        apply(applied, changes);
        if (applied == wanted)
            break;
        gen::CharacterChanges repair;
#define CM_LINK_REPAIR(name)                                                                                           \
    detail::naive(applied.name, wanted.name, repair.name);                                                             \
    detail::merge(wanted.name, changes.name, repair.name);
        CM_LINK_ROW_DOMAINS(CM_LINK_REPAIR)
#undef CM_LINK_REPAIR
    }
    return changes;
}

} // namespace cm::link::msg::rows
