// SPDX-License-Identifier: MIT
#include "map/world/Happenings.h"

#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <utility>

namespace cm::map::world
{

void Happenings::add(MapCopy& m, Happening happening)
{
    auto const depth = static_cast<std::uint8_t>(m_telling ? m_depth + 1 : 0);
    if (depth > deepest || (m_telling && ++m_brought_about > most_in_turn))
    {
        if (!std::exchange(m_said, true))
            m.shared().log.warning("on the map {}, what happens sets itself off without an end: it is cut there", m.key().map);
        return;
    }
    m_waiting.push_back({.it = std::move(happening), .number = ++m_last, .depth = depth});
    m.shared().something_happened = true;
}

template <class E>
void Happenings::tell_one(MapCopy& m, E const& it, std::uint64_t number)
{
    for (auto const hears : subjects_that_hear<E>(m))
        hears(m, it);
    // Others may be added meanwhile, at the end: not for this one.
    for (std::size_t i = 0, count = ears<E>().size(); i < count; ++i)
    {
        auto const ear = ears<E>()[i];
        if (!ear->off && ear->since < number)
            ear->run(m, it);
    }
    forget_the_deaf<E>();
}

void Happenings::tell(MapCopy& m)
{
    if (m_telling)
        return;
    m_telling = true;
    m_brought_about = 0;
    for (std::size_t i = 0; i < m_waiting.size(); ++i)
    {
        auto const one = std::move(m_waiting[i]); // the list grows meanwhile
        m_depth = one.depth;
        std::visit([&]<class E>(E const& it) { tell_one<E>(m, it, one.number); }, one.it);
    }
    m_waiting.clear();
    m_depth = 0;
    m_telling = false;
}

void to_be_told(MapCopy& m, Happening happening)
{
    m.registry().ctx().emplace<Happenings>().add(m, std::move(happening));
}

void tell_happenings(Shared& shared)
{
    auto const tell = [](MapCopy& m) {
        if (auto* const all = m.registry().ctx().find<Happenings>())
            all->tell(m);
    };
    while (std::exchange(shared.something_happened, false)) // what is heard on a map may do something on another
    {
        for (auto const& [key, m] : shared.maps)
            tell(*m);
        for (auto const& [guid, m] : shared.road)
            tell(*m);
    }
}

} // namespace cm::map::world
