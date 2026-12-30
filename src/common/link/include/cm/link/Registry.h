// SPDX-License-Identifier: MIT
// The registration list: every family of messages of the link, one entry each.
//
// A family is a header (msg/<Family>.h for the families of protocol 3) and a TypeList of its payload types: messages,
// their replies, and the records they carry. Adding a family = its header, plus its include and its list below;
// nothing else changes. From this one list come:
//   - AllPayloads: every payload type, walked by the round-trip tests and the fuzzer;
//   - registered_messages: every message (a payload with an opcode), sorted by opcode, with its name, class and
//     priority; checked at compile time: no opcode twice, no message without a class;
//   - to_string(Opcode) and find_message(), for logs and diagnostics.
#pragma once

#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Control.h>
#include <cm/link/msg/Placement.h>
#include <cm/link/msg/Realm.h>
#include <cm/link/msg/Session.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/link/msg/StoreClient.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreEconomy.h>
#include <cm/link/msg/StoreGuildBank.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/link/msg/StoreName.h>
#include <cm/link/msg/StoreScreen.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialMap.h>
#include <cm/link/msg/SocialPeople.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/link/msg/Supervision.h>
#include <cm/link/msg/World.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace cm::link
{

// ---- The registration list ----
using Families = TypeList<msg::ControlFamily,     // 0x00xx: link control and acknowledgements
                          msg::SupervisionFamily, // 0x01xx: supervision and processes
                          msg::SessionFamily,     // 0x0Axx: relay <-> the login service: sessions, account lock, queue, facts
                          msg::RealmFamily,       // 0x0Bxx: realms (RealmSettings for now)
                          msg::PlacementFamily,   // 0x0Bxx: placement, map leases, directory, transfers (L10, L11)
                          msg::CentrePeersFamily, // 0x0Cxx: the login service -> the store: peer registry, sessions, deaths
                          msg::WorldFamily,       // 0x0Dxx: playing: relay <-> map, the worlds a map has
                          msg::StoreLeaseFamily,  // 0x10xx: character leases, loads in rows, refusals (map <-> the store)
                          msg::StoreWriteFamily,  // 0x11xx: character writes (map -> the store)
                          msg::StoreIdFamily,     // 0x12xx: durable identifiers (map -> the store)
                          msg::StoreEconomyFamily, // 0x13xx: economy actions, their common records (map -> the store)
                          msg::StoreMailFamily,   // 0x1301-0x1307, 0x1402, 0x1707: the mail, its notices, texts
                          msg::StoreAuctionFamily, // 0x1310-0x1315, 0x1510-0x1512: the auction house, its mirror
                          msg::StoreGuildBankFamily, // 0x1320-0x1326, 0x1330-0x1333, 0x1520: guild bank, charters
                          msg::StoreOrderFamily,  // 0x14xx: orders, apply to the character (map <-> the store)
                          msg::StoreScreenFamily, // 0x17xx: the character screen (relay -> the store)
                          msg::StoreClientFamily, // 0x1705-0x1706, 0x170A-0x170B: client data, tutorials (relay -> the store)
                          msg::StoreTicketFamily, // 0x1640-0x1642: GM tickets (relay -> the store)
                          msg::StoreNameFamily,   // 0x1650: the name of any character (map -> the store)
                          msg::StoreTicketAlertFamily, // 0x1850: the store -> the social service, the relay: a ticket changed
                          msg::SocialStoreFamily, // 0x18xx: the social service <-> the store: the mirrors of groups and guilds
                          msg::StoreLoginFamily,  // 0x19xx: the login service <-> the store: leases, character counts
                          msg::SocialRelayFamily, // 0x20xx: relay <-> the social service: chat (whispers for now)
                          msg::SocialGuildFamily, // 0x2006, 0x2087: relay <-> the social service: guilds
                          msg::SocialGroupFamily, // 0x1820, 0x2005, 0x2086, 0x2201: groups
                          msg::SocialDungeonFamily, // 0x2007, 0x2088: relay <-> the social service: the dungeon finder
                          msg::SocialCalendarFamily, // 0x1830, 0x2008, 0x2089: relay <-> the social service -> the store: the calendar
                          msg::SocialMapFamily,   // 0x21xx: map -> the social service: presence, game facts, channels' data
                          msg::SocialPeopleFamily, // 0x2003-0x2004, 0x2084-0x2085, 0x208C-0x208D: contacts, who, announcements
                          msg::SocialAnnounceFamily, // 0x2202: map -> the social service: announcements
                          msg::SocialContactsFamily, // 0x1810-0x1811, 0x1890: the social service <-> the store: friends, ignores
                          msg::StoreDataRecords   // the store's records (no opcode): image, difference, orders...
                          >;

namespace detail
{

template <class... Lists>
struct Flatten
{
    using type = TypeList<>;
};

template <class... A, class... Rest>
struct Flatten<TypeList<A...>, Rest...>
{
    using type = decltype(concat_lists(TypeList<A...>{}, typename Flatten<Rest...>::type{}));
};

template <class List>
struct FlattenFamilies;

template <class... F>
struct FlattenFamilies<TypeList<F...>>
{
    using type = typename Flatten<F...>::type;
};

} // namespace detail

// Every payload type of every family.
using AllPayloads = typename detail::FlattenFamilies<Families>::type;

// A registered message.
struct MessageInfo
{
    Opcode opcode{};
    std::string_view name;
    MessageClass message_class = MessageClass::control;
    Priority priority = Priority::p0;
    bool request = false; // a request (with a Reply), or a notification
};

namespace detail
{

template <class T>
constexpr void add_message(MessageInfo* table, std::size_t& count)
{
    if constexpr (HasOpcode<T>)
    {
        static_assert(Classified<T>, "every message declares its class (static constexpr MessageClass message_class)");
        table[count++] = MessageInfo{T::opcode, message_name<T>(), T::message_class, priority_of<T>(), Request<T>};
    }
}

template <class... T>
constexpr auto message_table(TypeList<T...>)
{
    // Lists, and no fold: Clang nests one no deeper than 256.
    constexpr std::array<bool, sizeof...(T)> has_opcode{HasOpcode<T>...};
    constexpr auto size = static_cast<std::size_t>(std::ranges::count(has_opcode, true));
    std::array<MessageInfo, size> table{};
    std::size_t count = 0;
    [[maybe_unused]] std::array<bool, sizeof...(T)> const each{(add_message<T>(table.data(), count), true)...};
    std::ranges::sort(table, {}, &MessageInfo::opcode);
    return table;
}

} // namespace detail

// Every registered message, sorted by opcode.
inline constexpr auto registered_messages = detail::message_table(AllPayloads{});

static_assert(std::ranges::adjacent_find(registered_messages, {}, &MessageInfo::opcode) ==
                  registered_messages.end(),
              "two registered messages share an opcode");
static_assert(std::ranges::none_of(registered_messages,
                                   [](const MessageInfo& info) { return raw(info.opcode) == 0; }),
              "opcode 0 is reserved");

// The registered message with this opcode, or null.
[[nodiscard]] constexpr const MessageInfo* find_message(Opcode opcode) noexcept
{
    auto const it = std::ranges::lower_bound(registered_messages, opcode, {}, &MessageInfo::opcode);
    return it != registered_messages.end() && it->opcode == opcode ? &*it : nullptr;
}

} // namespace cm::link
