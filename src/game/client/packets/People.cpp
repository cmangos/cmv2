// SPDX-License-Identifier: MIT
#include "game/client/packets/People.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <limits>

namespace cm::client
{

namespace
{

constexpr std::uint32_t server_message_text = 3; // ServerMessages: "%s"

template <class T>
cm::expected<T, std::string> done(bytes::Reader const& r, T value, std::string_view packet)
{
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{packet} + ": not as the client writes it");
    return value;
}

// A friend's place: its status, and where it is when it is online.
template <class Line>
void write_place(bytes::Writer& w, Line const& line)
{
    w.u8(line.status);
    if (line.status == friend_presence::offline)
        return;
    w.u32(line.zone);
    w.u32(line.level);
    w.u32(line.class_id);
}

template <class Line>
void read_place(bytes::Reader& r, Line& line)
{
    line.status = r.u8();
    if (line.status == friend_presence::offline)
        return;
    line.zone = r.u32();
    line.level = r.u32();
    line.class_id = r.u32();
}

constexpr bool added(FriendResult result) noexcept
{
    return result == FriendResult::added_online || result == FriendResult::added_offline;
}
constexpr bool placed(FriendResult result) noexcept
{
    return result == FriendResult::added_online || result == FriendResult::online;
}

} // namespace

// ---- /who and /whois ----------------------------------------------------------------------------------------------

cm::expected<WhoRequest, std::string> read_who_request(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    WhoRequest q;
    q.level_min = r.u32();
    q.level_max = r.u32();
    q.name = r.cstring(max_people_string);
    q.guild = r.cstring(max_people_string);
    q.races = r.u32();
    q.classes = r.u32();
    auto const zones = r.u32();
    if (!r.ok() || zones > max_who_zones)
        return cm::unexpected(std::string{"CMSG_WHO: too short, or too many zones"});
    for (std::uint32_t i = 0; i < zones; ++i)
        q.zones.push_back(r.u32());
    auto const words = r.u32();
    if (!r.ok() || words > max_who_words)
        return cm::unexpected(std::string{"CMSG_WHO: too short, or too many words"});
    for (std::uint32_t i = 0; i < words; ++i)
        q.words.push_back(r.cstring(max_people_string));
    return done(r, std::move(q), "CMSG_WHO");
}

std::vector<std::uint8_t> write_who_request(WhoRequest const& request)
{
    bytes::Writer w{64};
    w.u32(request.level_min);
    w.u32(request.level_max);
    w.cstring(first_string(request.name));
    w.cstring(first_string(request.guild));
    w.u32(request.races);
    w.u32(request.classes);
    w.u32(static_cast<std::uint32_t>(request.zones.size()));
    for (auto const zone : request.zones)
        w.u32(zone);
    w.u32(static_cast<std::uint32_t>(request.words.size()));
    for (auto const word : request.words)
        w.cstring(first_string(word));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_who(WhoList const& list)
{
    auto const shown = std::min(list.lines.size(), max_who_lines);
    bytes::Writer w{8 + shown * 48};
    w.u32(static_cast<std::uint32_t>(shown));
    w.u32(std::max(list.matched, static_cast<std::uint32_t>(shown)));
    bool const gender = since(Expansion::tbc);
    for (auto const& line : std::span{list.lines}.first(shown))
    {
        w.cstring(first_string(line.name));
        w.cstring(first_string(line.guild));
        w.u32(line.level);
        w.u32(line.class_id);
        w.u32(line.race);
        if (gender)
            w.u8(line.gender);
        w.u32(line.zone);
    }
    return std::move(w).take();
}

cm::expected<WhoList, std::string> read_who(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    WhoList list;
    auto const shown = r.u32();
    list.matched = r.u32();
    bool const gender = since(Expansion::tbc);
    for (std::uint32_t i = 0; r.ok() && i < shown; ++i)
    {
        WhoLine line;
        line.name = r.cstring(max_people_string);
        line.guild = r.cstring(max_people_string);
        line.level = r.u32();
        line.class_id = r.u32();
        line.race = r.u32();
        if (gender)
            line.gender = r.u8();
        line.zone = r.u32();
        list.lines.push_back(std::move(line));
    }
    return done(r, std::move(list), "SMSG_WHO");
}

cm::expected<std::string_view, std::string> read_whois_request(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const name = r.cstring(max_people_string);
    return done(r, name, "CMSG_WHOIS");
}

std::vector<std::uint8_t> write_whois_request(std::string_view name)
{
    bytes::Writer w{32};
    w.cstring(first_string(name));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_whois(std::string_view text)
{
    bytes::Writer w{128};
    w.cstring(fit(first_string(text), 255));
    return std::move(w).take();
}

cm::expected<std::string, std::string> read_whois(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    std::string text{r.cstring(max_people_string)};
    return done(r, std::move(text), "SMSG_WHOIS");
}

// ---- Friends and ignored ------------------------------------------------------------------------------------------

std::vector<std::uint8_t> write_contact_list(ContactList const& list)
{
    auto const in = [&](ContactLine const& line) { return (line.lists & list.lists) != 0; };
    auto const count = std::ranges::count_if(list.lines, in);
    bytes::Writer w{8 + static_cast<std::size_t>(count) * 32};
    w.u32(list.lists);
    w.u32(static_cast<std::uint32_t>(count));
    for (auto const& line : list.lines)
    {
        if (!in(line))
            continue;
        auto const lists = line.lists & list.lists;
        w.u64(line.guid);
        w.u32(lists);
        w.cstring(first_string(line.note));
        if ((lists & contact_lists::friends) != 0)
            write_place(w, line);
    }
    return std::move(w).take();
}

cm::expected<ContactList, std::string> read_contact_list(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ContactList list;
    list.lists = r.u32();
    auto const count = r.u32();
    for (std::uint32_t i = 0; r.ok() && i < count; ++i)
    {
        ContactLine line;
        line.guid = r.u64();
        line.lists = r.u32();
        line.note = r.cstring(max_people_string);
        if ((line.lists & contact_lists::friends) != 0)
            read_place(r, line);
        list.lines.push_back(std::move(line));
    }
    return done(r, std::move(list), "SMSG_CONTACT_LIST");
}

namespace
{

// The lines of one list, their count in a byte (1.12.1).
std::vector<std::uint8_t> write_one_list(std::span<const ContactLine> lines, std::uint32_t list)
{
    constexpr std::size_t most = std::numeric_limits<std::uint8_t>::max();
    auto const in = [list](ContactLine const& line) { return (line.lists & list) != 0; };
    auto left = std::min(static_cast<std::size_t>(std::ranges::count_if(lines, in)), most);
    bytes::Writer w{1 + left * 21};
    w.u8(static_cast<std::uint8_t>(left));
    for (auto const& line : lines)
    {
        if (left == 0)
            break;
        if (!in(line))
            continue;
        --left;
        w.u64(line.guid);
        if (list == contact_lists::friends)
            write_place(w, line);
    }
    return std::move(w).take();
}

} // namespace

std::vector<std::uint8_t> write_friend_list(std::span<const ContactLine> lines)
{
    return write_one_list(lines, contact_lists::friends);
}

std::vector<std::uint8_t> write_ignore_list(std::span<const ContactLine> lines)
{
    return write_one_list(lines, contact_lists::ignored);
}

cm::expected<std::uint32_t, std::string> read_contact_list_request(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const lists = since(Expansion::tbc) ? r.u32() : contact_lists::friends;
    return done(r, lists, "CMSG_CONTACT_LIST");
}

std::vector<std::uint8_t> write_contact_list_request(std::uint32_t lists)
{
    bytes::Writer w{4};
    if (since(Expansion::tbc))
        w.u32(lists);
    return std::move(w).take();
}

cm::expected<ContactAdd, std::string> read_add_friend(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ContactAdd add;
    add.name = r.cstring(max_people_string);
    if (since(Expansion::tbc))
        add.note = r.cstring(max_people_string);
    return done(r, add, "CMSG_ADD_FRIEND");
}

cm::expected<ContactAdd, std::string> read_add_ignore(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ContactAdd add;
    add.name = r.cstring(max_people_string);
    return done(r, add, "CMSG_ADD_IGNORE");
}

std::vector<std::uint8_t> write_add_friend(ContactAdd const& add)
{
    bytes::Writer w{32};
    w.cstring(first_string(add.name));
    if (since(Expansion::tbc))
        w.cstring(first_string(add.note));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_add_ignore(std::string_view name)
{
    bytes::Writer w{32};
    w.cstring(first_string(name));
    return std::move(w).take();
}

cm::expected<ContactChange, std::string> read_contact_change(std::span<const std::uint8_t> body, bool with_note)
{
    bytes::Reader r{body};
    ContactChange change;
    change.guid = r.u64();
    if (with_note)
        change.note = r.cstring(max_people_string);
    return done(r, change, with_note ? "CMSG_SET_CONTACT_NOTES" : "CMSG_DEL_FRIEND or CMSG_DEL_IGNORE");
}

std::vector<std::uint8_t> write_contact_change(ContactChange const& change, bool with_note)
{
    bytes::Writer w{32};
    w.u64(change.guid);
    if (with_note)
        w.cstring(first_string(change.note));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_friend_status(FriendStatus const& status)
{
    bytes::Writer w{32};
    w.u8(static_cast<std::uint8_t>(status.result));
    w.u64(status.guid);
    if (added(status.result) && since(Expansion::tbc))
        w.cstring(first_string(status.note));
    if (placed(status.result))
    {
        w.u8(status.status);
        w.u32(status.zone);
        w.u32(status.level);
        w.u32(status.class_id);
    }
    else if (since(Expansion::wotlk) && status.result == FriendResult::away)
        w.u8(status.status);
    else if (since(Expansion::wotlk) && status.result == FriendResult::moved)
        w.u32(status.zone);
    return std::move(w).take();
}

cm::expected<FriendStatus, std::string> read_friend_status(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    FriendStatus status;
    status.result = static_cast<FriendResult>(r.u8());
    status.guid = r.u64();
    if (added(status.result) && since(Expansion::tbc))
        status.note = r.cstring(max_people_string);
    if (placed(status.result))
    {
        status.status = r.u8();
        status.zone = r.u32();
        status.level = r.u32();
        status.class_id = r.u32();
    }
    else if (since(Expansion::wotlk) && status.result == FriendResult::away)
        status.status = r.u8();
    else if (since(Expansion::wotlk) && status.result == FriendResult::moved)
        status.zone = r.u32();
    return done(r, std::move(status), "SMSG_FRIEND_STATUS");
}

// ---- The server's notices -----------------------------------------------------------------------------------------

namespace
{

// What the client reads as one thing at the start of a text that is not empty: a character, a code (||, |r, |cAARRGGBB), a link.
std::size_t one_thing(std::string_view text)
{
    if (text.front() != '|')
    {
        std::size_t size = 1;
        while (size < 4 && size < text.size() && (static_cast<unsigned char>(text[size]) & 0xC0) == 0x80)
            ++size;
        return size;
    }
    auto const code = text.substr(0, 2);
    if (code == "|c")
        return std::min<std::size_t>(10, text.size());
    if (code == "|H")
        if (auto const shown = text.find("|h", 2); shown != std::string_view::npos)
            if (auto const end = text.find("|h", shown + 2); end != std::string_view::npos)
                return end + 2;
    return code.size();
}

struct Piece
{
    std::string_view text{};
    std::size_t taken = 0;     // of the line, the space it was cut at with it
    std::string_view colour{}; // what comes next is in it
};

// The start of a line, at most `room` bytes of it (never 0): up to its last space that fits, else as much as fits.
Piece first_piece(std::string_view line, std::string_view colour, std::size_t room)
{
    Piece most{.colour = colour};
    Piece at_a_space;
    for (std::size_t at = 0; at < line.size();)
    {
        if (line[at] == ' ' && at > 0)
            at_a_space = {.text = line.substr(0, at), .taken = at + 1, .colour = colour};
        auto const thing = line.substr(at, one_thing(line.substr(at)));
        if (at + thing.size() > room)
            break;
        if (thing.starts_with("|c"))
            colour = thing;
        else if (thing == "|r")
            colour = {};
        at += thing.size();
        most = {.text = line.substr(0, at), .taken = at, .colour = colour};
    }
    if (most.taken == line.size())
        return most;
    if (at_a_space.taken != 0)
        return at_a_space;
    if (most.taken == 0) // a link longer than a line
    {
        most.text = fit(line, room);
        most.taken = most.text.size();
    }
    return most;
}

} // namespace

std::vector<std::string> motd_lines(std::string_view text)
{
    text = first_string(text);
    std::vector<std::string> lines;
    bool shown = false;
    while (!text.empty())
    {
        auto const end = text.find('\n');
        auto line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        shown = shown || line.find_first_not_of(' ') != std::string_view::npos;
        std::string_view colour;
        do
        {
            auto const piece = first_piece(line, colour, max_motd_line - colour.size());
            lines.push_back(std::string{colour} + std::string{piece.text});
            line.remove_prefix(piece.taken);
            colour = piece.colour;
        } while (!line.empty());
    }
    if (!shown)
        lines.clear();
    return lines;
}

std::vector<std::uint8_t> write_motd(std::span<const std::string> lines)
{
    bytes::Writer w{128};
    w.u32(static_cast<std::uint32_t>(lines.size()));
    for (auto const& line : lines)
        w.cstring(fit(first_string(line), max_motd_line));
    return std::move(w).take();
}

cm::expected<std::vector<std::string>, std::string> read_motd(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    std::vector<std::string> lines;
    auto const count = r.u32();
    for (std::uint32_t i = 0; r.ok() && i < count; ++i)
        lines.emplace_back(r.cstring(max_motd_line));
    return done(r, std::move(lines), "SMSG_MOTD");
}

std::vector<std::uint8_t> write_server_text(std::string_view text)
{
    bytes::Writer w{64};
    w.u32(server_message_text);
    w.cstring(fit(first_string(text), max_server_message));
    return std::move(w).take();
}

cm::expected<std::string, std::string> read_server_text(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    if (r.u32() != server_message_text)
        return cm::unexpected(std::string{"SMSG_SERVER_MESSAGE: not a text of its own"});
    std::string text{r.cstring(max_server_message)};
    return done(r, std::move(text), "SMSG_SERVER_MESSAGE");
}

} // namespace cm::client
