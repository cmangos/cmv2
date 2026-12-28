// SPDX-License-Identifier: MIT
// The launch block: what a supervisor gives a process it launches, on the process's standard input (never on its
// command line).
//
//     cmnode2
//     process 1042
//     realm 2
//     profile tbc-continents
//     identity map cmlink1/127.0.0.1:40123/q2Yb3cVhQ0mWb4m5xF9h1w/oekVYFTgT6yJmunydRMs3Ael28TqLCrTof_G4NJTaB8/PZpJ-A
//     login 192.168.1.10:3725
//     store 192.168.1.10:3726
//     social 192.168.1.10:3727
//     centre_key Xb2kq0V9yJmunydRMs3Ael28TqLCrTof_G4NJTaB8oe
//
// The first line names the format and its version. Then one `<key> <value>` per line ('\n'): one space after the
// key; a value is printable ASCII, words separated by one space (only `identity` has two: its kind, its invitation).
// Numbers in decimal, without sign or leading zero. The supervisor writes it all and closes the pipe: the process
// reads to the end of its input (at most max_launch_block bytes).
//
//   process     the id its supervisor knows it by (u64, not 0): a process id given by the login service, a service id
//   realm       the realm a game process serves (1-255); absent for a centre service
//   profile     the profile it was started from
//   identity    `<kind> <invitation>`, one line per identity (one or two, never twice the same kind): the
//               invitation leads to the supervisor's local link (loopback) with a one-time token. The process makes
//               one key pair per identity; it connects to its supervisor with the first one (SupervisedLink). Game
//               kinds (map, relay) and a centre kind (login, store, social: one identity) never mix
//   login, store, social   where each of the centre's services listens (`host:port`, IPv6 in brackets)
//   centre_key  the centre's server key, to pin on the three links
//
// Extra lines read here: `port_file <path>`, where the supervisor writes its port when it moves
// (PortFile.h; written only when its path is a value of the block).
//
// A known key given twice (identity excepted) is an error, a missing one too. Unknown keys are kept, in order, in
// `extra` (a newer supervisor may write more; the centre adds lines for its own services) and written back by
// to_string().
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Invitation.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Supervision.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::supervise
{

inline constexpr std::string_view launch_block_format = "cmnode2";
inline constexpr std::size_t max_launch_block = 4096;
// The extra line that says how the process reaches the others (link::Transport); left out: by itself.
inline constexpr std::string_view transport_key = "transport";

// Where a service listens.
struct Address
{
    std::string host; // DNS name, IPv4, or IPv6 (without brackets)
    std::uint16_t port = 0;

    bool operator==(const Address&) const = default;
};

// Whether a text can be a value of the block: printable ASCII words separated by one space.
[[nodiscard]] bool is_block_value(std::string_view value) noexcept;

// Any text as one value of the block (a path, a password): every byte outside '!'..'~', and '%' itself, written %XX
// (upper-case hexadecimal). The empty text has no value: its line is left out.
[[nodiscard]] std::string encode_text(std::string_view text);
// The reverse; nothing if a '%' is not followed by two hexadecimal digits.
[[nodiscard]] std::optional<std::string> decode_text(std::string_view value);

// "host:port", "[ipv6]:port".
[[nodiscard]] std::string to_string(const Address& address);
// The reverse; nothing if the host or the port is invalid.
[[nodiscard]] std::optional<Address> parse_address(std::string_view text);

struct LaunchIdentity
{
    link::ProcessKind kind = link::ProcessKind::map;
    link::Invitation invitation;

    bool operator==(const LaunchIdentity&) const = default;
};

struct LaunchInfo
{
    std::uint64_t process_id = 0;
    std::uint32_t realm = 0; // 0: none (a centre service)
    std::string profile;
    std::vector<LaunchIdentity> identities;
    Address login;
    Address store;
    Address social;
    link::Fingerprint centre_key;
    std::vector<std::pair<std::string, std::string>> extra; // other lines, in order

    // The identity of this kind, if the block has one.
    [[nodiscard]] const LaunchIdentity* identity(link::ProcessKind kind) const noexcept;
    // The value of the first extra line with this key.
    [[nodiscard]] std::optional<std::string_view> extra_value(std::string_view key) const noexcept;

    // Fails (with the reason) when a field is invalid: the text would not parse back.
    [[nodiscard]] cm::expected<std::string, std::string> to_string() const;
    [[nodiscard]] static cm::expected<LaunchInfo, std::string> parse(std::string_view text);

    bool operator==(const LaunchInfo&) const = default;
};

} // namespace cm::supervise
