// SPDX-License-Identifier: MIT
#include "relay/PacketLog.h"

#include <cm/paths/Paths.h>

#include <boost/json/array.hpp>

#include <format>
#include <utility>
#include <vector>

namespace cm::relay
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

void put(Bytes& to, std::uint32_t value, std::size_t size = 4)
{
    for (std::size_t i = 0; i < size; ++i)
        to.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

void put(Bytes& to, std::string_view text)
{
    to.insert(to.end(), text.begin(), text.end());
}

std::uint32_t ticks(PacketLog::Clock::duration since) noexcept
{
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(since).count());
}

// A name of a file on every system.
std::string plain(std::string_view name)
{
    std::string out;
    for (char const c : name)
        out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
    return out;
}

bool write(std::ofstream& out, Bytes const& bytes)
{
    for (auto const byte : bytes)
        out.put(static_cast<char>(byte));
    out.flush(); // to be read while it goes on
    return out.good();
}

} // namespace

cm::expected<void, std::string> PacketLog::start(std::string account, std::chrono::seconds lasts, Clock::time_point now)
{
    stop();
    std::error_code error;
    std::filesystem::create_directories(m_folder, error);
    if (error)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(m_folder), error.message()));
    m_account = std::move(account);
    m_began = now;
    m_until = now + lasts;
    m_on = true;
    return {};
}

void PacketLog::stop()
{
    m_on = false;
    m_files.clear();
}

std::string PacketLog::add(std::uint64_t session, std::string_view account, std::uint16_t build, From from, std::uint16_t opcode,
    std::span<const std::uint8_t> body, Clock::time_point now)
{
    if (!m_on)
        return {};
    if (now >= m_until)
    {
        stop();
        return {};
    }
    if (!m_account.empty() && m_account != account)
        return {};
    auto const [it, is_new] = m_files.try_emplace(session);
    auto& file = it->second;
    if (file.full)
        return {};
    Bytes bytes;
    if (is_new)
    {
        auto const at = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        file.path = m_folder / std::format("{:%Y%m%d-%H%M%S}-{}-{}-{}.pkt", at, plain(account), build, session);
        file.out.open(file.path, std::ios::binary | std::ios::trunc);
        put(bytes, "PKT");
        put(bytes, 0x0301, 2);
        put(bytes, 0, 1); // who captured it: unknown
        put(bytes, build);
        put(bytes, "enUS");
        bytes.resize(bytes.size() + 40); // the key of the session: never told
        put(bytes, static_cast<std::uint32_t>(at.time_since_epoch().count()));
        put(bytes, ticks(now - m_began));
        put(bytes, 0); // nothing more in the header
    }
    put(bytes, from == From::client ? "CMSG" : "SMSG");
    put(bytes, 0); // the connection
    put(bytes, ticks(now - m_began));
    put(bytes, 0); // nothing more on this packet
    put(bytes, static_cast<std::uint32_t>(body.size() + 4));
    put(bytes, opcode);
    bytes.insert(bytes.end(), body.begin(), body.end());
    if (file.size + bytes.size() > m_most)
    {
        file.full = true;
        file.out.close();
        return std::format("{} is full ({} bytes): the rest of its session is not written", cm::paths::to_utf8(file.path), file.size);
    }
    if (!write(file.out, bytes))
    {
        file.full = true;
        return std::format("{} cannot be written: the packets of its session are not", cm::paths::to_utf8(file.path));
    }
    file.size += bytes.size();
    ++file.packets;
    return {};
}

boost::json::object PacketLog::status(Clock::time_point now) const
{
    boost::json::object out{{"on", on(now)}, {"folder", cm::paths::to_utf8(m_folder)}};
    if (!on(now))
        return out;
    out["account"] = m_account.empty() ? "all" : m_account;
    out["left_s"] = std::chrono::duration_cast<std::chrono::seconds>(m_until - now).count();
    boost::json::array files;
    for (auto const& [session, file] : m_files)
        files.push_back(boost::json::object{{"file", cm::paths::to_utf8(file.path.filename())}, {"packets", file.packets}, {"bytes", file.size}, {"full", file.full}});
    out["files"] = std::move(files);
    return out;
}

} // namespace cm::relay
