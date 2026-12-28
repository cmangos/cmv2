// SPDX-License-Identifier: MIT
// The command line's side of the local API: one request line to a service's socket, its reply line. Several
// services can be asked at once (status), all within one deadline, so that a frozen one delays the view by the
// timeout once, not once per service.
#pragma once

#include <cm/admin/Envelope.h>
#include <cm/admin/Services.h>
#include <cm/bytes/Expected.h>

#include <chrono>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace cm::admin
{

// Commands that change things may take a while (an import of accounts, a backup): long enough for those.
inline constexpr std::chrono::milliseconds command_timeout = std::chrono::seconds{30};
// What a running service takes to say its state or its commands; past it, it is shown as not answering.
inline constexpr std::chrono::milliseconds quick_timeout = std::chrono::seconds{5};

struct Exchange
{
    std::filesystem::path socket;
    std::string_view service; // "login", for the messages
    std::string request;      // one line, newline included
    // The reply line (without its newline), or why there is none (filled by exchange_all).
    cm::expected<std::string, std::string> reply = cm::unexpected(std::string{"not sent"});
    bool connected = false; // the service took the connection (a missing reply then means it does not answer)
};

// Sends every request at once, waits for every reply until `timeout`.
void exchange_all(std::span<Exchange> exchanges, std::chrono::milliseconds timeout);

// One request to a service; its reply, read and as it came.
struct Answer
{
    std::string line; // without its newline
    Reply reply;
};
[[nodiscard]] cm::expected<Answer, std::string> ask(std::filesystem::path const& data_dir,
    Service service, Request const& request, std::chrono::milliseconds timeout);

} // namespace cm::admin
