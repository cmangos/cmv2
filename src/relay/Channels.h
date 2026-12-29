// SPDX-License-Identifier: MIT
// The chat channels, between a client and the social service. Nothing is decided here: it is translated.
//
// A client finds its place in a channel by the full name it gave, in its own language; on the link a channel of the game is a number,
// and a zone. So the names are kept, session by session (ChannelTable), and used both ways: two clients of two languages are in the
// same General, each with its name.
//
// The channels of the game, as the official servers show them:
//   - the client joins them once, when its interface loads; the answer has the name it gave
//   - at each zone the social service moves its places: YOU_JOINED under the new name, made here from the data of the client in the
//     language it spoke; a channel of the cities left with the city: YOU_LEFT, suspended, its place kept until the next city
//   - one that cannot be joined now (Trade outside a city, LookingForGroup, a service that is away): nothing is said, the place waits
//   - 1.12.1's client has no number to give: its names say the channel and the zone, and it leaves and joins at each zone by itself
//
// The client asks only once: what stays without an answer is asked again here, after 5 s, then twice as long each time, up to a minute.
// A /leave of one of them is answered at once, and sent again until the social service heard it.
//
// On a new link to the social service, which may have started again: the channels of the game are all asked again; the players' own are
// taken up as they were, with their password and the rights their player had (resume). The client is told only of what changed.
//
// A member's rights, as the client reads them: owner, moderator, and 0x04 the right to chat, without which a `#` is before its name.
#pragma once

#include "game/client/packets/Channel.h"
#include "game/client/packets/Chat.h"
#include <cm/link/msg/Social.h>
#include "gamedata/GameChannels.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::relay
{

// The most channels a session's table holds: the client has 10 slots; a join not answered yet holds one too. Past it,
// a join is still asked, not noted: its events are written with the social service's name of the channel.
inline constexpr std::size_t max_session_channels = 16;

// A join of a player's own channel that gets no answer is closed: THROTTLED ("please wait"), then YOU_LEFT. Else its client would keep
// one of its ten places for it until it logs in again.
inline constexpr std::chrono::seconds join_answer_timeout{5};
// How long the social service keeps a request of a player it was not told of yet: a younger one is not what a `chat_unavailable` answers.
inline constexpr std::chrono::seconds presence_wait{2};
// A channel of the game's join that waits, asked again: after this long, doubled at each ask up to the most.
inline constexpr std::chrono::seconds first_ask_again{5};
inline constexpr std::chrono::seconds most_ask_again{60};

// The case does not count, as for the social service.
[[nodiscard]] bool same_channel_name(std::string_view a, std::string_view b);

// What the client's name of a channel of the game says besides its number.
struct ChannelSaid
{
    std::uint32_t zone = 0; // 1.12.1's
    std::size_t language = 0;
};

class ChannelTable
{
public:
    using Time = std::chrono::steady_clock::time_point;

    enum class State : std::uint8_t
    {
        waiting,   // its join not answered, or not placed yet; the client's slot is pending
        joined,
        suspended, // a city channel outside the cities: the slot kept, in no channel
        left,      // a channel of the game its client left: no slot any more, the social service's answer still to come (its
                   // `ask`: the leave is to be sent again)
    };

    struct Entry
    {
        std::uint32_t game = 0; // the game data's channel number; 0: a custom channel
        std::string name;       // the full name the client holds: as it gave it, or as last renamed
        State state = State::waiting;
        Time asked{};           // its client's join (a channel of the game's: on this link to the social service)
        // A channel of the game:
        std::uint32_t zone = 0;       // where it was last joined (ChannelRef::zone); 0: nowhere yet
        std::uint32_t said_zone = 0;  // where its client says it is: 1.12.1's
        std::size_t language = 0;     // of the names it gives
        std::string old_name;         // before its last renaming: a line sent meanwhile still names it so
        bool ask = false;             // a join is owed an answer: asked again until the social service says where the seat is
        bool asked_by_relay = false;  // waiting, and asked again since: the zone its client named may be left behind
        std::uint8_t leaves = 0;      // the leaves the social service is to answer (`you_left`, `not_member`), not shown...
        Time leaves_until{};          // ...until then
        // A player's own channel, for a social service that starts again:
        std::string password;         // the one that opened it
        std::string next_password;    // the one it gives it, until it is told that it is done
        std::uint8_t rights = 0;      // link::msg::channel_flag bits
    };

    // Its player: what is said of it is its own.
    explicit ChannelTable(std::uint32_t self) : m_self(self) {}
    ChannelTable() = default;

    // A join asked by the client: noted, not yet answered (kept as it is when already there). False: the table is full.
    bool joining(std::uint32_t game, std::string_view name, Time now = {}, std::string_view password = {}, ChannelSaid said = {});
    // It gives its channel another password.
    void new_password(link::msg::ChannelRef const& channel, std::string_view password);
    // The players' own channels it is in.
    [[nodiscard]] std::vector<Entry> own() const;
    // The channel's join is asked and not answered yet.
    [[nodiscard]] bool pending(link::msg::ChannelRef const& channel) const;
    // The custom channels' joins not answered, asked at `before` or earlier, taken out of the table (to be closed:
    // join_answer_timeout).
    [[nodiscard]] std::vector<Entry> take_pending(Time before);
    // The channel a client's name stands for: its entry's (a channel of the game by its number), else a custom channel
    // of that name.
    [[nodiscard]] link::msg::ChannelRef channel(std::string_view name) const;
    // The name this session's client holds for a channel: its entry's; a custom channel not held, the event's (the
    // name as created: the client finds its slot whatever the case); a channel of the game not held: none.
    [[nodiscard]] std::optional<std::string_view> name(link::msg::ChannelRef const& channel) const;
    // the social service's event about one of the session's channels: the table kept as the client keeps its slots (you_joined
    // holds it, under its new name when it is a renaming; you_left (not suspended) and the refusals that free the
    // client's slot drop it). Returns the name the event is shown under; none: this client is not told of it.
    // `data`: the client's data of the node, null without it.
    std::optional<std::string> apply(link::msg::ChannelEvent const& event,
                                     gamedata::GameChannels const* data = nullptr,
                                     Time now = std::chrono::steady_clock::now());

    // A channel of the game its client leaves: its slot freed at once; returns the name the client is told. None: no
    // such slot. `sent`: the leave is on its way to the social service.
    std::optional<std::string> leave(std::uint32_t game, bool sent, Time now);
    // the social service answered `chat_unavailable`: the leaves it may be about are no longer awaited, but sent again.
    void unavailable(Time now);

    // A new link to the social service: every slot of the game is to be asked, now; the last one's answers are no longer awaited.
    void new_link();
    // There are joins or leaves to ask now. A single test for a session without any.
    [[nodiscard]] bool asks_due(Time now) const noexcept { return m_asking && now - m_asked >= m_delay; }
    // The leaves to send again, by number, sent now. Before take_asks.
    [[nodiscard]] std::vector<std::uint32_t> take_leaves(Time now);
    // Those joins, by number, asked now; not one its client asked itself less than first_ask_again ago (its answer is
    // to come, under the name its client gave).
    [[nodiscard]] std::vector<link::msg::ChannelRef> take_asks(Time now);
    // A join or a leave of a channel of the game was sent within join_answer_timeout: a `chat_unavailable` may be its.
    [[nodiscard]] bool requested_lately(Time now) const noexcept { return now - m_requested <= join_answer_timeout; }

    [[nodiscard]] std::vector<Entry> const& entries() const noexcept { return m_entries; }

private:
    [[nodiscard]] static bool holds(Entry const& entry, link::msg::ChannelRef const& channel) noexcept;
    // The slot the client holds (none once left).
    [[nodiscard]] Entry const* find(link::msg::ChannelRef const& channel) const;
    // The entry of a channel of the game, left or not.
    [[nodiscard]] Entry* game_entry(std::uint32_t game);
    std::optional<std::string> apply_game(link::msg::ChannelEvent const& event, gamedata::GameChannels const* data,
                                          Time now);
    // you_joined of a slot held: its new state, and the name to show; none: nothing changed for the client.
    std::optional<std::string> placed(Entry& slot, std::uint32_t zone, gamedata::GameChannels const* data);

    std::uint32_t m_self = 0;
    std::vector<Entry> m_entries; // at most max_session_channels
    // The joins to ask again: one clock for the session.
    bool m_asking = false; // some entry may have `ask`
    Time m_asked{};        // the last ask
    std::chrono::seconds m_delay = first_ask_again;
    Time m_requested{};    // the last join or leave of a channel of the game
};

// The client's request of a channel (but join and leave) and its verb on the link; none for an opcode that is not one.
struct ChannelOpcode
{
    client::Opcode opcode;
    link::msg::ChannelVerb verb;
    bool with_argument; // the request names a player (or a password) after the channel
};
// Those of this version.
[[nodiscard]] std::vector<ChannelOpcode> channel_opcodes();

// A client's name of a channel, a player's name or a password made fit for the link (link::sanitize_text, bounded).
[[nodiscard]] std::string channel_text(std::string_view text);
[[nodiscard]] std::string channel_password(std::string_view text);

// A member's rights for the client (link::msg::channel_flag → client::member_flags).
[[nodiscard]] std::uint8_t client_member_flags(std::uint8_t flags) noexcept;
// A channel's flags for the client: those of a player's own, or from the data of the client.
[[nodiscard]] std::uint8_t client_channel_flags(link::msg::ChannelRef const& channel,
                                                gamedata::GameChannels const* data = nullptr);

// the social service's channel event for one session's client, the channel named as that client holds it (`name`). None: an
// event the client has no packet for in this version.
[[nodiscard]] std::optional<client::ChatPacket> render(link::msg::ChannelEvent const& event, std::string_view name,
                                                       gamedata::GameChannels const* data = nullptr);
// A channel's line (ChatEvent of type channel) for a client that holds the channel as `name`.
[[nodiscard]] cm::expected<std::optional<client::ChatPacket>, std::string> render_channel_line(
    link::msg::ChatEvent const& event, std::string_view name);

} // namespace cm::relay
