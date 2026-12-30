// SPDX-License-Identifier: MIT
// The guilds of a realm. As for the groups (Groups.h): what a member asks is looked at here, on the copy of its guild; the store decides
// and writes; what changed comes back from it, and is told to those of the guild who play.
//
//   invitations  kept here, two minutes; none is left when the service starts again. Who is invited plays, is of the same faction
//                (Rules.h), does not ignore who invites, has no guild and no other invitation. It is from the guild: it holds when who
//                invited has left it, or may not invite any more
//   at once      two members change the guild together: the store takes one, and the other is asked again, without a word to its player
//   the roster   of all its members: how they are for those who play, how the store saw them last for the others. The officers' notes only
//                for whom may read them
//   the map      is told the guild and the rank of each player who comes, and each time they change: they are above its head, and its
//                client looks at them before it asks anything
//   coming       a member that comes or goes is told to the others; the message of the day to who comes,
//                and to who joins
//
// One for each realm. One thread.
#pragma once

#include "social/core/Distributor.h"
#include "social/core/Mirrors.h"
#include "social/core/People.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"

#include <cm/link/msg/SocialGuild.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cm::social
{

struct GuildLimits
{
    std::chrono::milliseconds invite_time{120'000};
};

struct GuildCounters
{
    std::uint64_t edits = 0;   // asked of the store
    std::uint64_t applied = 0; // ... done
    std::uint64_t busy = 0;    // ... another change came first
    std::uint64_t refused = 0; // commands answered with an error, here or by the store
};

class Guilds
{
public:
    // Asks the store: false without a link. `done` gets the answer, or nothing (the link failed).
    using StoreEdit = std::function<bool(link::msg::GuildEdit const&, std::function<void(std::optional<link::msg::GuildEditResult>)>)>;
    using StoreLog = std::function<bool(link::msg::GuildLogQuery const&, std::function<void(std::optional<link::msg::GuildLog>)>)>;
    // The guild of a player, 0: none.
    using TellMap = std::function<void(Player const&, std::uint32_t guild, std::uint8_t rank)>;
    using UnixNow = std::function<std::int64_t()>;

    Guilds(RealmId realm, Distributor& distributor, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
        GuildLimits limits = {});

    void set_store(StoreEdit edit, StoreLog log)
    {
        m_store = std::move(edit);
        m_log = std::move(log);
    }
    void set_map(TellMap tell) { m_map = std::move(tell); }
    void set_clock(UnixNow now) { m_unix_now = std::move(now); }

    // From its session, checked, and its guild known (Chat).
    void command(Player const& asker, link::msg::GuildCommand const& command, Clock::time_point now);
    void unavailable(link::msg::Route const& to, link::msg::GuildVerb verb);
    // They have just come into the world: this is told to their guilds, once these are known.
    void logged_in(std::span<const Guid> guids) { m_coming.insert(guids.begin(), guids.end()); }
    // Those of them whose guild is known, and whose session was not told of it.
    void arrived(std::span<const Guid> guids);
    // They do not play any more: said before the mirrors forget them.
    void leaving(std::span<const Guid> guids);
    // From the mirrors (Mirrors::on_guild).
    void changed(GuildState const* before, link::msg::GuildChanged const* change, GuildState const* after);
    // Their map has just come back: it knows nothing of what changed meanwhile.
    void tell_map(std::span<const Guid> guids) const;
    void tick(Clock::time_point now);

    // Of who plays; empty: none, or not known.
    [[nodiscard]] std::string name_for(Guid guid) const;

    [[nodiscard]] GuildCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] std::size_t invitations() const noexcept { return m_invitations.size(); }

private:
    struct Invitation
    {
        std::uint32_t guild = 0;
        Guid inviter = 0;
        Clock::time_point until{};
    };
    using Routes = std::vector<link::msg::Route>;

    void invite(Player const& asker, GuildState const& guild, link::msg::GuildCommand const& command, Clock::time_point now);
    void accept(Player const& asker, Clock::time_point now);
    void decline(Player const& asker);
    void about_a_member(Player const& asker, GuildState const& guild, link::msg::GuildCommand const& command);
    void write_text(Player const& asker, GuildState const& guild, link::msg::GuildCommand const& command);
    void as_master(Player const& asker, GuildState const& guild, link::msg::GuildCommand const& command);
    void show_motd(GuildState const& guild, link::msg::Route const& to); // none: nothing
    void roster(Player const& asker, GuildState const& guild);
    void info(Player const& asker, GuildState const& guild);
    void query(Player const& asker, std::uint32_t id, GuildState const* guild);
    void permissions(Player const& asker, GuildState const& guild);
    void event_log(Player const& asker, GuildState const& guild);

    void result(link::msg::Route const& to, link::msg::GuildVerb verb, link::msg::GuildCode code, std::string_view name = {});
    // Asks the store, and answers `to`. When another change came first, asks again on the guild as it is then: the store decides on it anew.
    // Each time one more change is done, so many tries let as many come at once.
    static constexpr int edit_tries = 8;
    void edit(link::msg::Route const& to, link::msg::GuildVerb verb, link::msg::GuildEdit request, std::string name, int tries = edit_tries);
    [[nodiscard]] link::msg::GuildEdit request(GuildState const& guild, link::msg::GuildOp op, Guid actor) const;
    void tell_map(Guid guid) const;

    // By name, whether it plays or not. 0: none.
    [[nodiscard]] static Guid member_named(GuildState const& guild, std::string_view name);
    [[nodiscard]] link::msg::GuildName name_of(GuildState const& guild, Guid guid) const;
    [[nodiscard]] Routes present(GuildState const& guild, Guid except = 0) const;
    void send(link::msg::GuildEvent const& event, std::span<const link::msg::Route> to);
    void send(link::msg::GuildEvent const& event, link::msg::Route const& to) { send(event, std::span{&to, 1}); }

    RealmId m_realm;
    Distributor& m_distributor;
    Presence const& m_presence;
    RealmRules const& m_rules;
    People const& m_people;
    Mirrors const& m_mirrors;
    GuildLimits m_limits;
    StoreEdit m_store;
    StoreLog m_log;
    TellMap m_map;
    UnixNow m_unix_now;
    std::uint64_t m_next_key;
    std::unordered_map<Guid, Invitation> m_invitations; // by who is invited
    std::unordered_map<Guid, SessionId> m_here;         // those who were told of as playing
    std::unordered_set<Guid> m_coming;                  // not told of yet
    GuildCounters m_counters;
};

[[nodiscard]] link::msg::GuildCode code_of(link::msg::GuildResult result) noexcept;

} // namespace cm::social
