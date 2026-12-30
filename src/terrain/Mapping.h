// SPDX-License-Identifier: MIT
// A file seen in memory without being read: the system brings its pages when they are looked at, shares them between the
// processes that see the same file, and takes them back when memory lacks. Only read.
//
// The file must never be written over or cut where it is: on Linux and macOS, looking at a page that is no more kills the
// process. Replace it by its name (write beside, then rename), as cm_extract does: who had the old one keeps it. On Windows,
// its directory cannot be renamed as long as it is seen.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

namespace cm::terrain
{

class Mapping
{
public:
    // An error without the path. An empty file is no error: no bytes.
    [[nodiscard]] static cm::expected<Mapping, std::string> open(std::filesystem::path const& path);

    Mapping() = default;
    Mapping(Mapping&& other) noexcept;
    Mapping& operator=(Mapping&& other) noexcept;
    Mapping(Mapping const&) = delete;
    Mapping& operator=(Mapping const&) = delete;
    ~Mapping() { close(); }

    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept { return {m_data, m_size}; } // they stay in place when this object moves

private:
    void close() noexcept;

    std::uint8_t const* m_data = nullptr;
    std::size_t m_size = 0;
};

} // namespace cm::terrain
