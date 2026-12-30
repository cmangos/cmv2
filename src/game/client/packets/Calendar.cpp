// SPDX-License-Identifier: MIT
#include "game/client/packets/Calendar.h"

#include "game/client/packets/Texts.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <concepts>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cm::client::calendar
{

namespace
{

constexpr std::size_t max_title = 127; // what the client has room for
constexpr std::size_t max_text = 1023;
constexpr std::size_t max_name = 47;
constexpr std::uint32_t announcement = 0x40;

// Each packet is described once, by a layout(io, it): In reads it, Out writes it. who: a packed GUID.
class In
{
public:
    explicit In(std::span<const std::uint8_t> body) : m_in(body) {}

    void operator()(std::uint8_t& value) { value = m_in.u8(); }
    void operator()(std::uint32_t& value) { value = m_in.u32(); }
    void operator()(std::uint64_t& value) { value = m_in.u64(); }
    void text(std::string& value, std::size_t most) { value = m_in.cstring(most); }
    void who(std::uint64_t& guid) { guid = read_packed_guid(m_in); }
    // u8 or u32.
    void last(std::uint32_t& value) { value = m_in.remaining() == 1 ? std::uint32_t{m_in.u8()} : m_in.u32(); }
    template <class T>
    void list(std::vector<T>& values)
    {
        auto const count = m_in.u32();
        if (count > m_in.remaining()) // each is a byte at least
            return m_in.skip(count); // an error
        values.assign(count, T{});
        for (auto& one : values)
            if (m_in.ok())
                layout(*this, one);
    }
    [[nodiscard]] bool whole() const { return m_in.ok() && m_in.at_end(); }

private:
    bytes::Reader m_in;
};

class Out
{
public:
    void operator()(std::uint8_t value) { m_out.u8(value); }
    void operator()(std::uint32_t value) { m_out.u32(value); }
    void operator()(std::uint64_t value) { m_out.u64(value); }
    void text(std::string const& value, std::size_t most) { m_out.cstring(fit(first_string(value), most)); }
    void who(std::uint64_t guid)
    {
        std::vector<std::uint8_t> packed;
        write_packed_guid(packed, guid);
        for (auto const byte : packed)
            m_out.u8(byte);
    }
    void last(std::uint32_t value) { m_out.u32(value); }
    template <class T>
    void list(std::vector<T> const& values)
    {
        m_out.u32(static_cast<std::uint32_t>(values.size()));
        for (auto const& one : values)
            layout(*this, one);
    }
    [[nodiscard]] std::vector<std::uint8_t> take() { return std::move(m_out).take(); }

private:
    bytes::Writer m_out{64};
};

template <class T, class U>
concept A = std::same_as<std::remove_const_t<T>, U>;

void layout(auto& io, A<Guest> auto& it)
{
    io.who(it.guid);
    io(it.status);
    io(it.rank);
}

void layout_event(auto& io, auto& it)
{
    io.text(it.title, max_title);
    io.text(it.text, max_text);
    io(it.type);
    io(it.repeat);
    io(it.most);
    io(it.dungeon);
    io(it.time);
    io(it.lock_time);
    io(it.flags);
}

// False: it is no question of the calendar.
bool layout_asked(auto& io, Opcode opcode, auto& it)
{
    auto const mine = [&] {
        io(it.event);
        io(it.own_invite);
    };
    switch (opcode)
    {
    case Opcode::CMSG_CALENDAR_GET_CALENDAR:
    case Opcode::CMSG_CALENDAR_GET_NUM_PENDING: return true;
    case Opcode::CMSG_CALENDAR_GET_EVENT: io(it.event); return true;
    case Opcode::CMSG_CALENDAR_GUILD_FILTER:
        io(it.level_from);
        io(it.level_to);
        io(it.lowest_rank);
        return true;
    case Opcode::CMSG_CALENDAR_ARENA_TEAM: io(it.value); return true;
    case Opcode::CMSG_CALENDAR_ADD_EVENT:
        layout_event(io, it);
        if ((it.flags & announcement) == 0)
            io.list(it.guests);
        return true;
    case Opcode::CMSG_CALENDAR_UPDATE_EVENT:
        mine();
        layout_event(io, it);
        return true;
    case Opcode::CMSG_CALENDAR_REMOVE_EVENT:
        mine();
        io.last(it.value);
        return true;
    case Opcode::CMSG_CALENDAR_COPY_EVENT:
        mine();
        io(it.time);
        return true;
    case Opcode::CMSG_CALENDAR_EVENT_INVITE:
        mine();
        io.text(it.name, max_text);
        io(it.not_there);
        io(it.of_a_guild);
        return true;
    case Opcode::CMSG_CALENDAR_EVENT_RSVP:
        mine();
        io(it.value);
        return true;
    case Opcode::CMSG_CALENDAR_EVENT_SIGNUP:
    {
        io(it.event);
        auto tentative = static_cast<std::uint8_t>(it.value);
        io(tentative);
        if constexpr (!std::is_const_v<std::remove_reference_t<decltype(it)>>)
            it.value = tentative;
        return true;
    }
    case Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE:
        io.who(it.guid);
        io(it.invite);
        io(it.own_invite);
        io(it.event);
        return true;
    case Opcode::CMSG_CALENDAR_EVENT_STATUS:
    case Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS:
        io.who(it.guid);
        io(it.event);
        io(it.invite);
        io(it.own_invite);
        io(it.value);
        return true;
    case Opcode::CMSG_CALENDAR_COMPLAIN:
        io(it.guid);
        io(it.event);
        io(it.invite);
        return true;
    default: return false;
    }
}

void layout(auto& io, A<ListedInvite> auto& it)
{
    io(it.event);
    io(it.invite);
    io(it.status);
    io(it.rank);
    io(it.of_the_guild);
    io.who(it.creator);
}

void layout(auto& io, A<ListedEvent> auto& it)
{
    io(it.event);
    io.text(it.title, max_title);
    io(it.type);
    io(it.time);
    io(it.flags);
    io(it.dungeon);
    io.who(it.creator);
}

void layout(auto& io, A<RaidReset> auto& it)
{
    io(it.map);
    io(it.period);
    io(it.offset);
}

void layout(auto& io, A<List> auto& it)
{
    io.list(it.invites);
    io.list(it.events);
    io(it.unix_now);
    io(it.now);
    io(it.lockouts);
    io(it.reset_base);
    io.list(it.resets);
    io(it.feasts);
}

void layout(auto& io, A<EventGuest> auto& it)
{
    io.who(it.guid);
    io(it.level);
    io(it.status);
    io(it.rank);
    io(it.of_the_guild);
    io(it.invite);
    io(it.answered_at);
    io.text(it.notes, max_text);
}

void layout(auto& io, A<Opened> auto& it)
{
    io(it.made);
    io.who(it.creator);
    io(it.event);
    io.text(it.title, max_title);
    io.text(it.text, max_text);
    io(it.type);
    io(it.repeat);
    io(it.most);
    io(it.dungeon);
    io(it.flags);
    io(it.time);
    io(it.lock_time);
    io(it.guild);
    io.list(it.guests);
}

void layout(auto& io, A<Member> auto& it)
{
    io.who(it.guid);
    io(it.level);
}

void layout(auto& io, A<Members> auto& it)
{
    io.list(it.members);
}

void layout(auto& io, A<Invited> auto& it)
{
    io.who(it.guid);
    io(it.event);
    io(it.invite);
    io(it.level);
    io(it.status);
    io(it.signs_up);
    if (it.signs_up == 1)
        io(it.answered_at);
    io(it.answers);
}

void layout(auto& io, A<Uninvited> auto& it)
{
    io.who(it.guid);
    io(it.event);
    io(it.flags);
    io(it.answers);
}

void layout(auto& io, A<StatusNow> auto& it)
{
    io.who(it.guid);
    io(it.event);
    io(it.time);
    io(it.flags);
    io(it.status);
    io(it.answers);
    io(it.answered_at);
}

void layout(auto& io, A<RankNow> auto& it)
{
    io.who(it.guid);
    io(it.event);
    io(it.rank);
    io(it.answers);
}

void layout(auto& io, A<Alert> auto& it)
{
    io(it.event);
    io.text(it.title, max_title);
    io(it.time);
    io(it.flags);
    io(it.type);
    io(it.dungeon);
    io(it.invite);
    io(it.status);
    io(it.rank);
    io.who(it.creator);
    io.who(it.by);
}

void layout(auto& io, A<PutOut> auto& it)
{
    io(it.event);
    io(it.time);
    io(it.flags);
    io(it.status);
}

void layout(auto& io, A<Removed> auto& it)
{
    io(it.answers);
    io(it.event);
    io(it.time);
}

void layout(auto& io, A<Changed> auto& it)
{
    io(it.answers);
    io(it.event);
    io(it.old_time);
    io(it.flags);
    io(it.time);
    io(it.type);
    io(it.dungeon);
    io.text(it.title, max_title);
    io.text(it.text, max_text);
    io(it.repeat);
    io(it.most);
    io(it.lock_time);
}

void layout(auto& io, A<Result> auto& it)
{
    io(it.command);
    io.text(it.unused, max_title);
    io.text(it.name, max_name);
    io(it.error);
}

void layout(auto& io, A<Pending> auto& it)
{
    io(it.count);
}

} // namespace

cm::expected<Asked, std::string> read_asked(Opcode opcode, std::span<const std::uint8_t> body)
{
    Asked out;
    In in{body};
    if (!layout_asked(in, opcode, out) || !in.whole())
        return cm::unexpected(std::string{to_string(opcode)} + ": not as the client writes it");
    return out;
}

std::vector<std::uint8_t> write_asked(Opcode opcode, Asked const& asked)
{
    Out out;
    (void)layout_asked(out, opcode, asked);
    return out.take();
}

template <class Told>
std::vector<std::uint8_t> write(Told const& told)
{
    Out out;
    layout(out, told);
    return out.take();
}

template <class Told>
cm::expected<Told, std::string> read(std::span<const std::uint8_t> body)
{
    Told out;
    In in{body};
    layout(in, out);
    if (!in.whole())
        return cm::unexpected(std::string{"the calendar: not what the client reads"});
    return out;
}

// NOLINTBEGIN(bugprone-macro-parentheses): a type
#define CM_CALENDAR_TOLD(Told)                                                                                                                                       \
    template std::vector<std::uint8_t> write(Told const&);                                                                                                           \
    template cm::expected<Told, std::string> read(std::span<const std::uint8_t>);
// NOLINTEND(bugprone-macro-parentheses)
CM_CALENDAR_TOLD(List)
CM_CALENDAR_TOLD(Opened)
CM_CALENDAR_TOLD(Members)
CM_CALENDAR_TOLD(Invited)
CM_CALENDAR_TOLD(Uninvited)
CM_CALENDAR_TOLD(StatusNow)
CM_CALENDAR_TOLD(RankNow)
CM_CALENDAR_TOLD(Alert)
CM_CALENDAR_TOLD(PutOut)
CM_CALENDAR_TOLD(Removed)
CM_CALENDAR_TOLD(Changed)
CM_CALENDAR_TOLD(Result)
CM_CALENDAR_TOLD(Pending)
#undef CM_CALENDAR_TOLD

} // namespace cm::client::calendar
