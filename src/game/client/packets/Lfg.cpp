// SPDX-License-Identifier: MIT
#include "game/client/packets/Lfg.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <concepts>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cm::client::lfg
{

namespace
{

constexpr std::size_t max_text = 255; // the client's buffers hold 256 with the zero

// Each packet is described once, by a layout(io, it): In reads it, Out writes it.
class In
{
public:
    explicit In(std::span<const std::uint8_t> body) : m_in(body) {}

    void operator()(std::uint8_t& value) { value = m_in.u8(); }
    void operator()(std::uint32_t& value) { value = m_in.u32(); }
    void operator()(std::int32_t& value) { value = m_in.i32(); }
    void operator()(std::uint64_t& value) { value = m_in.u64(); }
    void operator()(std::string& value) { value = m_in.cstring(max_text); }
    // Count: the type of how many there are.
    template <std::unsigned_integral Count, class T>
    void list(std::vector<T>& values)
    {
        Count count = 0;
        (*this)(count);
        if (count > m_in.remaining()) // each is a byte at least
            return m_in.skip(count); // an error
        values.assign(count, T{});
        for (auto& one : values)
            if (m_in.ok())
                layout(*this, one);
    }
    [[nodiscard]] bool whole() const { return m_in.at_end(); }

private:
    bytes::Reader m_in;
};

class Out
{
public:
    void operator()(std::uint8_t value) { m_out.u8(value); }
    void operator()(std::uint32_t value) { m_out.u32(value); }
    void operator()(std::int32_t value) { m_out.i32(value); }
    void operator()(std::uint64_t value) { m_out.u64(value); }
    void operator()(std::string const& value) { m_out.cstring(std::string_view{value}.substr(0, std::min(value.find('\0'), max_text))); }
    template <std::unsigned_integral Count, class T>
    void list(std::vector<T> const& values)
    {
        auto const count = static_cast<Count>(std::min<std::size_t>(values.size(), std::numeric_limits<Count>::max()));
        (*this)(count);
        for (std::size_t i = 0; i < count; ++i)
            layout(*this, values[i]);
    }
    [[nodiscard]] std::vector<std::uint8_t> take() { return std::move(m_out).take(); }

private:
    bytes::Writer m_out{64};
};

template <class T, class U>
concept A = std::same_as<std::remove_const_t<T>, U>;

template <class T>
    requires std::integral<std::remove_const_t<T>>
void layout(auto& io, T& value)
{
    io(value);
}

void layout(auto& io, A<Join> auto& it)
{
    io(it.roles);
    io(it.no_partial_clear);
    io(it.achievements);
    io.template list<std::uint8_t>(it.dungeons);
    io.template list<std::uint8_t>(it.needs);
    io(it.comment);
}

void layout(auto& io, A<Answer> auto& it)
{
    io(it.id);
    io(it.accept);
}

void layout(auto& io, A<Closed> auto& it)
{
    io(it.dungeon);
    io(it.why);
}

void layout(auto& io, A<ClosedTo> auto& it)
{
    io(it.guid);
    io.template list<std::uint32_t>(it.dungeons);
}

void layout(auto& io, A<JoinAnswer> auto& it)
{
    io(it.result);
    io(it.check);
    if (it.result == static_cast<std::uint32_t>(JoinResult::party_closed))
        io.template list<std::uint8_t>(it.closed);
}

void layout_update(auto& io, A<Update> auto& it, bool party)
{
    std::uint8_t zero = 0;
    std::string comment;
    io(it.type);
    io(it.waits);
    if (it.waits == 0)
        return;
    if (party)
        io(it.joined);
    io(it.queued);
    for (int i = 0; i < (party ? 5 : 2); ++i) // two flags; whom a party of the raid browser looks for
        io(zero);
    io.template list<std::uint8_t>(it.dungeons);
    io(comment);
}

void layout(auto& io, A<QueueTimes> auto& it)
{
    io(it.dungeon);
    io(it.mine);
    io(it.average);
    io(it.tank);
    io(it.healer);
    io(it.damage);
    io(it.tanks_needed);
    io(it.healers_needed);
    io(it.damage_needed);
    io(it.since);
}

void layout(auto& io, A<RoleLine> auto& it)
{
    io(it.guid);
    io(it.answered);
    io(it.roles);
    io(it.level);
}

void layout(auto& io, A<RoleCheck> auto& it)
{
    io(it.state);
    io(it.begins);
    io.template list<std::uint8_t>(it.dungeons);
    io.template list<std::uint8_t>(it.members);
}

void layout(auto& io, A<RoleChosen> auto& it)
{
    io(it.guid);
    io(it.plays);
    io(it.roles);
}

void layout(auto& io, A<ProposalLine> auto& it)
{
    io(it.roles);
    io(it.self);
    io(it.in_dungeon);
    io(it.same_group);
    io(it.answered);
    io(it.accepted);
}

void layout(auto& io, A<Proposal> auto& it)
{
    io(it.dungeon);
    io(it.state);
    io(it.id);
    io(it.bosses_dead);
    io(it.silent);
    io.template list<std::uint8_t>(it.players);
}

void layout(auto& io, A<BootVote> auto& it)
{
    io(it.going_on);
    io(it.voted);
    io(it.agrees);
    io(it.victim);
    io(it.votes);
    io(it.agree);
    io(it.seconds);
    io(it.needed);
    io(it.reason);
}

struct Random // of PlayerInfo
{
    std::uint32_t dungeon = 0;
};
void layout(auto& io, A<Random> auto& it)
{
    std::uint8_t none = 0;
    std::uint32_t nothing = 0;
    io(it.dungeon);
    io(none); // done today
    for (int i = 0; i < 4; ++i)
        io(nothing); // money, experience, and what a stranger adds to them
    io(none);        // items
}

template <class T>
std::optional<T> read(std::span<const std::uint8_t> body)
{
    In in{body};
    T out;
    layout(in, out);
    return in.whole() ? std::optional{std::move(out)} : std::nullopt;
}

template <class T>
std::vector<std::uint8_t> write(T const& it)
{
    Out out;
    layout(out, it);
    return out.take();
}

} // namespace

std::optional<Join> read_join(std::span<const std::uint8_t> body)
{
    return read<Join>(body);
}
std::vector<std::uint8_t> write_join(Join const& join)
{
    return write(join);
}
std::optional<Answer> read_answer(std::span<const std::uint8_t> body)
{
    return read<Answer>(body);
}
std::vector<std::uint8_t> write_answer(Answer const& answer)
{
    return write(answer);
}
std::optional<std::uint8_t> read_byte(std::span<const std::uint8_t> body)
{
    return read<std::uint8_t>(body);
}
std::optional<std::uint32_t> read_dungeon(std::span<const std::uint8_t> body)
{
    return read<std::uint32_t>(body);
}
std::vector<std::uint8_t> write_dungeon(std::uint32_t dungeon)
{
    return write(dungeon);
}

std::vector<std::uint8_t> write_join_answer(JoinAnswer const& answer)
{
    return write(answer);
}
std::optional<JoinAnswer> read_join_answer(std::span<const std::uint8_t> body)
{
    return read<JoinAnswer>(body);
}

std::vector<std::uint8_t> write_update(Update const& update, bool party)
{
    Out out;
    layout_update(out, update, party);
    return out.take();
}
std::optional<Update> read_update(std::span<const std::uint8_t> body, bool party)
{
    In in{body};
    Update out;
    layout_update(in, out, party);
    return in.whole() ? std::optional{std::move(out)} : std::nullopt;
}

std::vector<std::uint8_t> write_queue_times(QueueTimes const& times)
{
    return write(times);
}
std::optional<QueueTimes> read_queue_times(std::span<const std::uint8_t> body)
{
    return read<QueueTimes>(body);
}

std::optional<std::vector<std::uint8_t>> write_role_check(RoleCheck const& check)
{
    return check.members.empty() ? std::nullopt : std::optional{write(check)};
}
std::optional<RoleCheck> read_role_check(std::span<const std::uint8_t> body)
{
    return read<RoleCheck>(body);
}

std::vector<std::uint8_t> write_role_chosen(RoleChosen const& chosen)
{
    return write(chosen);
}
std::optional<RoleChosen> read_role_chosen(std::span<const std::uint8_t> body)
{
    return read<RoleChosen>(body);
}

std::vector<std::uint8_t> write_proposal(Proposal const& proposal)
{
    if (proposal.players.size() <= max_players)
        return write(proposal);
    auto fewer = proposal;
    fewer.players.resize(max_players);
    return write(fewer);
}
std::optional<Proposal> read_proposal(std::span<const std::uint8_t> body)
{
    return read<Proposal>(body);
}

std::vector<std::uint8_t> write_boot_vote(BootVote const& vote)
{
    return write(vote);
}
std::optional<BootVote> read_boot_vote(std::span<const std::uint8_t> body)
{
    return read<BootVote>(body);
}

std::vector<std::uint8_t> write_player_info(PlayerInfo const& info)
{
    std::vector<Random> random;
    for (auto const one : info.random)
        random.push_back({one});
    Out out;
    out.list<std::uint8_t>(random);
    out.list<std::uint32_t>(info.closed);
    return out.take();
}
std::optional<PlayerInfo> read_player_info(std::span<const std::uint8_t> body)
{
    In in{body};
    std::vector<Random> random;
    PlayerInfo out;
    in.list<std::uint8_t>(random);
    in.list<std::uint32_t>(out.closed);
    for (auto const& one : random)
        out.random.push_back(one.dungeon);
    return in.whole() ? std::optional{std::move(out)} : std::nullopt;
}

std::vector<std::uint8_t> write_party_info(std::vector<ClosedTo> const& closed)
{
    Out out;
    out.list<std::uint8_t>(closed);
    return out.take();
}
std::optional<std::vector<ClosedTo>> read_party_info(std::span<const std::uint8_t> body)
{
    In in{body};
    std::vector<ClosedTo> out;
    in.list<std::uint8_t>(out);
    return in.whole() ? std::optional{std::move(out)} : std::nullopt;
}

std::vector<std::uint8_t> write_no_search_results(std::uint32_t raid)
{
    bytes::Writer w{25};
    w.u32(raid >> 24U);
    w.u32(raid & 0xFFFFFFU);
    w.u8(0);
    for (int i = 0; i < 4; ++i)
        w.u32(0);
    return std::move(w).take();
}

} // namespace cm::client::lfg
