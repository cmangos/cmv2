// SPDX-License-Identifier: MIT
// The channels of a realm: those of the game and the players' own, who is in them, and who rules them.
//
// A channel of the game is its number in the client's data, the zone when it has one, and the faction: never its name, which each
// client has in its own language. One General for each zone; one Trade for all the capitals, which waits outside the cities, and in
// 3.3.5a one LookingForGroup, likewise. A client
// joins them once, when its interface loads; then the server renames them as the player moves (you_joined again), or makes a place wait
// (you_left, suspended). They follow the zone of the player (present()). But 1.12.1's client does it all itself: it leaves and joins at
// each zone, says which, and is never moved.
//
// A player's own channel is its name, whatever the case. Who makes it owns it; when the owner leaves, a moderator does, or
// anyone, the smallest number first: the oldest character of the realm. It goes with its last member, its password, moderators and bans with it. The password of who makes it is the channel's. A game master
// rules any channel, comes in past a password or a ban, cannot be banned, and comes and goes unseen by the players; muted, it is
// silent like anyone.
//
// Nothing is on a disk. When this service starts again, the relays bring back who was in which channel, with what rights and which
// password (resume): the channel is made anew. Until everyone had the time to come back, one without its owner waits for it. What is
// lost then: the bans, and whether it was moderated or announced its members.
//
// One for each realm. One thread.
#pragma once

#include "social/core/Accounts.h"
#include "social/core/Distributor.h"
#include "social/core/GameData.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"

#include <cm/link/msg/Social.h>

#include <chrono>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace cm::social
{

struct ChannelOptions
{
    std::uint8_t gm_level = 2;      // accounts of this security or more moderate every channel
    bool silent_gm = true;          // ... join and leave without notice, unseen by players in lists
    std::size_t max_per_player = 20; // channels of a player (the client has 10 slots); beyond: refused
    std::chrono::milliseconds owner_wait{30'000}; // a channel brought back waits this long for its owner
};

struct ChannelCounters
{
    std::uint64_t commands = 0;
    std::uint64_t joins = 0;
    std::uint64_t leaves = 0;
    std::uint64_t renames = 0;    // seats moved to another zone's channel
    std::uint64_t suspends = 0;   // seats suspended (a city channel outside the cities)
    std::uint64_t messages = 0;   // channel messages delivered
    std::uint64_t refused = 0;    // commands and messages answered with an error notice
    std::uint64_t created = 0;    // custom channels made
    std::uint64_t removed = 0;    // custom channels removed when their last member left
    std::uint64_t resumed = 0;    // brought back by a relay
    std::uint64_t no_data = 0;    // a channel of the game asked before a map told of them
};

class Channels
{
public:
    Channels(Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, ChannelOptions options = {});
    Channels(Channels const&) = delete;
    Channels& operator=(Channels const&) = delete;
    ~Channels();

    // Whether `receiver` ignores `sender` (P3): their messages skip it. Empty: nobody ignores anybody.
    using IgnoresOf = std::function<bool(Guid receiver, Guid sender)>;
    void set_ignores(IgnoresOf ignores) { m_ignores = std::move(ignores); }
    // What the map gives of the client's data; until then, the channels of the game are not there. Every seat follows.
    void set_data(GameData data);
    [[nodiscard]] GameData const* data() const noexcept { return m_data ? &*m_data : nullptr; }
    // The first link of a relay since we started: what it brings back is taken as it says. On a later one we know better.
    void set_resuming(bool on) noexcept { m_resuming = on; }

    // A session's command, its origin checked (the sender is in presence, on this relay).
    void command(Player const& sender, link::msg::ChannelCommand const& command, Clock::time_point now);
    // A channel message, the sender's checks done (mute, language, text cut and not empty).
    void say(Player const& sender, link::msg::ChatSend const& message, std::string text);
    // The player entered, or its facts changed: its seats follow its zone and faction.
    void present(Guid guid);
    // The player went offline: out of every channel.
    void offline(Guid guid);
    // The realm's rules changed: every seat follows.
    void rules_changed();
    // Channels whose owner did not come back.
    void tick(Clock::time_point now);

    [[nodiscard]] ChannelCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] std::size_t channel_count() const noexcept { return m_channels.size(); }
    [[nodiscard]] std::size_t player_count() const noexcept { return m_players.size(); }
    // The members of a channel (tests, status): a game channel by its key, a custom one by its name.
    [[nodiscard]] std::vector<Guid> members(std::uint8_t team, std::uint32_t number, std::uint32_t zone,
                                            std::string const& name = {}) const;

private:
    struct Key
    {
        std::uint8_t team = 0; // 0 both factions, 1 Alliance, 2 Horde
        std::uint32_t number = 0; // 0: custom
        std::uint32_t zone = 0;
        std::string name_key;     // custom
        auto operator<=>(Key const&) const = default;
    };
    struct Member
    {
        std::uint64_t order = 0;
        bool muted = false;
    };
    struct Channel
    {
        Key key;
        std::string name;
        std::string password;
        bool announcements = true;
        bool moderated = false;
        Guid owner = 0;
        std::set<Guid> moderators;
        std::map<Guid, std::string> bans; // their names, for `unban`
        std::map<Guid, Member> members;
        std::optional<Clock::time_point> owner_due; // brought back without its owner: until then
        [[nodiscard]] bool custom() const noexcept { return key.number == 0; }
    };
    struct Seat
    {
        Channel* channel = nullptr; // null: suspended
        std::uint32_t zone = 0;     // the area its slot is named after
        std::uint64_t order = 0;
    };
    struct Seats
    {
        std::map<std::uint32_t, Seat> game; // by number
        std::set<Channel*> custom;
    };
    // Where a game channel is for a player now: its key, or why it is not offered.
    struct Place
    {
        link::msg::ChannelEventKind refusal = link::msg::ChannelEventKind::you_joined; // you_joined: offered
        Key key;
    };

    [[nodiscard]] bool gm(Player const& player) const;
    [[nodiscard]] bool hidden(Guid guid) const; // a silent game master
    [[nodiscard]] std::uint8_t team_of(Player const& player) const;
    // `zone`: where its client says it is.
    [[nodiscard]] Place place(Player const& player, GameChannel const& channel, std::uint32_t zone) const;
    [[nodiscard]] static link::msg::ChannelRef ref(Channel const& channel);
    [[nodiscard]] std::uint8_t flags(Channel const& channel, Guid guid) const;
    [[nodiscard]] link::msg::ChannelMember member_of(Channel const& channel, Guid guid) const;
    [[nodiscard]] std::string name_of(Guid guid) const;
    [[nodiscard]] Player const* online(Guid guid) const;
    [[nodiscard]] std::vector<link::msg::Route> routes(Channel const& channel, Guid but = 0) const;

    Channel& game_channel(Key const& key);
    Channel* custom_channel(Key const& key);
    // The channel a command names, for this sender (its seat for a game channel); null when it is not a member.
    Channel* named(Player const& sender, link::msg::ChannelRef const& ref);

    void tell(Player const& to, link::msg::ChannelEvent event);
    void refuse(Player const& to, link::msg::ChannelRef channel, link::msg::ChannelEventKind kind,
                std::string name = {});
    void broadcast(Channel const& channel, link::msg::ChannelEvent event, Guid but = 0);

    void join(Player const& sender, link::msg::ChannelCommand const& command);
    void join_game(Player const& sender, link::msg::ChannelRef const& wanted);
    void join_custom(Player const& sender, std::string const& name, std::string const& password);
    void resume(Player const& sender, link::msg::ChannelCommand const& command, Clock::time_point now);
    void leave(Player const& sender, link::msg::ChannelRef const& ref);
    // Puts the player in the channel (and tells), or takes it out of it.
    void enter(Channel& channel, Player const& player, std::uint64_t order, bool tell_player);
    void exit(Channel& channel, Guid guid, bool notify_others);
    // `leaving`: the old one, on its way out: it is not told.
    void new_owner(Channel& channel, Guid owner, bool announce, Guid leaving = 0);
    [[nodiscard]] static Guid successor(Channel const& channel, Guid leaving); // who has it once this one is gone
    [[nodiscard]] static Guid longest(Channel const& channel); // its member since the longest time, when it is made anew without its owner
    // A channel without a member goes.
    void forget_if_empty(Channel* channel);
        // The player's seats moved to where it is now.
    void follow(Player const& player, Seats& seats);

    void moderate(Player const& sender, link::msg::ChannelCommand const& command);
    void set_flag(Player const& sender, Channel& channel, std::string const& target, std::uint8_t flag, bool set);
    void kick(Player const& sender, Channel& channel, std::string const& target, bool ban);

    Distributor& m_distributor;
    Accounts const& m_accounts;
    Presence const& m_presence;
    RealmRules const& m_rules;
    ChannelOptions m_options;
    IgnoresOf m_ignores;
    std::optional<GameData> m_data;
    bool m_resuming = false;
    std::map<Key, std::unique_ptr<Channel>> m_channels;
    std::unordered_map<Guid, Seats> m_players;
    std::unordered_map<Guid, AccountId> m_account_of; // members' accounts, for their security
    std::unordered_map<Guid, std::string> m_names;     // names seen, for owners and bans not online
    std::uint64_t m_order = 0;
    ChannelCounters m_counters;
};

// Whether a custom channel may be named so: 1 to 31 characters of valid UTF-8, no space nor control character, no digit
// at its head: a client takes that for the number of a channel.
[[nodiscard]] bool valid_channel_name(std::string_view name);

} // namespace cm::social
