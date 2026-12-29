// SPDX-License-Identifier: MIT
#include "social/core/Realm.h"

#include <algorithm>
#include <iterator>
#include <vector>

namespace cm::social
{

Realm::Realm(RealmId id, Distributor& distributor, Accounts const& accounts, RealmLimits const& limits)
    : presence(limits.transit), people(id, distributor, accounts, presence, rules, limits.people),
      channels(distributor, accounts, presence, rules, limits.channels), mirrors(id, limits.mirrors),
      groups(id, distributor, presence, rules, people, mirrors, limits.groups),
      chat(distributor, accounts, presence, rules, people, channels, mirrors, groups, limits.chat)
{
    channels.set_ignores([this](Guid receiver, Guid sender) { return people.contacts().ignores(receiver, sender); });
    mirrors.on_group([this](GroupState const* before, link::msg::GroupChanged const* change, GroupState const* after) { groups.changed(before, change, after); });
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
    groups.leaving(changes.offline, now);
    for (auto const guid : changes.offline)
        mirrors.offline(guid);
    for (auto const guid : changes.entered)
        mirrors.entered(guid);
    // A login while it was still here: its client knows nothing yet.
    std::vector<Guid> again;
    std::ranges::copy_if(changes.logins, std::back_inserter(again), [this](Guid guid) { return mirrors.ready(guid); });
    groups.forget(again);
    groups.arrived(again, now);
    if (!changes.entered.empty())
        chat.entered(changes.entered, now);
}

void Realm::mirrors_came(std::span<const Guid> guids, Clock::time_point now)
{
    groups.arrived(guids, now);
    chat.entered(guids, now);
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
    mirrors.tick(now);
    groups.tick(now);
}

} // namespace cm::social
