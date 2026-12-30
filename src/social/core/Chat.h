// SPDX-License-Identifier: MIT
// What becomes of a message, in a realm.
//
//   origin      the relay says for whom it speaks; the player must be the one that plays there. A client may speak before its map told
//               of its player: the message waits a little, then goes on, or is answered `chat_unavailable`
//   sender      muted: told how long; a language it does not speak: told so; the text cut to 255 characters
//   receiver    by its name. Nobody: `player_not_found`, and so for a game master who refuses whispers. The factions are apart
//               (Rules.h), but for the game masters
//   whisper     to the receiver, back to its author, then what the receiver says when it is away. An add-on's likewise, but neither
//               mute nor language counts, and nothing comes back
//   groups      party, raid, guild, officers: who is in it, and what each may hear or say, come from the store (Mirrors.h). Not in one,
//               or without the right: nothing, for its client knows it too; but 3.3.5a's is told that it is in no group, and all are told
//               why their guild does not hear them. A raid warning is not heard in a battle. In the language it is spoken in; in a
//               channel, the one all understand
//   ignored     who ignores the author hears nothing of it (People.h). Of a whisper, its author has its own line back, then is told so
//
// What it asks of its channels goes on in Channels.h, of its friends and of /who in People.h, of its group in Groups.h, of its guild in
// Guilds.h, of the dungeon finder in DungeonFinder.h: all after the same wait.
//
// One for each realm. One thread.
#pragma once

#include "social/core/Accounts.h"
#include "social/core/Channels.h"
#include "social/core/Distributor.h"
#include "social/core/Groups.h"
#include "social/core/Guilds.h"
#include "social/core/Mirrors.h"
#include "social/core/People.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"
#include "social/lfg/DungeonFinder.h"

#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <span>
#include <unordered_map>
#include <variant>
#include <vector>

namespace cm::social
{

struct ChatLimits
{
    std::chrono::milliseconds wait{2'000};    // how long a message from a session not yet in presence waits
    std::chrono::milliseconds resume{30'000}; // a channel taken up again: the maps may take longer to come back than the relay
    std::size_t wait_messages = 10'000;   // messages waiting, all sessions together
};

struct ChatCounters
{
    std::uint64_t received = 0;        // ChatSend
    std::uint64_t addons_received = 0; // AddonSend
    std::uint64_t channel_commands = 0; // ChannelCommand
    std::uint64_t people_commands = 0;  // ContactCommand, WhoQuery
    std::uint64_t ignored = 0;          // deliveries skipped: the receiver ignores the sender
    std::uint64_t channel_messages = 0; // ChatSend to a channel, past the sender's checks
    std::uint64_t whispers = 0;        // whispers delivered
    std::uint64_t group_messages = 0;  // party and raid, sent on
    std::uint64_t guild_messages = 0;  // guild and officers
    std::uint64_t addon_groups = 0;    // add-ons, to any of these
    std::uint64_t group_deliveries = 0; // the sessions they reached
    std::uint64_t no_group = 0;        // from one that is in none
    std::uint64_t refused = 0;         // without the right
    std::uint64_t addon_whispers = 0;
    std::uint64_t informs = 0;
    std::uint64_t away_replies = 0;
    std::uint64_t not_found = 0;
    std::uint64_t wrong_faction = 0;
    std::uint64_t muted = 0;
    std::uint64_t language = 0;
    std::uint64_t empty = 0;
    std::uint64_t unsupported = 0;   // chat types not handled
    std::uint64_t waited = 0;        // messages that had to wait for their session
    std::uint64_t wait_resolved = 0; // ... and went on
    std::uint64_t wait_expired = 0;  // ... and were answered chat_unavailable
    std::uint64_t wait_overflow = 0; // could not wait (too many waiting)
    std::uint64_t wait_dropped = 0;  // their relay left
};

class Chat
{
public:
    Chat(Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, People& people, Channels& channels,
        Mirrors const& mirrors, Groups& groups, Guilds& guilds, DungeonFinder& finder, ChatLimits limits = {});

    void on_chat(ProcessId relay, link::msg::ChatSend message, Clock::time_point now);
    void on_addon(ProcessId relay, link::msg::AddonSend message, Clock::time_point now);
    void on_channel(ProcessId relay, link::msg::ChannelCommand message, Clock::time_point now);
    void on_contact(ProcessId relay, link::msg::ContactCommand message, Clock::time_point now);
    void on_who(ProcessId relay, link::msg::WhoQuery message, Clock::time_point now);
    void on_group(ProcessId relay, link::msg::GroupCommand message, Clock::time_point now);
    void on_guild(ProcessId relay, link::msg::GuildCommand message, Clock::time_point now);
    void on_dungeon(ProcessId relay, link::msg::DungeonCommand message, Clock::time_point now);
    // These characters entered presence (or changed route, or their lists came): what waits for them is tried again.
    void entered(std::span<const Guid> guids, Clock::time_point now);
    // Waits past their time are answered `chat_unavailable`.
    void tick(Clock::time_point now);
    // The relay's link is gone: what waits for its sessions is dropped.
    void relay_gone(ProcessId relay);

    [[nodiscard]] ChatCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] std::size_t waiting() const noexcept { return m_waiting_count; }

private:
    using Message = std::variant<link::msg::ChatSend, link::msg::AddonSend, link::msg::ChannelCommand,
                                 link::msg::ContactCommand, link::msg::WhoQuery, link::msg::GroupCommand,
                                 link::msg::GuildCommand, link::msg::DungeonCommand>;
    struct Waiting
    {
        ProcessId relay = 0;
        Message message;
        Clock::time_point until{};
    };

    // The sender, when the message's origin is right.
    [[nodiscard]] Player const* origin(ProcessId relay, Message const& message) const;
    void take(ProcessId relay, Message message, Clock::time_point now);
    void handle(Player const& sender, Message const& message, Clock::time_point now);
    void whisper(Player const& sender, link::msg::ChatSend const& message, Clock::time_point now);
    void channel(Player const& sender, link::msg::ChatSend const& message, Clock::time_point now);
    // The sender's checks of a message it speaks (mute, language): false when it was answered with a notice.
    bool may_speak(Player const& sender, std::uint32_t language, Clock::time_point now);
    void addon_whisper(Player const& sender, link::msg::AddonSend const& message);
    // Party, raid, guild, officers.
    void say_to_group(Player const& sender, link::msg::ChatSend const& message, Clock::time_point now);
    void addon_to_group(Player const& sender, link::msg::AddonSend const& message);
    // Who hears it, its author too; nobody when it may not say it.
    [[nodiscard]] std::vector<link::msg::Route> hearers_in_group(Player const& sender, link::msg::ChatType type);
    [[nodiscard]] std::vector<link::msg::Route> hearers_in_guild(Player const& sender, link::msg::ChatType type);
    // Whether the message may go on now: what is about friends, a group or a guild waits for them to be known.
    [[nodiscard]] std::chrono::milliseconds wait_of(Message const& message) const;
    [[nodiscard]] bool ready(Player const& sender, Message const& message) const;
    // The receiver of a whisper from `sender`, or the notice that answers it (already sent).
    [[nodiscard]] Player const* receiver(Player const& sender, std::string const& target);
    void notice(link::msg::Route const& to, link::msg::SystemKind kind, std::string name = {},
                std::uint32_t remaining_ms = 0);
    void unavailable(ProcessId relay, Message const& message);

    Distributor& m_distributor;
    Accounts const& m_accounts;
    Presence const& m_presence;
    RealmRules const& m_rules;
    People& m_people;
    Channels& m_channels;
    Mirrors const& m_mirrors;
    Groups& m_groups;
    Guilds& m_guilds;
    DungeonFinder& m_finder;
    ChatLimits m_limits;
    std::unordered_map<Guid, std::deque<Waiting>> m_waiting; // by the character that speaks
    std::size_t m_waiting_count = 0;
    ChatCounters m_counters;
};

} // namespace cm::social
