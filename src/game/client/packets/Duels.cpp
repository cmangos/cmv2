// SPDX-License-Identifier: MIT
#include "game/client/packets/Duels.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

std::vector<std::uint8_t> write_duel_requested(std::uint64_t flag, std::uint64_t from)
{
    bytes::Writer w{16};
    w.u64(flag);
    w.u64(from);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_duel_countdown(std::uint32_t ms)
{
    bytes::Writer w{4};
    w.u32(ms);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_duel_complete(bool fought)
{
    return {fought ? std::uint8_t{1} : std::uint8_t{0}};
}

std::vector<std::uint8_t> write_duel_winner(bool fled, std::string_view winner, std::string_view loser)
{
    constexpr std::size_t longest = 47; // what its client holds
    std::vector<std::uint8_t> out{fled ? std::uint8_t{1} : std::uint8_t{0}};
    for (auto const name : {winner.substr(0, longest), loser.substr(0, longest)})
    {
        out.insert(out.end(), name.begin(), name.end());
        out.push_back(0);
    }
    return out;
}

cm::expected<std::uint64_t, std::string> read_duel_answer(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const flag = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"the answer to a duel: not a GUID"});
    return flag;
}

} // namespace cm::client
