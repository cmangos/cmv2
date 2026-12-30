// SPDX-License-Identifier: MIT
// The people of one realm: who is there, their lists, their channels, what they say. Nothing goes from a realm to another.
#pragma once

#include "social/calendar/Calendar.h"
#include "social/core/Accounts.h"
#include "social/core/Channels.h"
#include "social/core/Chat.h"
#include "social/core/Distributor.h"
#include "social/core/Groups.h"
#include "social/core/Guilds.h"
#include "social/core/Mirrors.h"
#include "social/core/People.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"
#include "social/lfg/DungeonFinder.h"

#include <span>

namespace cm::social
{

struct RealmLimits
{
    std::chrono::milliseconds transit{10'000};
    ChatLimits chat;
    ChannelOptions channels;
    PeopleLimits people;
    MirrorLimits mirrors;
    GroupLimits groups;
    GuildLimits guilds;
    FinderLimits finder;
};

class Realm
{
public:
    Realm(RealmId id, Distributor& distributor, Accounts const& accounts, RealmLimits const& limits);
    Realm(Realm const&) = delete;
    Realm& operator=(Realm const&) = delete;

    // Those who came and went are known everywhere, in the order it takes.
    void apply(Presence::Changes const& changes, Clock::time_point now);
    void facts(ProcessId map, Guid guid, Epoch epoch, link::msg::GameFacts const& facts);
    void lists_came(std::span<const Guid> guids, Clock::time_point now) { chat.entered(guids, now); }
    // Their group and their guild are known.
    void mirrors_came(std::span<const Guid> guids, Clock::time_point now);
    void tick(Clock::time_point now);

    RealmRules rules;
    Presence presence;
    People people;
    Channels channels;
    Mirrors mirrors;
    Groups groups;
    Guilds guilds;
    DungeonFinder finder;
    Calendar calendar;
    Chat chat;
};

} // namespace cm::social
