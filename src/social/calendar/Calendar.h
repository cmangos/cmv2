// SPDX-License-Identifier: MIT
// The calendar of a realm of 3.3.5a (link/msg/SocialCalendar.h). The store holds it and decides: here, what a player asks goes there, and what
// the store says must be heard goes to those who play. Nothing is kept.
//
// Its client asks for nothing more until it is answered: whatever happens to the store, each command has its answer.
#pragma once

#include "social/core/Distributor.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"

#include <cm/link/msg/SocialCalendar.h>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace cm::social
{

class Calendar
{
public:
    // False: it is not there. Nothing given: it did not answer.
    using Store = std::function<bool(link::msg::CalendarAsk const&, std::function<void(std::optional<link::msg::CalendarDone>)>)>;

    Calendar(RealmId realm, Distributor& distributor, Presence const& presence, RealmRules const& rules)
        : m_realm(realm), m_distributor(distributor), m_presence(presence), m_rules(rules)
    {
    }

    void set_store(Store store) { m_store = std::move(store); }
    // `from`: where who asks is. His map may not have said yet that he is in the world: his client asks as soon as it is.
    void command(link::msg::Route const& from, link::msg::CalendarCommand const& command);

private:
    void answered(link::msg::Route const& from, Guid asker, link::msg::CalendarDone const& done);
    void failed(link::msg::Route const& from);

    RealmId m_realm;
    Distributor& m_distributor;
    Presence const& m_presence;
    RealmRules const& m_rules;
    Store m_store;
    // By session, what the store has not answered yet. It outlives this, for an answer that comes late.
    std::shared_ptr<std::map<SessionId, std::size_t>> m_waiting = std::make_shared<std::map<SessionId, std::size_t>>();
};

} // namespace cm::social
