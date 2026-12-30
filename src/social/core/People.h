// SPDX-License-Identifier: MIT
// The people of a realm: friends and ignored, who is there, announcements.
//
//   contacts   every change is written by the store first, then applied here and answered (no store: `unavailable`, nothing changed).
//              Looked at before: not oneself, not there already, how many the client can hold, the other faction. Friends that come
//              into the world by a login, or leave it, are told of to those who have them. Whom /who hides from one is offline for it
//   ignored    applied to every message: a whisper is not delivered, and its author is told so; what is said to a channel, a group or
//              a guild skips those who ignore its author. A game master is never ignored
//   who        the players in the world through the filters, by name, those of its faction for a player. An account above
//              `who_gm_level`, or an invisible game master, is hidden from lower accounts. /whois: for `whois_level` and above
//   notices    to a realm, a faction, a zone, or the game masters
//
// One for each realm. One thread.
#pragma once

#include "social/core/Accounts.h"
#include "social/core/Contacts.h"
#include "social/core/Distributor.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"

#include <cm/link/msg/Realm.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialPeople.h>
#include <cm/link/msg/StoreTicket.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cm::social
{

struct PeopleLimits
{
    ContactLimits contacts;
    std::size_t who_rows = 50;     // what the clients keep
    std::uint8_t who_gm_level = 3; // accounts above it are not listed to lower ones
    std::uint8_t whois_level = 3;
};

struct PeopleCounters
{
    std::uint64_t contact_commands = 0;
    std::uint64_t contact_writes = 0;   // sent to the store
    std::uint64_t contact_refused = 0;  // answered without a write (a check, or the store unreachable)
    std::uint64_t statuses = 0;         // friend statuses delivered (holders)
    std::uint64_t ignored = 0;          // whispers not delivered: the receiver ignores the sender
    std::uint64_t who = 0;
    std::uint64_t whois = 0;
    std::uint64_t whois_refused = 0;
    std::uint64_t announcements = 0;
    std::uint64_t announced = 0;        // the sessions they reached
};

class People
{
public:
    // A character's guild name (empty: none, or not known).
    using GuildNameOf = std::function<std::string(Guid)>;
    // Sends a write to the store: false without a link. `done` gets the answer, or nothing (the link failed).
    using StoreWrite = std::function<bool(link::msg::ContactWrite const&,
                                          std::function<void(std::optional<link::msg::ContactWritten>)>)>;

    People(RealmId realm, Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules,
        PeopleLimits limits = {});

    void set_store(StoreWrite write) { m_store = std::move(write); }
    void set_guild_names(GuildNameOf names) { m_guild_names = std::move(names); }
    [[nodiscard]] Contacts& contacts() noexcept { return m_contacts; }
    [[nodiscard]] Contacts const& contacts() const noexcept { return m_contacts; }

    // ---- From the relays, once the session's origin is checked (Chat) ----
    void contact(Player const& sender, link::msg::ContactCommand const& command);
    void who(Player const& sender, link::msg::WhoQuery const& query);
    // Whether a contact command of `guid` may be handled now (its list held, or no link to wait for).
    [[nodiscard]] bool contacts_ready(Guid guid) const;
    // Whether `receiver` ignores `sender` (a game master's account never is).
    [[nodiscard]] bool ignores(Guid receiver, Player const& sender) const;
    // A whisper not delivered for it: `ignoring_you` to the sender.
    void whisper_ignored(Player const& sender, Player const& receiver);

    // ---- Presence ----
    // In the world (a login, a move, a resync): its list asked if not held. `login`: its friends' holders are told.
    void entered(Guid guid, bool login);
    // Its facts did: a game master who hides or shows itself comes and goes for its friends, and in 3.3.5a they learn where anyone goes, and
    // that it is away.
    void changed(Guid guid);
    // Gone from the world (its friends' holders told), its list dropped.
    void offline(Guid guid);
    // the store's ContactGone: the holders in the world get their list again.
    void gone(link::msg::ContactGone const& gone);

    // ---- Announcements ----
    void announce(link::msg::Announce const& announce);
    void ticket(link::msg::TicketAlert const& alert); // said to the game masters who play

    [[nodiscard]] PeopleCounters const& counters() const noexcept { return m_counters; }

private:
    struct Seen // of one in the world, as its friends were last told: when it goes, nothing else says it any more
    {
        AccountId account = 0;
        link::Faction faction = link::Faction::alliance;
        bool gm_visible = true;
        std::uint32_t zone = 0;
        bool afk = false;
        bool dnd = false;
        friend bool operator==(Seen const&, Seen const&) = default;
    };

    [[nodiscard]] link::msg::Contact view(Player const& holder, link::msg::StoredContact const& row) const;
    [[nodiscard]] link::msg::StoredContact const* row_named(Contacts::List const& list, Guid guid,
                                                                std::string const& name) const;
    void send_list(Guid holder);
    void result(Player const& to, link::msg::ContactResult result, std::string_view name = {},
                std::optional<link::msg::Contact> contact = std::nullopt, Level level = Level::system);
    void write(Player const& sender, link::msg::ContactWrite const& request,
               link::msg::ContactResult success);
    [[nodiscard]] static Seen seen(Player const& player);
    // Whether /who, or its list of friends, shows it to this one.
    [[nodiscard]] bool shown(Player const& viewer, Guid guid, Seen const& it, Together what) const;
    // Those in the world who have it as a friend, and to whom it is shown; in order.
    [[nodiscard]] std::vector<Guid> who_see(Guid guid, Seen const& it) const;
    void tell_friends(Guid guid, link::msg::ContactEventKind what, bool online, std::vector<Guid> const& holders);

    RealmId m_realm;
    Distributor& m_distributor;
    Accounts const& m_accounts;
    Presence const& m_presence;
    RealmRules const& m_rules;
    PeopleLimits m_limits;
    Contacts m_contacts;
    StoreWrite m_store;
    GuildNameOf m_guild_names;
    std::unordered_map<Guid, Seen> m_seen;
    PeopleCounters m_counters;
};

} // namespace cm::social
