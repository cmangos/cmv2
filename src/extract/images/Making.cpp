// SPDX-License-Identifier: MIT
#include "extract/images/Making.h"

#include "extract/images/Png.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace cm::extract
{

Done share(PartContext const& context, std::size_t count, std::function<Done(std::size_t)> const& work)
{
    std::mutex mutex; // of what follows, and of context.stop
    std::size_t next = 0;
    std::optional<std::string> error;
    std::exception_ptr thrown;
    auto const run = [&] {
        for (;;)
        {
            std::size_t mine = 0;
            {
                std::scoped_lock const lock{mutex};
                if (error || thrown || next == count)
                    return;
                try
                {
                    if (context.stop && context.stop())
                    {
                        error = "stopped";
                        return;
                    }
                }
                catch (...)
                {
                    thrown = std::current_exception();
                    return;
                }
                mine = next++;
            }
            try
            {
                if (auto done = work(mine); !done)
                {
                    std::scoped_lock const lock{mutex};
                    if (!error)
                        error = std::move(done.error());
                }
            }
            catch (...)
            {
                std::scoped_lock const lock{mutex};
                if (!thrown)
                    thrown = std::current_exception();
            }
        }
    };
    std::vector<std::thread> others;
    auto const wanted = std::min<std::size_t>({context.threads, count, 64});
    others.reserve(wanted);
    try
    {
        while (others.size() + 1 < wanted)
            others.emplace_back(run);
    }
    catch (std::system_error const&) // NOLINT(bugprone-empty-catch): no more threads, those there are do it all
    {
    }
    run();
    for (auto& thread : others)
        thread.join();
    if (thrown)
        std::rethrow_exception(thrown);
    if (error)
        return cm::unexpected(std::move(*error));
    return {};
}

Done check_options(double scale, std::uint32_t colors)
{
    if (!(scale >= 0.05 && scale <= 1.0))
        return cm::unexpected(std::string{"the scale goes from 0.05 to 1"});
    if (colors != 0 && (colors < 2 || colors > 256))
        return cm::unexpected(std::string{"the colours go from 2 to 256, or 0 for all of them"});
    return {};
}

Done check_pictures(ClientFiles const& client)
{
    constexpr std::string_view pictures = "Data/interface.MPQ";
    if (client.expansion() == link::Expansion::classic &&
        std::ranges::none_of(client.archives(), [&](auto const& archive) { return archive.name == pictures; }))
        return cm::unexpected(std::format("{} is missing or damaged: the icons and the maps of 1.12.1 are in it", pictures));
    return {};
}

cm::expected<ReadTable, std::string> read_table(ClientFiles const& client, std::string const& name, std::uint32_t record_size)
{
    auto const file = "DBFilesClient\\" + name + ".dbc";
    auto bytes = client.read(file);
    if (!bytes)
        return cm::unexpected(std::move(bytes.error()));
    ReadTable out{std::move(*bytes), {}};
    auto table = Table::parse(out.bytes);
    if (!table)
        return cm::unexpected(file + ": " + table.error());
    if (table->record_size() != record_size)
        return cm::unexpected(std::format("{}: records of {} bytes, not {}", file, table->record_size(), record_size));
    out.table = *table;
    return out;
}

Done write_file(std::filesystem::path const& path, std::span<const std::uint8_t> bytes)
{
    std::ofstream out{path, std::ios::binary};
    out.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out)
        return cm::unexpected(cm::paths::to_utf8(path) + ": cannot write it");
    return {};
}

Done write_file(std::filesystem::path const& path, std::string_view text)
{
    return write_file(path, std::span{reinterpret_cast<std::uint8_t const*>(text.data()), text.size()});
}

Done write_png(std::filesystem::path const& path, Image const& image, std::uint32_t colors)
{
    auto const png = to_png(image, colors);
    if (!png)
        return cm::unexpected(cm::paths::to_utf8(path) + ": " + png.error());
    return write_file(path, *png);
}

std::string file_name(std::string_view text)
{
    constexpr std::size_t longest = 200; // 255 with what is added to it, everywhere
    if (text.size() > longest)
        return {};
    auto out = lower(text);
    for (auto& c : out)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            c = '_';
    constexpr std::array<std::string_view, 4> kept{"con", "prn", "aux", "nul"};
    bool const port = out.size() == 4 && (out.starts_with("com") || out.starts_with("lpt")) && out[3] >= '0' && out[3] <= '9';
    if (port || std::ranges::contains(kept, out))
        out += '_';
    return out;
}

std::string json_text(std::string_view text)
{
    std::string out{'"'};
    for (char const c : text)
    {
        auto const code = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\')
            out += {'\\', c};
        else if (code < 0x20 || code == 0x7F)
            out += std::format("\\u{:04x}", code);
        else
            out += code < 0x80 ? c : '?';
    }
    return out + '"';
}

std::string some_of(std::vector<std::string> const& names)
{
    constexpr std::size_t shown = 20;
    std::string out;
    for (std::size_t i = 0; i < std::min(names.size(), shown); ++i)
        out += (i == 0 ? "" : ", ") + names[i];
    if (names.size() > shown)
        out += std::format(" and {} more", names.size() - shown);
    return out;
}

} // namespace cm::extract
