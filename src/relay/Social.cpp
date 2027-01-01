// SPDX-License-Identifier: MIT
#include "relay/Social.h"

#include "relay/Calendar.h"
#include "relay/Channels.h"
#include "relay/Chat.h"
#include "relay/Dungeons.h"
#include "relay/Groups.h"
#include "relay/Guilds.h"
#include "relay/People.h"

#include "game/client/Handlers.h"
#include "game/client/Languages.h"
#include "game/client/Version.h"
#include "game/client/packets/World.h"

#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialPeople.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cm::relay
{

namespace asio = boost::asio;
namespace msg = link::msg;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using Clock = std::chrono::steady_clock;

namespace
{

// What is asked for the players without them: at most so many at a time, 1 000 a second. The social service keeps what it is asked of
// a player it does not know yet, but not for everyone at once.
constexpr std::size_t asks_per_turn = 100;
constexpr std::chrono::milliseconds asks_every{100};
constexpr std::chrono::seconds look_every{1};
constexpr std::size_t max_held = 100;     // for one who comes in
constexpr std::size_t max_held_talk = 50; // what is said takes no more of it: its group and its friends are told once

struct Session
{
    Expansion version = Expansion::classic;
    std::uint8_t realm = 0;
    std::uint32_t character = 0;
    KnownAccount account;
    bool in_world = false; // else on its way
    bool shown = false;    // its client has its own character
    std::vector<ChatPacket> held; // until then
    bool gone = false;     // out, and forgotten as soon as nobody looks at it: a client that is sent something may be cut for it
    ChannelTable channels;
    ContactSession contacts;
    PeopleLimits limits;
    GroupSession group;
    GuildSession guild;
    DungeonSession dungeon;
    CalendarSession calendar;
    FloodGuard flood;
    std::optional<std::size_t> language; // its client's, once it named a zone
    Clock::time_point asked{}; // the last thing its player asked for
    bool queued = false;       // in `asks`
};

} // namespace

struct Social::Impl : std::enable_shared_from_this<Impl>
{
    using Handler = void (Impl::*)(std::uint64_t, Session&, Opcode, std::span<const std::uint8_t>);

    Impl(asio::io_context& given_io, cm::log::Log& given_log, Send given) : io(given_io), log(given_log), to_client(std::move(given)), asks_timer(io), look_timer(io) {}

    asio::io_context& io;
    cm::log::Log& log;
    Send to_client;
    std::shared_ptr<link::Reconnector> reconnector;
    std::shared_ptr<link::Connection> link; // while it is there
    std::shared_ptr<ChannelNames const> names = std::make_shared<ChannelNames const>();
    std::shared_ptr<AllZoneNames const> zones = std::make_shared<AllZoneNames const>();
    std::map<std::uint8_t, rules::Rules> rules; // by realm
    std::array<client::HandlerTable<Handler>, link::expansion_count> tables;
    std::map<std::uint64_t, Session> sessions;
    std::deque<std::uint64_t> asks; // sessions for which something is to be asked
    asio::steady_timer asks_timer;
    asio::steady_timer look_timer;
    bool asking = false;
    bool stopped = false;
    std::string last_error;
    std::uint64_t silenced = 0;

    void open(link::TlsContext const& tls, link::Reconnector::Options options)
    {
        for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        {
            VersionOf const scope{version};
            auto& table = tables.at(static_cast<std::size_t>(version));
            (void)table.on(Opcode::CMSG_MESSAGECHAT, &Impl::on_chat);
            (void)table.on(Opcode::CMSG_TEXT_EMOTE, &Impl::on_text_emote);
            (void)table.on(Opcode::CMSG_JOIN_CHANNEL, &Impl::on_join);
            (void)table.on(Opcode::CMSG_LEAVE_CHANNEL, &Impl::on_leave);
            for (auto const& one : channel_opcodes())
                (void)table.on(one.opcode, &Impl::on_channel);
            for (auto const opcode : people_opcodes())
                (void)table.on(opcode, &Impl::on_people);
            for (auto const opcode : group_opcodes())
                (void)table.on(opcode, &Impl::on_group);
            for (auto const opcode : guild_opcodes())
                (void)table.on(opcode, &Impl::on_guild);
            for (auto const opcode : dungeon_opcodes())
                (void)table.on(opcode, &Impl::on_dungeon);
            for (auto const opcode : calendar_opcodes())
                (void)table.on(opcode, &Impl::on_calendar);
        }
        auto const weak = weak_from_this();
        reconnector = link::Reconnector::create(io.get_executor(), tls, std::move(options));
        reconnector->on_connected([weak](std::shared_ptr<link::Connection> const& connection) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->came(connection);
        });
        reconnector->on_disconnected([weak](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->log.warning("the social service is gone: {}. Those who play go on, but talk only around them", error.message);
            self->link.reset();
            std::vector<msg::Recipient> all;
            for (auto& [id, session] : self->sessions)
            {
                session.contacts.unlinked();
                all.push_back({.session = id, .character = session.character});
            }
            self->show_each(all, [](Session& session) {
                auto out = forgotten(session.dungeon, session.group.grouped());
                if (session.calendar.waits())
                    out.push_back(calendar_unavailable());
                session.calendar.forget();
                return out;
            });
        });
        reconnector->on_failed([weak](link::Error const& error, std::chrono::milliseconds) {
            auto const self = weak.lock();
            if (self && !self->stopped && std::exchange(self->last_error, error.message) != error.message)
                self->log.print(cm::log::Level::detail, "the social service cannot be reached yet: {}", error.message);
        });
        reconnector->start();
        look();
    }

    void stop()
    {
        if (std::exchange(stopped, true))
            return;
        asks_timer.cancel();
        look_timer.cancel();
        link.reset();
        reconnector->stop(link::GoodbyeReason::shutdown, "the relay stops", std::chrono::seconds{2});
    }

    // --- The link ---

    void came(std::shared_ptr<link::Connection> const& connection)
    {
        last_error.clear();
        log.info("connected to the social service ({})", connection->local() ? "same machine" : "network");
        link = connection;
        hear<msg::ChatEvent>([](Impl& self, msg::ChatEvent const& event) {
            if (event.type == msg::ChatEventType::channel)
                return self.show_channel_line(event);
            self.show(event.to, [&] { return render(event); }, max_held_talk);
        });
        hear<msg::AddonEvent>([](Impl& self, msg::AddonEvent const& event) { self.show(event.to, [&] { return render(event); }, max_held_talk); });
        hear<msg::ChannelEvent>([](Impl& self, msg::ChannelEvent const& event) { self.show_channel(event); });
        hear<msg::SystemEvent>([](Impl& self, msg::SystemEvent const& event) { self.show_system(event); });
        hear<msg::ContactEvent>([](Impl& self, msg::ContactEvent const& event) {
            for (auto const& one : event.to)
                if (auto* const session = self.addressee(one); session != nullptr && session->in_world) // else its lists are asked once it is in, and say it
                {
                    VersionOf const scope{session->version};
                    for (auto const& packet : render(event, session->contacts))
                        self.show_or_hold(one.session, *session, packet);
                }
        });
        hear<msg::GroupEvent>([](Impl& self, msg::GroupEvent const& event) {
            self.show_each(event.to, [&](Session& session) { return render(event, session.character, session.group); });
        });
        hear<msg::GuildEvent>([](Impl& self, msg::GuildEvent const& event) {
            self.show_each(event.to, [&](Session& session) { return render(event, session.character, session.guild); });
        });
        hear<msg::DungeonEvent>([](Impl& self, msg::DungeonEvent const& event) {
            self.show_each(event.to, [&](Session& session) { return render(event, session.group.grouped(), session.dungeon); });
        });
        hear<msg::CalendarEvent>([](Impl& self, msg::CalendarEvent const& event) {
            self.show_each(event.to, [&](Session& session) {
                if (event.news.answer)
                    session.calendar.answered();
                return render(event, session.character, std::chrono::system_clock::now());
            });
        });
        hear<msg::WhoResult>([](Impl& self, msg::WhoResult const& result) { self.show(result.to, [&] { return shown(render(result)); }); });
        hear<msg::WhoisResult>([](Impl& self, msg::WhoisResult const& result) { self.show(result.to, [&] { return shown(render(result)); }); });
        hear<msg::AnnounceEvent>([](Impl& self, msg::AnnounceEvent const& event) { self.show(event.to, [&] { return Rendered{render(event)}; }); });

        msg::SocialPlayers all{.full = true, .players = {}};
        for (auto const& [id, session] : sessions)
            if (!session.gone)
                all.players.push_back(player(id, session));
        tell(all);
        for (auto& [id, session] : sessions)
            if (session.in_world)
            {
                session.channels.new_link();
                for (auto const& mine : session.channels.own())
                {
                    auto command = make_command(id, session, msg::ChannelVerb::resume, {0, 0, mine.name});
                    command.argument = mine.password;
                    command.rights = mine.rights;
                    tell(command);
                }
                if (session.group.grouped()) // it may have none any more, and nobody told it
                    tell(of_session(id, session, msg::GroupCommand{}));
                ask_for(id, session);
            }
        ask_turn();
    }

    template <class M, class F>
    void hear(F work)
    {
        link->on<M>([weak = weak_from_this(), from = std::weak_ptr{link}, work](M const& message) {
            if (auto const self = weak.lock(); self && !self->stopped && self->link == from.lock())
                work(*self, message);
        });
    }

    // False: it is not there, or takes nothing more.
    template <class M>
    [[nodiscard]] bool give(M const& message) const
    {
        return link && link->notify(message).has_value();
    }
    // What it must know: lost, the link starts again.
    template <class M>
    void tell(M const& message) const
    {
        if (link && !link->notify(message))
            link->close();
    }

    [[nodiscard]] static msg::SocialPlayer player(std::uint64_t id, Session const& session)
    {
        return {.session = id, .realm = session.realm, .character = session.character, .account = session.account.now()};
    }

    [[nodiscard]] static msg::ChannelCommand make_command(std::uint64_t id, Session const& session, msg::ChannelVerb verb, msg::ChannelRef channel)
    {
        msg::ChannelCommand out;
        out.session = id;
        out.account = session.account.fact.account;
        out.character = session.character;
        out.verb = verb;
        out.channel = std::move(channel);
        return out;
    }

    template <class Command>
    [[nodiscard]] static Command of_session(std::uint64_t id, Session const& session, Command command)
    {
        command.session = id;
        command.account = session.account.fact.account;
        command.character = session.character;
        return command;
    }

    [[nodiscard]] Session* in_world(std::uint64_t id)
    {
        auto const at = sessions.find(id);
        return at != sessions.end() && at->second.in_world ? &at->second : nullptr;
    }
    // Who an event names, on its way into the world too; nobody when that character is gone, though its client may be back with another.
    [[nodiscard]] Session* addressee(msg::Recipient const& to)
    {
        auto const at = sessions.find(to.session);
        return at != sessions.end() && !at->second.gone && at->second.character == to.character ? &at->second : nullptr;
    }
    [[nodiscard]] gamedata::GameChannels const* names_of(Session const& session) const
    {
        auto const& its = names->at(static_cast<std::size_t>(session.version));
        return its ? &*its : nullptr;
    }

    // --- What comes back ---

    using Rendered = cm::expected<std::optional<ChatPacket>, std::string>;
    [[nodiscard]] static Rendered shown(ChatPacket packet) { return std::optional{std::move(packet)}; }

    // Not before its client has its own character. Its map tells it, on another link, that it has no friends just before that: a list
    // that came first would be wiped, and it is given once. What waits goes away with its character.
    void show_or_hold(std::uint64_t id, Session& session, ChatPacket const& packet, std::size_t most = max_held) const
    {
        if (session.in_world && session.shown)
            to_client(id, packet.opcode, packet.body);
        else if (session.held.size() < most)
            session.held.push_back(packet);
    }

    // What is not the same for each.
    template <class F>
    void show_each(std::vector<msg::Recipient> const& to, F make)
    {
        for (auto const& one : to)
            if (auto* const session = addressee(one))
            {
                VersionOf const scope{session->version};
                for (auto const& packet : make(*session))
                    show_or_hold(one.session, *session, packet);
            }
    }

    // Those of one event are in the same realm: one version, one packet.
    template <class F>
    void show(std::vector<msg::Recipient> const& to, F make, std::size_t most = max_held)
    {
        std::optional<Rendered> packet;
        for (auto const& one : to)
        {
            auto* const session = addressee(one);
            if (session == nullptr)
                continue; // just gone
            VersionOf const scope{session->version};
            if (!packet)
                packet = make();
            if (!*packet)
                return log.debug("an event of the social service is not shown: {}", packet->error());
            if (auto const& made = **packet; made.has_value())
                show_or_hold(one.session, *session, *made, most);
        }
    }

    // As show(), but each client has its own name of the channel.
    void show_channel_line(msg::ChatEvent const& event)
    {
        std::optional<std::string> written_for;
        Rendered packet;
        for (auto const& one : event.to)
        {
            auto* const session = addressee(one);
            auto const name = session != nullptr ? session->channels.name(event.channel) : std::nullopt;
            if (!name)
                continue;
            VersionOf const scope{session->version};
            if (!written_for || *written_for != *name)
            {
                packet = render_channel_line(event, *name);
                written_for = *name;
            }
            if (!packet)
                return log.debug("an event of the social service is not shown: {}", packet.error());
            if (auto const& made = *packet; made.has_value())
                show_or_hold(one.session, *session, *made, max_held_talk);
        }
    }

    void show_channel(msg::ChannelEvent const& event)
    {
        std::optional<std::string> written_for;
        std::optional<ChatPacket> packet;
        for (auto const& one : event.to)
        {
            auto* const session = addressee(one);
            if (session == nullptr)
                continue;
            VersionOf const scope{session->version};
            auto const* const data = names_of(*session);
            bool const closes = event.kind == msg::ChannelEventKind::throttled && event.channel.game == 0 && session->channels.pending(event.channel);
            auto const name = session->channels.apply(event, data);
            if (!name)
                continue;
            if (!written_for || *written_for != *name)
            {
                packet = render(event, *name, data);
                written_for = *name;
            }
            if (packet)
                show_or_hold(one.session, *session, *packet);
            if (closes) // it does not free the place its client keeps for its join
            {
                msg::ChannelEvent left;
                left.kind = msg::ChannelEventKind::you_left;
                left.channel = event.channel;
                if (auto const out = render(left, *name, data))
                    show_or_hold(one.session, *session, *out);
                session->channels.apply(left, data);
            }
        }
    }

    void show_system(msg::SystemEvent const& event)
    {
        auto to = event.to;
        auto const now = Clock::now();
        if (event.kind == msg::SystemKind::chat_unavailable)
        {
            // It does not say of what. Its player is told only when it asked for something itself.
            std::erase_if(to, [&](msg::Recipient const& one) {
                auto const* const session = addressee(one);
                return session == nullptr || ((session->channels.requested_lately(now) || session->contacts.list_requested_lately(now)) &&
                                                 now - session->asked > join_answer_timeout);
            });
            for (auto const& one : event.to)
                if (auto* const session = addressee(one))
                {
                    VersionOf const scope{session->version};
                    close_joins(one.session, *session, now - presence_wait);
                    session->channels.unavailable(now);
                    session->contacts.unavailable(now);
                }
        }
        show(to, [&] { return Rendered{render(event)}; });
    }

    // The joins of the players' own channels asked by then and not answered: as if they were refused for now.
    void close_joins(std::uint64_t id, Session& session, Clock::time_point before)
    {
        for (auto const& entry : session.channels.take_pending(before))
            for (auto const kind : {msg::ChannelEventKind::throttled, msg::ChannelEventKind::you_left})
            {
                msg::ChannelEvent answer;
                answer.kind = kind;
                answer.channel = {0, 0, entry.name};
                if (auto const packet = render(answer, entry.name))
                    to_client(id, packet->opcode, packet->body);
            }
    }

    // --- What is asked for the players ---

    void ask_for(std::uint64_t id, Session& session)
    {
        if (!std::exchange(session.queued, true))
            asks.push_back(id);
    }

    void ask_turn()
    {
        if (asking || !link || asks.empty())
            return;
        std::size_t asked = 0;
        auto const now = Clock::now();
        while (!asks.empty() && asked < asks_per_turn)
        {
            auto const id = asks.front();
            asks.pop_front();
            auto const at = sessions.find(id);
            if (at == sessions.end())
                continue;
            auto& session = at->second;
            session.queued = false;
            if (!session.in_world)
                continue;
            for (auto const number : session.channels.take_leaves(now))
            {
                (void)give(make_command(id, session, msg::ChannelVerb::leave, {number, 0, {}}));
                ++asked;
            }
            for (auto const& channel : session.channels.take_asks(now))
            {
                (void)give(make_command(id, session, msg::ChannelVerb::join, channel));
                ++asked;
            }
            // The friends are given at the entry, unasked, and again when the social service comes back.
            if (session.contacts.list_due(now))
            {
                session.contacts.list_asked(now);
                msg::ContactCommand list;
                list.session = id;
                list.account = session.account.fact.account;
                list.character = session.character;
                (void)give(list);
                ++asked;
            }
        }
        if (asks.empty())
            return;
        asking = true;
        asks_timer.expires_after(asks_every);
        asks_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            auto const self = weak.lock();
            if (!self)
                return;
            self->asking = false;
            if (!error && !self->stopped)
                self->ask_turn();
        });
    }

    void look()
    {
        auto const now = Clock::now();
        for (auto& [id, session] : sessions)
        {
            if (!session.in_world)
                continue;
            VersionOf const scope{session.version};
            close_joins(id, session, now - join_answer_timeout);
            if (link)
                for (auto const guild : session.guild.take_waited(now))
                {
                    msg::GuildCommand query;
                    query.verb = msg::GuildVerb::query;
                    query.guild = guild;
                    (void)give(of_session(id, session, std::move(query)));
                }
            if (link && (session.channels.asks_due(now) || session.contacts.list_due(now)))
                ask_for(id, session);
        }
        ask_turn();
        look_timer.expires_after(look_every);
        look_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            if (auto const self = weak.lock(); self && !error && !self->stopped)
                self->look();
        });
    }

    // --- What a client says ---

    [[nodiscard]] static bool game_master(Session const& session) noexcept { return session.account.fact.security > 0; }

    void send(std::uint64_t id, ChatPacket const& packet) const { to_client(id, packet.opcode, packet.body); }

    // Made to be silent: it is told so.
    bool silent(std::uint64_t id, Session const& session) const
    {
        auto const left = game_master(session) ? std::nullopt : session.flood.silent(Clock::now());
        if (left)
            send(id, too_much(*left));
        return left.has_value();
    }

    bool to_the_map = false; // what is being read: not ours

    void on_text_emote(std::uint64_t id, Session& session, Opcode /*its own*/, std::span<const std::uint8_t> /*body*/) { to_the_map = !silent(id, session); }

    void on_chat(std::uint64_t id, Session& session, Opcode /*its own*/, std::span<const std::uint8_t> body)
    {
        auto const said = client::read_chat_request(body);
        if (!said)
            return;
        auto const type = said->type;
        bool const addon = said->language == client::language_addon;
        bool const away = type == client::ChatType::CHAT_MSG_AFK || type == client::ChatType::CHAT_MSG_DND;
        if (!addon && !away)
        {
            if (silent(id, session))
                return;
            if (!game_master(session) && session.flood.count(Clock::now(), FloodRules{}))
            {
                ++silenced;
                log.info("the character {} talks too much: it is silent for {} s", session.character, FloodRules{}.silence.count());
            }
        }
        if (!addon && game_master(session) && client::reads_commands(type) && client::is_chat_command(said->text))
        {
            to_the_map = true;
            return;
        }
        switch (chat_route(type))
        {
        case ChatRoute::social: return addon ? say_addon(id, session, *said) : say(id, session, *said);
        case ChatRoute::channel:
            if (!addon)
                say(id, session, *said);
            return;
        case ChatRoute::map: to_the_map = !addon; return;
        case ChatRoute::none: return;
        }
    }

    void say(std::uint64_t id, Session& session, client::ChatRequest const& said)
    {
        auto const type = social_type(said.type);
        if (!type)
            return;
        msg::ChatSend out;
        out.session = id;
        out.account = session.account.fact.account;
        out.character = session.character;
        out.type = *type;
        out.language = said.language;
        out.text = chat_text(said.text);
        if (*type == msg::ChatType::whisper)
            out.target = chat_target(said.target);
        else if (*type == msg::ChatType::channel)
        {
            auto channel = session.channels.channel(channel_text(said.target));
            out.channel = channel.game;
            if (channel.game == 0)
                out.target = std::move(channel.name);
        }
        session.asked = Clock::now();
        if (!give(out))
            send(id, chat_unavailable());
    }

    // Never answered.
    void say_addon(std::uint64_t id, Session const& session, client::ChatRequest const& said) const
    {
        auto const type = social_type(said.type);
        if (!type || !addon_type(said.type) || said.text.empty())
            return;
        msg::AddonSend out;
        out.session = id;
        out.account = session.account.fact.account;
        out.character = session.character;
        out.type = *type;
        if (*type == msg::ChatType::whisper)
            out.target = chat_target(said.target);
        out.text = addon_text(said.text);
        (void)give(out);
    }

    // --- Its channels ---

    // Without the social service, answered as it would when it cannot: "please wait".
    void ask_channel(std::uint64_t id, Session& session, msg::ChannelCommand const& command)
    {
        using V = msg::ChannelVerb;
        bool const by_itself = command.verb == V::member_count || command.verb == V::roster || (command.verb == V::join && command.channel.game != 0);
        if (!by_itself)
            session.asked = Clock::now();
        if (give(command) || by_itself)
            return;
        if (command.verb == V::join && session.channels.pending(command.channel))
            return close_joins(id, session, Clock::time_point::max());
        wait_please(id, command.channel, std::string{session.channels.name(command.channel).value_or(command.channel.name)});
    }

    void wait_please(std::uint64_t id, msg::ChannelRef const& channel, std::string const& name) const
    {
        msg::ChannelEvent answer;
        answer.kind = msg::ChannelEventKind::throttled;
        answer.channel = channel;
        if (auto const packet = render(answer, name))
            send(id, *packet);
    }

    void on_join(std::uint64_t id, Session& session, Opcode /*its own*/, std::span<const std::uint8_t> body)
    {
        auto const join = client::read_channel_join(body);
        if (!join)
            return;
        auto const name = channel_text(join->name);
        auto const password = channel_password(join->password);
        // 1.12.1's client gives no number. The others' name says at least in which language it speaks.
        auto const* const data = names_of(session);
        auto const found = data != nullptr ? data->find(name) : std::nullopt;
        if (found && found->zone != 0) // the others may be the same in several
            session.language = found->language;
        bool const by_name = session.version == Expansion::classic;
        auto const number = by_name && found ? found->number : join->number;
        ChannelSaid said;
        if (found && found->number == number)
            said = {.zone = by_name ? found->zone : 0, .language = found->language};
        session.channels.joining(number, name, Clock::now(), password, said);
        auto command = make_command(id, session, msg::ChannelVerb::join, number != 0 ? msg::ChannelRef{number, said.zone, {}} : msg::ChannelRef{0, 0, name});
        if (number == 0)
            command.argument = password;
        ask_channel(id, session, command);
    }

    void on_leave(std::uint64_t id, Session& session, Opcode /*its own*/, std::span<const std::uint8_t> body)
    {
        auto const leave = client::read_channel_leave(body);
        if (!leave)
            return;
        auto const channel = leave->number != 0 ? msg::ChannelRef{leave->number, 0, {}} : session.channels.channel(channel_text(leave->name));
        auto const command = make_command(id, session, msg::ChannelVerb::leave, channel);
        if (channel.game == 0)
            return ask_channel(id, session, command);
        // One of the game: its client is told at once, and the social service in any case.
        auto const held = session.channels.name(channel);
        if (!held)
            return;
        std::string const name{*held};
        bool const sent = give(command);
        if (!sent && !session.channels.pending(channel))
            return wait_please(id, channel, name);
        session.channels.leave(channel.game, sent, Clock::now());
        msg::ChannelEvent left;
        left.kind = msg::ChannelEventKind::you_left;
        left.channel = channel;
        if (auto const packet = render(left, name, names_of(session)))
            send(id, *packet);
    }

    void on_channel(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        auto const all = channel_opcodes();
        auto const which = std::ranges::find(all, opcode, &ChannelOpcode::opcode);
        if (which == all.end())
            return;
        auto const read = client::read_channel_request(body, which->with_argument);
        if (!read)
            return;
        auto command = make_command(id, session, which->verb, session.channels.channel(channel_text(read->channel)));
        if (which->verb == msg::ChannelVerb::password)
        {
            command.argument = channel_password(read->argument);
            session.channels.new_password(command.channel, command.argument);
        }
        else
            command.target = channel_text(read->argument);
        ask_channel(id, session, command);
    }

    // --- Its group ---

    void on_group(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (!session.group.take(opcode, Clock::now()))
            return;
        auto const asked = group_request(opcode, body, session.group);
        if (!asked)
            return;
        if (give(of_session(id, session, *asked)))
            return;
        if (auto const answer = unanswered(*asked))
            send(id, *answer);
    }

    // --- Its guild ---

    void on_guild(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (opcode != Opcode::CMSG_GUILD_QUERY && !session.guild.take(Clock::now())) // it does not ask that twice
            return;
        auto const asked = guild_request(opcode, body);
        if (auto const* const answer = std::get_if<ChatPacket>(&asked))
            return send(id, *answer);
        auto const* const command = std::get_if<msg::GuildCommand>(&asked);
        if (command == nullptr)
            return;
        if (command->verb == msg::GuildVerb::query)
            session.guild.asked(command->guild, Clock::now());
        if (give(of_session(id, session, *command)))
            return;
        if (auto const answer = unanswered(*command))
            send(id, *answer);
    }

    // --- Its dungeon ---

    void on_dungeon(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (!session.dungeon.take(Clock::now()))
            return;
        auto const asked = dungeon_request(opcode, body);
        if (auto const* const answer = std::get_if<ChatPacket>(&asked))
            return send(id, *answer);
        auto const* const command = std::get_if<msg::DungeonCommand>(&asked);
        if (command == nullptr || give(of_session(id, session, *command)))
            return;
        for (auto const& packet : unanswered(*command, session.group.grouped()))
            send(id, packet);
    }

    // --- Its calendar ---

    void on_calendar(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (!session.calendar.take(Clock::now()))
            return send(id, calendar_unavailable());
        auto const asked = calendar_request(opcode, body, client::packed_time(std::chrono::system_clock::now()));
        if (auto const* const answer = std::get_if<ChatPacket>(&asked))
            return send(id, *answer);
        if (!give(of_session(id, session, std::get<msg::CalendarCommand>(asked))))
            return send(id, calendar_unavailable());
        session.calendar.asked();
    }

    // --- Its friends, and who is there ---

    [[nodiscard]] std::chrono::milliseconds who_every(std::uint8_t realm) const
    {
        auto const its = rules.find(realm);
        return std::chrono::milliseconds{std::llround((its != rules.end() ? its->second : rules::Rules{}).of(rules::Rule::chat_who_time) * 1000)};
    }

    void on_people(std::uint64_t id, Session& session, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (!session.limits.take(opcode, Clock::now(), who_every(session.realm)))
            return;
        auto request = people_request(opcode, body, session.contacts, game_master(session), [&](std::string_view word) {
            auto const& its = zones->at(static_cast<std::size_t>(session.version));
            return its ? its->with(word, session.language) : std::vector<std::uint32_t>{};
        });
        auto const ask = [&](auto& message) {
            message.session = id;
            message.account = session.account.fact.account;
            message.character = session.character;
            session.asked = Clock::now();
            if (give(message))
                return;
            session.contacts.lost();
            if (auto const answer = unanswered(message))
                send(id, *answer);
        };
        if (auto* const query = std::get_if<msg::WhoQuery>(&request))
            ask(*query);
        else if (auto* const command = std::get_if<msg::ContactCommand>(&request))
            ask(*command);
        else if (auto const* const answer = std::get_if<ChatPacket>(&request))
            send(id, *answer);
    }
};

Social::Social(asio::io_context& io, cm::log::Log& log, link::TlsContext const& tls, link::Reconnector::Options options, Send send)
    : m_impl(std::make_shared<Impl>(io, log, std::move(send)))
{
    m_impl->open(tls, std::move(options));
}

Social::~Social() // NOLINT(bugprone-exception-escape): a link that cannot be closed is the end
{
    m_impl->stop();
}

void Social::set_channels(std::shared_ptr<ChannelNames const> names)
{
    m_impl->names = std::move(names);
}

void Social::set_zones(std::shared_ptr<AllZoneNames const> zones)
{
    m_impl->zones = std::move(zones);
}

void Social::set_rules(std::uint8_t realm, rules::Rules const& now)
{
    m_impl->rules.insert_or_assign(realm, now);
}

void Social::comes(std::uint64_t id, Expansion version, std::uint8_t realm, std::uint32_t character, msg::AccountFact const& account)
{
    auto& session = m_impl->sessions[id];
    session = Session{};
    session.version = version;
    session.realm = realm;
    session.character = character;
    session.account = {.fact = account};
    session.channels = ChannelTable{character};
    m_impl->tell(msg::SocialPlayers{.full = false, .players = {Impl::player(id, session)}});
}

void Social::is_in(std::uint64_t id)
{
    if (auto const at = m_impl->sessions.find(id); at != m_impl->sessions.end())
    {
        at->second.in_world = true;
        m_impl->ask_for(id, at->second);
        m_impl->ask_turn();
    }
}

void Social::is_shown(std::uint64_t id)
{
    auto const at = m_impl->sessions.find(id);
    if (at == m_impl->sessions.end() || at->second.gone || std::exchange(at->second.shown, true))
        return;
    for (auto const& packet : std::exchange(at->second.held, {}))
        m_impl->to_client(id, packet.opcode, packet.body);
}

void Social::goes(std::uint64_t id, std::uint64_t epoch, bool quit)
{
    auto const at = m_impl->sessions.find(id);
    if (at == m_impl->sessions.end() || std::exchange(at->second.gone, true))
        return;
    at->second.in_world = false;
    m_impl->tell(msg::SocialPlayerGone{.session = id, .epoch = epoch, .quit = quit});
    asio::post(m_impl->io, [weak = std::weak_ptr{m_impl}, id] {
        auto const self = weak.lock();
        if (!self)
            return;
        if (auto const it = self->sessions.find(id); it != self->sessions.end() && it->second.gone)
            self->sessions.erase(it);
    });
}

void Social::account(std::uint64_t id, msg::AccountFact const& account)
{
    auto const at = m_impl->sessions.find(id);
    if (at == m_impl->sessions.end() || at->second.gone)
        return;
    at->second.account = {.fact = account};
    m_impl->tell(msg::SocialPlayers{.full = false, .players = {Impl::player(id, at->second)}});
}

bool Social::take(std::uint64_t id, std::uint16_t number, std::span<const std::uint8_t> body)
{
    auto* const session = m_impl->in_world(id);
    if (session == nullptr)
        return false;
    auto const* const handler = m_impl->tables.at(static_cast<std::size_t>(session->version)).find(number);
    if (handler == nullptr)
        return false;
    VersionOf const scope{session->version};
    auto const opcode = client::find_opcode(number);
    if (!opcode)
        return false;
    m_impl->to_the_map = false;
    ((*m_impl).**handler)(id, *session, *opcode, body);
    return !m_impl->to_the_map;
}

bool Social::connected() const noexcept
{
    return m_impl->link != nullptr;
}

boost::json::object Social::status() const
{
    return {{"link", connected() ? "connected" : "not connected"}, {"silenced", static_cast<std::int64_t>(m_impl->silenced)}};
}

void Social::stop()
{
    m_impl->stop();
}

} // namespace cm::relay
