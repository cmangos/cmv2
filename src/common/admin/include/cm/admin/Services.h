// SPDX-License-Identifier: MIT
// Who answers what: the six roles of the centre, the socket of each in the data directory, and the one that answers each
// domain of commands. They are all the same program, so the command line never asks anyone.
//
//     cm account create bob      account.* -> login      -> <data>/login.sock
//     cm char show Maria         char.*    -> store      -> <data>/store.sock
//     cm player list             player.*  -> map        -> <data>/map.sock
//     cm channel list            channel.* -> social     -> <data>/social.sock
//     cm status --service relay  -> relay      -> <data>/relay.sock
//     cm web account list        web.*     -> web        -> <data>/web.sock
//     cm service restart store   service.* -> supervisor -> <data>/supervisor.sock
//     cm log level store debug   log.*     -> supervisor (its services); a game process: process.log.* -> login
//     cm status                  every one, then one view
//     cm setting list --service login   setting.* and api.*: each has its own; one is named
//
// No command goes through the supervisor to reach another: the accounts can be administered while it is stopped.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace cm::admin
{

enum class Service : std::uint8_t
{
    supervisor, // launches the others and watches them (service.*)
    login,      // accounts, bans, realms, nodes, placement, sessions
    store,      // characters and their economy
    social,     // chat channels, presence, queues
    web,        // the administration page
    relay,      // the door of the game: the clients, from the choice of a realm on
    map,        // the worlds the players are in
};

inline constexpr std::array<Service, 7> all_services{
    Service::supervisor, Service::login, Service::store, Service::social, Service::web, Service::relay, Service::map};

// "login": the word the command line takes (`--service login`, `service restart login`), and that a log shows.
[[nodiscard]] constexpr std::string_view to_string(Service service) noexcept
{
    switch (service)
    {
    case Service::supervisor:
        return "supervisor";
    case Service::login:
        return "login";
    case Service::store:
        return "store";
    case Service::social:
        return "social";
    case Service::web:
        return "web";
    case Service::relay:
        return "relay";
    case Service::map:
        return "map";
    }
    return "?";
}
[[nodiscard]] std::optional<Service> parse_service(std::string_view text) noexcept;

// <data_dir>/login.sock
[[nodiscard]] std::filesystem::path socket_path(std::filesystem::path const& data_dir, Service service);

// Who answers a domain.
enum class Reach : std::uint8_t
{
    one,   // a single service: `service`
    every, // every service, and the command line puts the answers together (status)
    named, // every service has its own (setting, api): the command line names the one it means
};

struct Domain
{
    std::string_view name; // the first word of a command: "account" for account.create
    Reach reach = Reach::one;
    Service service = Service::login; // for Reach::one
    std::string_view summary;         // for the command line's help
};

inline constexpr std::array<Domain, 22> domains{{
    {"account", Reach::one, Service::login, "accounts: create, change, show, list, delete"},
    {"ban", Reach::one, Service::login, "bans of accounts and addresses"},
    {"realm", Reach::one, Service::login, "realms and their game settings"},
    {"node", Reach::one, Service::login, "machines: invite, list, revoke"},
    {"process", Reach::one, Service::login, "the game side's processes (relays, maps): list, invite, stop"},
    {"placement", Reach::one, Service::login, "which process hosts which map"},
    {"session", Reach::one, Service::login, "sessions of the game, account locks"},
    {"char", Reach::one, Service::store, "characters"},
    {"guild", Reach::one, Service::store, "guilds"},
    {"ticket", Reach::one, Service::store, "what the players write to the game masters"},
    {"rule", Reach::one, Service::login, "the rules of the game: the original, and what is changed of it"},
    {"store", Reach::one, Service::store, "the vault: its database, its leases"},
    {"player", Reach::one, Service::map, "players in the world: list, disconnect"},
    {"channel", Reach::one, Service::social, "chat channels"},
    {"social", Reach::one, Service::social, "presence, groups, queues"},
    {"web", Reach::one, Service::web, "the administration page: its accounts"},
    {"packets", Reach::one, Service::relay, "what the game's clients send and are sent, written to files"},
    {"service", Reach::one, Service::supervisor, "the services of the centre: list, restart, stop"},
    {"log", Reach::one, Service::supervisor, "the log level of any process, changed at once (cm log level|status)"},
    {"status", Reach::every, Service::supervisor, "the state of every service"},
    {"setting", Reach::named, Service::supervisor, "a service's settings"},
    {"api", Reach::named, Service::supervisor, "a service's API: ping, commands"},
}};

[[nodiscard]] Domain const* find_domain(std::string_view name) noexcept;

// The domain of a command ("realm.setting.set" → realm); nothing for an unknown domain.
[[nodiscard]] Domain const* domain_of_command(std::string_view command) noexcept;

// Whether `service` answers commands of `domain` (Reach::every and Reach::named: every service does).
[[nodiscard]] bool answers(Service service, Domain const& domain) noexcept;

} // namespace cm::admin
