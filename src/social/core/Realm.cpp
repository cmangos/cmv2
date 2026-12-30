// SPDX-License-Identifier: MIT
#include "social/core/Realm.h"

#include <algorithm>

namespace cm::social
{

Realm::Realm(RealmId id, Distributor& distributor, Accounts const& accounts, RealmLimits const& limits)
    : presence(limits.transit), people(id, distributor, accounts, presence, rules, limits.people),
      channels(distributor, accounts, presence, rules, limits.channels), mirrors(id, limits.mirrors),
      groups(id, distributor, accounts, presence, rules, people, mirrors, limits.groups), guilds(id, distributor, presence, rules, people, mirrors, limits.guilds),
      finder(distributor, presence, rules, people, mirrors, limits.finder), calendar(id, distributor, presence, rules),
      chat(distributor, accounts, presence, rules, people, channels, mirrors, groups, guilds, finder, limits.chat)
{
    channels.set_ignores([this](Guid receiver, Guid sender) { return people.contacts().ignores(receiver, sender); });
    mirrors.on_group([this](GroupState const* before, link::msg::GroupChanged const* change, GroupState const* after) {
        finder.changed(before, after);
        groups.changed(before, change, after);
    });
    groups.set_finder([this](link::msg::GroupView& view) { finder.complete(view); },
        [this](Player const& asker, GroupState const& group, Guid victim, std::string const& why) { return finder.vote_on(asker, group, victim, why); });
    finder.set_store([this](link::msg::GroupEdit request, auto done) { groups.ask(std::move(request), std::move(done)); }, [this](std::uint32_t group) { groups.list_again(group); });
    mirrors.on_guild([this](GuildState const* before, link::msg::GuildChanged const* change, GuildState const* after) { guilds.changed(before, change, after); });
    people.set_guild_names([this](Guid guid) { return guilds.name_for(guid); });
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
    finder.leaving(changes.offline, now);
    groups.leaving(changes.offline, changes.quit, now);
    guilds.leaving(changes.offline);
    for (auto const guid : changes.offline)
        mirrors.offline(guid);
    for (auto const guid : changes.entered)
        mirrors.entered(guid);
    // The group and the guild of these may be known already: of another session, whose end nobody saw.
    guilds.logged_in(changes.logins);
    groups.arrived(changes.entered, now);
    guilds.arrived(changes.entered);
    if (!changes.entered.empty())
        chat.entered(changes.entered, now);
}

void Realm::mirrors_came(std::span<const Guid> guids, Clock::time_point now)
{
    groups.arrived(guids, now);
    guilds.arrived(guids);
    chat.entered(guids, now);
}

void Realm::facts(ProcessId map, Guid guid, Epoch epoch, link::msg::GameFacts const& facts)
{
    if (presence.facts(map, guid, epoch, facts) == PresenceResult::applied)
    {
        channels.present(guid);
        people.changed(guid);
    }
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
    guilds.tick(now);
    finder.tick(now);
}

} // namespace cm::social
