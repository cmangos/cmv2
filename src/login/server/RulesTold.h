// SPDX-License-Identifier: MIT
// What is changed of the rules, told to one that plays by them, a message for each realm: all of them when it connects, then those that changed.
#pragma once

#include <cm/link/Connection.h>
#include <cm/link/msg/Realm.h>

#include <algorithm>
#include <map>
#include <memory>
#include <vector>

namespace cm::login
{

using RealmRules = std::shared_ptr<std::vector<link::msg::RealmRules> const>; // the same one as long as nothing changed

class RulesTold
{
public:
    void forget() // another connection
    {
        m_last.reset();
        m_told.clear();
    }
    // False: the link takes nothing more.
    bool tell(link::Connection& to, RealmRules const& now)
    {
        if (now == m_last)
            return true;
        for (auto const& one : *now)
        {
            auto const at = m_told.find(one.realm);
            if (at != m_told.end() && at->second == one)
                continue;
            if (!to.notify(one))
                return false;
            m_told.insert_or_assign(one.realm, one);
        }
        std::erase_if(m_told, [&](auto const& one) { return std::ranges::find(*now, one.first, &link::msg::RealmRules::realm) == now->end(); });
        m_last = now;
        return true;
    }

private:
    RealmRules m_last;
    std::map<std::uint8_t, link::msg::RealmRules> m_told;
};

} // namespace cm::login
