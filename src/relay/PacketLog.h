// SPDX-License-Identifier: MIT
// What the clients send and are sent, written down when asked (cm packets start): one .pkt file for each session, in the format 3.1 that the
// tools for captures read (WowPacketParser). As the client has it, the header not encrypted. From the answer to its proof on: neither the
// proof nor a key is ever in it. The rest is, what players whisper too: it is off unless asked, for a time, and stays in the data directory.
#pragma once

#include <cm/bytes/Expected.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace cm::relay
{

class PacketLog
{
public:
    using Clock = std::chrono::steady_clock;
    enum class From : std::uint8_t
    {
        client,
        server,
    };
    static constexpr std::size_t max_file = std::size_t{256} * 1024 * 1024; // then that session is not written any more

    explicit PacketLog(std::filesystem::path folder, std::size_t most = max_file) : m_folder(std::move(folder)), m_most(most) {}

    // `account`: that one alone, as the login service writes it; empty: all. It ends what was asked before.
    [[nodiscard]] cm::expected<void, std::string> start(std::string account, std::chrono::seconds lasts, Clock::time_point now = Clock::now());
    void stop();
    // What went wrong with a file, once: empty when nothing did.
    [[nodiscard]] std::string add(std::uint64_t session, std::string_view account, std::uint16_t build, From from, std::uint16_t opcode,
        std::span<const std::uint8_t> body, Clock::time_point now = Clock::now());
    void ended(std::uint64_t session) { m_files.erase(session); }

    [[nodiscard]] bool on(Clock::time_point now = Clock::now()) const noexcept { return m_on && now < m_until; }
    [[nodiscard]] boost::json::object status(Clock::time_point now = Clock::now()) const;

private:
    struct File
    {
        std::ofstream out;
        std::filesystem::path path;
        std::size_t size = 0;
        std::uint64_t packets = 0;
        bool full = false;
    };

    std::filesystem::path m_folder;
    std::size_t m_most;
    bool m_on = false;
    std::string m_account;
    Clock::time_point m_began{};
    Clock::time_point m_until{};
    std::map<std::uint64_t, File> m_files;
};

} // namespace cm::relay
