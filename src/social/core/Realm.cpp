// SPDX-License-Identifier: MIT
#include "social/core/Realm.h"

#include <algorithm>

namespace cm::social
{

Realm::Realm(RealmId id, Distributor& distributor, Accounts const& accounts, RealmLimits const& limits)
    : presence(limits.transit), people(id, distributor, accounts, presence, rules, limits.people),
      channels(distributor, accounts, presence, rules, limits.channels), chat(distributor, accounts, presence, rules, people, channels, limits.chat)
{
    channels.set_ignores([this](Guid receiver, Guid sender) { return people.contacts().ignores(receiver, sender); });
}

void Realm::apply(Presence::Changes const& changes, Clock::time_point now)
{
    // Its channels first: a place that moved is moved before what waited for the player is done.
    for (auto const guid : changes.entered)
        channels.present(guid);
    for (auto const guid : changes.offline)
        channels.offline(guid);
    for (auto const guid : changes.entered)
        people.entered(guid, std::ranges::contains(changes.logins, guid));
    for (auto const guid : changes.offline)
        people.offline(guid);
    if (!changes.entered.empty())
        chat.entered(changes.entered, now);
}

void Realm::facts(ProcessId map, Guid guid, Epoch epoch, link::msg::GameFacts const& facts)
{
    if (presence.facts(map, guid, epoch, facts) == PresenceResult::applied)
        channels.present(guid);
}

void Realm::tick(Clock::time_point now)
{
    Presence::Changes changes;
    presence.tick(now, changes);
    apply(changes, now);
    chat.tick(now);
    channels.tick(now);
}

} // namespace cm::social
