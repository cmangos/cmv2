// SPDX-License-Identifier: MIT
#include "map/world/Commands.h"

#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <vector>

namespace cm::map::world
{

std::string_view Arguments::word()
{
    m_rest.remove_prefix(std::min(m_rest.find_first_not_of(' '), m_rest.size()));
    auto const out = m_rest.substr(0, m_rest.find(' '));
    m_rest.remove_prefix(out.size());
    return out;
}

std::string_view Arguments::rest()
{
    m_rest.remove_prefix(std::min(m_rest.find_first_not_of(' '), m_rest.size()));
    m_rest = m_rest.substr(0, m_rest.find_last_not_of(' ') + 1);
    return m_rest;
}

std::pair<MapCopy*, entt::entity> player_named(MapCopy const& m, std::string_view name)
{
    auto const wanted = link::fold_case(name);
    for (auto const& [guid, map] : m.shared().players)
        if (auto const one = map->find(guid); link::fold_case(map->registry().get<Character>(one).identity.name) == wanted)
            return {map, one};
    return {nullptr, entt::null};
}

void Commands::add(Command const& command)
{
    if (!m_all.emplace(command.name, command).second)
        throw std::logic_error("two commands of the chat are named " + std::string{command.name});
}

void Commands::run(MapCopy& m, entt::entity who, std::string_view line) const
{
    std::string said{line};
    std::ranges::replace_if(said, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }, '?'); // one line of the log
    Arguments arguments{std::string_view{said}.substr(std::min<std::size_t>(1, said.size()))};
    std::string name{arguments.word()};
    std::ranges::transform(name, name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });

    auto const& r = m.registry();
    auto const& account = r.get<Client>(who).account;
    auto const allowed = [&](auto const& one) { return account.security >= one.second.security; };
    auto at = m_all.find(name);
    bool may = at != m_all.end() && allowed(*at);
    std::vector<std::string_view> begin_so;
    if (!may && !name.empty())
    {
        for (auto one = m_all.lower_bound(name); one != m_all.end() && one->first.starts_with(name); ++one)
            if (allowed(*one))
            {
                at = one;
                begin_so.push_back(one->first);
            }
        may = begin_so.size() == 1;
    }
    auto const& place = m.place(who);
    // Of one that is not run, the first word alone: what follows is nobody's business.
    m.shared().log.info("chat command{} of {} (character {}, account {}) on map {} at {:.1f} {:.1f} {:.1f}: {}", may ? "" : ", refused,",
        r.get<Character>(who).identity.name, m.ref(who).guid, account.account, m.key().map, place.x, place.y, place.z, !may ? "." + name : at->first == name ? said : std::format("{} (.{})", said, at->first));
    if (begin_so.size() > 1)
    {
        for (auto const one : begin_so)
            system_line(m, who, std::format(".{}", one));
        return;
    }
    if (!may)
        return system_line(m, who, "There is no such command.");
    at->second.run(m, who, arguments);
}

} // namespace cm::map::world
