// SPDX-License-Identifier: MIT
#include "game/client/packets/Channel.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

// The most bytes of a name in a server's packet read back (a test's client): a channel's or a player's.
constexpr std::size_t max_name_back = 512;
// The most members a list read back may hold (a test's client).
constexpr std::uint32_t max_list_back = 0xFFFF;

} // namespace

NoticeBody notice_body(ChannelNotice notice) noexcept
{
    switch (notice)
    {
    case ChannelNotice::joined:
    case ChannelNotice::left:
    case ChannelNotice::password_changed:
    case ChannelNotice::owner_changed:
    case ChannelNotice::announcements_on:
    case ChannelNotice::announcements_off:
    case ChannelNotice::moderation_on:
    case ChannelNotice::moderation_off:
    case ChannelNotice::player_already_member:
    case ChannelNotice::invite:
        return NoticeBody::player;
    case ChannelNotice::player_kicked:
    case ChannelNotice::player_banned:
    case ChannelNotice::player_unbanned:
        return NoticeBody::two_players;
    case ChannelNotice::player_not_found:
    case ChannelNotice::channel_owner:
    case ChannelNotice::player_not_banned:
    case ChannelNotice::player_invited:
    case ChannelNotice::player_invite_banned:
        return NoticeBody::name;
    case ChannelNotice::mode_change:
        return NoticeBody::mode;
    case ChannelNotice::you_joined:
        return NoticeBody::you_joined;
    case ChannelNotice::you_left:
        return NoticeBody::you_left;
    default:
        return NoticeBody::none;
    }
}

bool notice_present(ChannelNotice notice) noexcept
{
    return static_cast<std::uint8_t>(notice) < 0x20 || since(Expansion::tbc);
}

cm::expected<ChannelJoin, std::string> read_channel_join(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChannelJoin join;
    if (since(Expansion::tbc))
    {
        join.number = r.u32();
        join.automatic = r.u8() != 0;
        join.voice = r.u8() != 0;
    }
    join.name = r.cstring(max_channel_read);
    join.password = r.cstring(max_channel_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_JOIN_CHANNEL: not as the client writes it"});
    return join;
}

std::vector<std::uint8_t> write_channel_join(ChannelJoin const& join)
{
    bytes::Writer w{64};
    if (since(Expansion::tbc))
    {
        w.u32(join.number);
        w.u8(join.automatic ? 1 : 0);
        w.u8(join.voice ? 1 : 0);
    }
    w.cstring(first_string(join.name));
    w.cstring(first_string(join.password));
    return std::move(w).take();
}

cm::expected<ChannelLeave, std::string> read_channel_leave(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChannelLeave leave;
    if (since(Expansion::tbc))
        leave.number = r.u32();
    leave.name = r.cstring(max_channel_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_LEAVE_CHANNEL: not as the client writes it"});
    return leave;
}

std::vector<std::uint8_t> write_channel_leave(ChannelLeave const& leave)
{
    bytes::Writer w{64};
    if (since(Expansion::tbc))
        w.u32(leave.number);
    w.cstring(first_string(leave.name));
    return std::move(w).take();
}

cm::expected<ChannelRequest, std::string> read_channel_request(std::span<const std::uint8_t> body, bool with_argument)
{
    bytes::Reader r{body};
    ChannelRequest request;
    request.channel = r.cstring(max_channel_read);
    if (with_argument)
        request.argument = r.cstring(max_channel_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"a channel's request: not as the client writes it"});
    return request;
}

std::vector<std::uint8_t> write_channel_request(ChannelRequest const& request, bool with_argument)
{
    bytes::Writer w{64};
    w.cstring(first_string(request.channel));
    if (with_argument)
        w.cstring(first_string(request.argument));
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_channel_notify(ChannelNotify const& notify)
{
    if (!notice_present(notify.notice))
        return cm::unexpected("SMSG_CHANNEL_NOTIFY: notice " + std::to_string(static_cast<int>(notify.notice)) +
                              " unknown in this version");
    // A constant reservation (GCC bug 115180).
    bytes::Writer w{128};
    w.u8(static_cast<std::uint8_t>(notify.notice));
    w.cstring(first_string(notify.channel));
    switch (notice_body(notify.notice))
    {
    case NoticeBody::none:
        break;
    case NoticeBody::player:
        w.u64(notify.player);
        break;
    case NoticeBody::two_players:
        w.u64(notify.player);
        w.u64(notify.other);
        break;
    case NoticeBody::name:
        w.cstring(first_string(notify.name));
        break;
    case NoticeBody::mode:
        w.u64(notify.player);
        w.u8(notify.before);
        w.u8(notify.after);
        break;
    case NoticeBody::you_joined:
        if (since(Expansion::tbc))
        {
            w.u8(notify.flags);
            w.u32(notify.number);
        }
        else
            w.u32(notify.flags);
        w.u32(0); // the channel's index, when a crowded one is split
        break;
    case NoticeBody::you_left:
        if (since(Expansion::tbc))
        {
            w.u32(notify.number);
            w.u8(notify.suspended ? 1 : 0);
        }
        break;
    }
    return std::move(w).take();
}

cm::expected<ChannelNotify, std::string> read_channel_notify(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChannelNotify notify;
    notify.notice = static_cast<ChannelNotice>(r.u8());
    notify.channel = std::string{r.cstring(max_name_back)};
    if (!r.ok() || static_cast<std::uint8_t>(notify.notice) > static_cast<std::uint8_t>(ChannelNotice::not_in_lfg) ||
        !notice_present(notify.notice))
        return cm::unexpected(std::string{"SMSG_CHANNEL_NOTIFY: no notice"});
    switch (notice_body(notify.notice))
    {
    case NoticeBody::none:
        break;
    case NoticeBody::player:
        notify.player = r.u64();
        break;
    case NoticeBody::two_players:
        notify.player = r.u64();
        notify.other = r.u64();
        break;
    case NoticeBody::name:
        notify.name = std::string{r.cstring(max_name_back)};
        break;
    case NoticeBody::mode:
        notify.player = r.u64();
        notify.before = r.u8();
        notify.after = r.u8();
        break;
    case NoticeBody::you_joined:
        if (since(Expansion::tbc))
        {
            notify.flags = r.u8();
            notify.number = r.u32();
        }
        else
            notify.flags = static_cast<std::uint8_t>(r.u32());
        r.u32();
        break;
    case NoticeBody::you_left:
        if (since(Expansion::tbc))
        {
            notify.number = r.u32();
            notify.suspended = r.u8() != 0;
        }
        break;
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CHANNEL_NOTIFY: not as written"});
    return notify;
}

std::vector<std::uint8_t> write_channel_list(ChannelList const& list)
{
    bytes::Writer w{256};
    if (since(Expansion::tbc))
        w.u8(list.display ? 1 : 0);
    w.cstring(first_string(list.channel));
    w.u8(list.flags);
    w.u32(static_cast<std::uint32_t>(list.members.size()));
    for (auto const& member : list.members)
    {
        w.u64(member.guid);
        w.u8(member.flags);
    }
    return std::move(w).take();
}

cm::expected<ChannelList, std::string> read_channel_list(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChannelList list;
    if (since(Expansion::tbc))
        list.display = r.u8() != 0;
    list.channel = std::string{r.cstring(max_name_back)};
    list.flags = r.u8();
    auto const n = r.u32();
    if (!r.ok() || n > max_list_back)
        return cm::unexpected(std::string{"SMSG_CHANNEL_LIST: no head"});
    for (std::uint32_t i = 0; i < n && r.ok(); ++i)
    {
        ChannelListed member;
        member.guid = r.u64();
        member.flags = r.u8();
        list.members.push_back(member);
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CHANNEL_LIST: not as written"});
    return list;
}

std::vector<std::uint8_t> write_channel_member_count(ChannelCount const& count)
{
    bytes::Writer w{64};
    w.cstring(first_string(count.channel));
    w.u8(count.flags);
    w.u32(count.count);
    return std::move(w).take();
}

cm::expected<ChannelCount, std::string> read_channel_member_count(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChannelCount count;
    count.channel = std::string{r.cstring(max_name_back)};
    count.flags = r.u8();
    count.count = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CHANNEL_MEMBER_COUNT: not as written"});
    return count;
}

} // namespace cm::client
