// SPDX-License-Identifier: MIT
// The messages of the local API of every service of the centre (the supervisor, the login service, the store, the social service): one JSON
// object per line, UTF-8, ended by '\n', on the service's Unix socket (Services.h says which socket).
//
//   client → server  {"op":"cmd","id":7,"name":"account.create","args":{"name":"bob","password":"..."}}
//   server → client  {"op":"reply","id":7,"ok":true,"data":{...}}
//                    {"op":"reply","id":7,"ok":false,"error":{"code":"not_found","message":"..."}}
//
// - id: an integer or a string of at most max_id_size bytes, chosen by the client and echoed in the reply; null in
//   the reply to a message whose id could not be read.
// - name: a command "domain.verb" (Commands.h); args: an object, which may be left out.
// - A request is at most max_request_size bytes, its newline excluded; nested at most max_depth levels. Unknown
//   members are refused, so that a typo never goes unnoticed.
// - Errors carry a stable code (admin::code) and a message for people.
// - Subscriptions (following processes' lines; later the administration page):
//     client → server  {"op":"sub","id":8,"name":"log.follow","args":{"level":"debug"}}
//     server → client  {"op":"reply","id":8,"ok":true,"data":{...}}        accepted (or refused: then nothing more)
//                      {"op":"event","sub":8,"name":"log","data":{...}}   as long as it lasts, in any number
//     client → server  {"op":"unsub","id":9,"sub":8}                       → {"op":"reply","id":9,"ok":true,...}
//   A subscription's id is its `sub` request's, unique among the connection's open ones; it ends with `unsub`, or when
//   the client leaves (closing the connection ends all of them). A client that does not read its events loses them:
//   the server never waits for it (what is lost is the subscription's to tell, in its later events).
// - `snapshot` comes with the administration page.
//
// Parsing never throws: Boost.JSON is used through its error_code functions.
#pragma once

#include <cm/bytes/Expected.h>

#include <boost/json/object.hpp>
#include <boost/json/value.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

namespace cm::admin
{

inline constexpr int version = 1;
inline constexpr std::size_t max_request_size = std::size_t{64} << 10U;
inline constexpr std::size_t max_reply_size = std::size_t{16} << 20U;
inline constexpr std::size_t max_id_size = 64;
inline constexpr std::size_t max_depth = 16;

// Error codes, stable for scripts and the admin page.
namespace code
{
inline constexpr std::string_view bad_request = "bad_request";           // not a message of this API
inline constexpr std::string_view too_large = "too_large";               // a request over max_request_size
inline constexpr std::string_view unknown_command = "unknown_command";
inline constexpr std::string_view invalid_argument = "invalid_argument"; // missing, unknown, wrong type or value
inline constexpr std::string_view not_found = "not_found";               // no such account, realm, ban, setting
inline constexpr std::string_view conflict = "conflict";                 // already exists, or not in that state
inline constexpr std::string_view unavailable = "unavailable";           // the database is busy: try again
inline constexpr std::string_view internal = "internal";                 // a bug or a damaged database (logged)
} // namespace code

struct ApiError
{
    std::string code;
    std::string message;
};

[[nodiscard]] ApiError make_error(std::string_view code, std::string message);

// What a request asks: a command, or to start or end a subscription.
enum class Op : std::uint8_t
{
    cmd,
    sub,
    unsub,
};

inline constexpr std::size_t max_subscriptions = 16; // open at once on one connection

struct Request
{
    boost::json::value id;
    std::string name;          // cmd, sub; empty for unsub
    boost::json::object args;  // cmd, sub
    Op op = Op::cmd;
    boost::json::value sub{};  // unsub: the id of the subscription it ends
};

// A message that is not a valid request: what to answer, with its id when it could be read.
struct BadRequest
{
    boost::json::value id;
    ApiError error;
};

// One line, without its newline.
[[nodiscard]] cm::expected<Request, BadRequest> parse_request(std::string_view line);
// The request as one line, newline included.
[[nodiscard]] std::string encode_request(Request const& request);

using Result = cm::expected<boost::json::value, ApiError>;

// The reply as one line, newline included.
[[nodiscard]] std::string encode_reply(boost::json::value const& id, Result const& result);

struct Reply
{
    boost::json::value id;
    Result result;
};

// A reply line (without its newline), as the command line reads it.
[[nodiscard]] cm::expected<Reply, std::string> parse_reply(std::string_view line);

// An event of a subscription, as one line, newline included.
[[nodiscard]] std::string encode_event(boost::json::value const& sub, std::string_view name,
                                       boost::json::value const& data);

struct Event
{
    boost::json::value sub;
    std::string name;
    boost::json::value data;
};

// A line from the server (without its newline): a reply or an event.
[[nodiscard]] cm::expected<std::variant<Reply, Event>, std::string> parse_message(std::string_view line);

} // namespace cm::admin
