// SPDX-License-Identifier: MIT
#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>

namespace cm::extract
{

namespace fs = std::filesystem;

namespace
{

constexpr std::string_view manifest_first = "cm_extract manifest 1";
constexpr std::string_view progress_first = "cm_extract progress 1";
constexpr std::uintmax_t max_manifest = 64U << 20;

template <class T>
bool number(std::string_view text, T& out)
{
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc{} && end == text.data() + text.size();
}

// Up to the next space; the text goes on after it.
std::string_view word(std::string_view& text)
{
    auto const end = std::min(text.find(' '), text.size());
    auto const out = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    return out;
}

bool is_hash(std::string_view text)
{
    return text.size() == 64 && std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

void take(Manifest& out, std::string_view line)
{
    auto rest = line;
    auto const key = word(rest);
    if (key == "part")
        out.part = rest;
    else if (key == "format")
        number(rest, out.format);
    else if (key == "version")
        out.version = rest;
    else if (key == "build")
        number(rest, out.build);
    else if (key == "locale")
        out.locale = rest == "-" ? "" : rest;
    else if (key == "client")
        out.client = rest;
    else if (key == "archive")
        out.archives.emplace_back(rest);
    else if (key == "note")
        out.notes.emplace_back(rest);
    else if (key == "end")
    {
        std::size_t count = 0;
        out.whole = number(rest, count) && count == out.files.size();
    }
    else if (key == "file")
    {
        FileMark file;
        file.hash = word(rest);
        if (is_hash(file.hash) && number(word(rest), file.size) && good_name(rest))
            out.files.insert_or_assign(std::string{rest}, file);
    }
}

std::optional<Manifest> read_lines(fs::path const& path, std::string_view first)
{
    std::error_code error;
    if (!fs::is_regular_file(path, error) || fs::file_size(path, error) > max_manifest || error)
        return std::nullopt;
    std::ifstream in{path, std::ios::binary};
    std::string line;
    if (!std::getline(in, line) || in.eof() || line != first)
        return std::nullopt;
    Manifest out;
    while (std::getline(in, line) && !in.eof()) // without its end: it was being written
        take(out, line);
    return out;
}

} // namespace

fs::path manifest_path(fs::path const& root, link::Expansion version, PartInfo const& part)
{
    auto const dir = root / link::to_string(version);
    return part.shared ? dir / (std::string{part.name} + ".txt") : dir / part.place / "manifest.txt";
}

std::optional<Manifest> read_manifest(fs::path const& path)
{
    return read_lines(path, manifest_first);
}

std::optional<Manifest> read_progress(fs::path const& path)
{
    return read_lines(path, progress_first);
}

std::string progress_head(std::string_view client)
{
    return std::format("{}\nclient {}\n", progress_first, client);
}

std::string file_line(std::string_view path, FileMark const& file)
{
    return std::format("file {} {} {}\n", file.hash, file.size, path);
}

std::string to_text(Manifest const& manifest)
{
    auto out = std::format("{}\npart {}\nformat {}\nversion {}\nbuild {}\nlocale {}\nclient {}\n", manifest_first, manifest.part,
                           manifest.format, manifest.version, manifest.build, manifest.locale.empty() ? "-" : manifest.locale,
                           manifest.client);
    for (auto const& archive : manifest.archives)
        out += "archive " + archive + "\n";
    for (auto const& note : manifest.notes)
        out += "note " + note + "\n";
    for (auto const& [name, file] : manifest.files)
        out += file_line(name, file);
    return out + std::format("end {}\n", manifest.files.size());
}

std::string command_for(fs::path const& root, link::Expansion version, PartInfo const& part)
{
    constexpr std::string_view numbers[] = {"1.12.1", "2.4.3", "3.3.5a"};
    std::error_code error;
    auto const whole = fs::absolute(root, error);
    return std::format(R"(cm_extract --client "<the folder of your {} client>" --out "{}" --only {})",
                       numbers[static_cast<std::size_t>(version)], cm::paths::to_utf8(error ? root : whole), part.name);
}

cm::expected<Manifest, std::string> find_part(fs::path const& root, link::Expansion version, PartInfo const& part)
{
    auto const path = manifest_path(root, version, part);
    auto const place = part.shared ? root / part.place : path.parent_path();
    auto const again = "run " + command_for(root, version, part);
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(place) + ": " + what); };

    std::error_code error;
    if (!fs::exists(place, error) || !fs::exists(path, error))
        return fail(std::format("the {} of {} are not there: {}", part.name, link::to_string(version), again));
    auto manifest = read_manifest(path);
    if (!manifest)
        return fail(std::format("not made by this version of cm_extract: {}", again));
    if (!manifest->whole)
        return fail(std::format("its manifest is damaged: {}", again));
    if (manifest->part != part.name || manifest->version != link::to_string(version))
        return fail(std::format("it holds the {} of {}, not the {} of {}: {}", manifest->part, manifest->version, part.name,
                                link::to_string(version), again));
    if (manifest->format < part.format)
        return fail(std::format("made by an older cm_extract (format {}, {} is needed): {}", manifest->format, part.format, again));
    if (manifest->format > part.format)
        return fail(std::format("made by a newer cm_extract (format {}, this program knows {}): update this program, or {}",
                                manifest->format, part.format, again));
    return std::move(*manifest);
}

bool good_name(std::string_view path) noexcept
{
    bool first = true; // of a word between two '/'
    for (char const c : path)
    {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || std::string_view{"\\:*?\"<>|"}.contains(c))
            return false;
        if (first && (c == '/' || c == '.' || c == ' '))
            return false;
        first = c == '/';
    }
    return !first && path.back() != '.' && path.back() != ' ';
}

} // namespace cm::extract
