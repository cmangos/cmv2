// SPDX-License-Identifier: MIT
// The masters of the taxis, and what is asked of them:
//
//   CMSG_TAXINODE_STATUS_QUERY     u64 GUID of the master: asked by itself, of each one that comes into sight
//   SMSG_TAXINODE_STATUS           u64 GUID, u8: its place is known (1); else (0) a green "!" over its head
//   CMSG_TAXIQUERYAVAILABLENODES   u64 GUID: the map, please
//   CMSG_ENABLETAXI                u64 GUID: 3.3.5a, the same of one whose place it does not know
//   SMSG_NEW_TAXI_PATH             empty: a place is learned; closes the talk, and no map comes
//   SMSG_SHOWTAXINODES             u32 1, u64 GUID, u32 the node it is at, the known nodes: bit n - 1 for the node n; 32 bytes, 3.3.5a 56
//   CMSG_ACTIVATETAXI              u64 GUID, u32 from, u32 to: there is a path between the two
//   CMSG_ACTIVATETAXIEXPRESS       u64 GUID, before 3.3.5a u32 the price, u32 how many nodes, u32 each, the first is where it is: by others
//   SMSG_ACTIVATETAXIREPLY         u32 TaxiReply
//
// For who answers:
//   - The client hides by itself the nodes of another continent, and those of an expansion its account does not have.
//   - Of two known nodes or more; of fewer it says that there is no path, and closes the talk.
//   - While the map of a master is open, another for the same one is not looked at.
//   - The price that a client says is that of its own table, without any discount: count it again.
//   - The way it asks for is the shortest, not the cheapest; a path between the two goes first, even longer.
//
// The flight itself: Paths.h.
#pragma once

#include <cm/bytes/Expected.h>

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

class TaxiNodes // those that a character knows
{
public:
    static constexpr std::uint32_t last = 448; // what the packet of 3.3.5a has room for; those before: 256

    [[nodiscard]] bool has(std::uint32_t node) const noexcept { return node >= 1 && node <= last && m_known[node - 1]; }
    void add(std::uint32_t node) noexcept // of another number: not kept
    {
        if (node >= 1 && node <= last)
            m_known[node - 1] = true;
    }
    [[nodiscard]] std::size_t count() const noexcept { return m_known.count(); }

    friend bool operator==(TaxiNodes const&, TaxiNodes const&) = default;

private:
    std::bitset<last> m_known;
};

struct TaxiMap
{
    std::uint64_t master = 0;
    std::uint32_t node = 0; // where it is
    TaxiNodes known;
};
[[nodiscard]] std::vector<std::uint8_t> write_taxi_map(TaxiMap const& map);
[[nodiscard]] cm::expected<TaxiMap, std::string> read_taxi_map(std::span<const std::uint8_t> body); // the tests

struct TaxiStatus
{
    std::uint64_t master = 0;
    bool known = false;
};
[[nodiscard]] std::vector<std::uint8_t> write_taxi_status(TaxiStatus const& status);
[[nodiscard]] cm::expected<TaxiStatus, std::string> read_taxi_status(std::span<const std::uint8_t> body); // the tests

// The three questions that are a master alone.
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_taxi_master(std::span<const std::uint8_t> body);

struct TaxiRequest
{
    std::uint64_t master = 0;
    std::optional<std::uint32_t> said_price; // before 3.3.5a, by others: never to be believed
    std::vector<std::uint32_t> nodes;        // two at least, the first is where it is
};
inline constexpr std::uint32_t most_taxi_nodes = 256;
[[nodiscard]] cm::expected<TaxiRequest, std::string> read_activate_taxi(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<TaxiRequest, std::string> read_activate_taxi_express(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_activate_taxi(TaxiRequest const& request); // the tests
[[nodiscard]] std::vector<std::uint8_t> write_activate_taxi_express(TaxiRequest const& request);

enum class TaxiReply : std::uint8_t // above, a client says nothing
{
    leaves, // the map closes; it stays open at all the others
    failed,
    no_path,
    not_enough_money,
    too_far,
    no_master,
    not_visited,
    busy,
    mounted,
    shapeshifted,
    moving,
    same_node,
    not_standing,
};
[[nodiscard]] std::vector<std::uint8_t> write_taxi_reply(TaxiReply reply);
[[nodiscard]] cm::expected<TaxiReply, std::string> read_taxi_reply(std::span<const std::uint8_t> body); // the tests

} // namespace cm::client
