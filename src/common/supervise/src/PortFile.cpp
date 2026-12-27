// SPDX-License-Identifier: MIT
#include <cm/supervise/PortFile.h>

#include <array>
#include <charconv>
#include <fstream>
#include <system_error>

namespace cm::supervise
{

cm::expected<void, std::string> write_port_file(std::filesystem::path const& file, std::uint16_t port)
{
    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out{temporary, std::ios::trunc};
        if (!out)
            return cm::unexpected("cannot write " + temporary.string());
        out << port << '\n';
        out.flush();
        if (!out)
            return cm::unexpected("cannot write " + temporary.string());
    }
    std::error_code error;
    std::filesystem::permissions(temporary, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, error);
    if (error)
        return cm::unexpected(temporary.string() + ": " + error.message());
    std::filesystem::rename(temporary, file, error);
    if (error)
        return cm::unexpected("cannot replace " + file.string() + ": " + error.message());
    return {};
}

std::optional<std::uint16_t> read_port_file(std::filesystem::path const& file)
{
    std::ifstream in{file};
    if (!in)
        return std::nullopt;
    std::array<char, 16> buffer{};
    in.read(buffer.data(), buffer.size());
    std::string_view text{buffer.data(), static_cast<std::size_t>(in.gcount())};
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.remove_suffix(1);
    unsigned value = 0;
    auto const [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value == 0 || value > 65535)
        return std::nullopt;
    return static_cast<std::uint16_t>(value);
}

} // namespace cm::supervise
