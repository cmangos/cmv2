// SPDX-License-Identifier: MIT
#include "extract/client/ClientFiles.h"

#include <cm/bytes/Reader.h>
#include <cm/paths/Paths.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <span>
#include <utility>

namespace cm::extract
{

namespace fs = std::filesystem;

namespace
{

struct Known
{
    link::Expansion expansion;
    ProgramVersion version;
};
constexpr Known known_clients[] = {
    {link::Expansion::classic, {1, 12, 1, 5875}},
    {link::Expansion::tbc, {2, 4, 3, 8606}},
    {link::Expansion::wotlk, {3, 3, 5, 12340}},
};

enum class Kind : std::uint8_t
{
    needed,   // the client always has it, and what we read may be in it
    optional, // the client reads it in this place, but nothing of ours is in it
    unread,   // the client's, out of its chain (its installer's, its repair's)
};

struct Entry
{
    std::string_view name; // in Data; "@": the language
    Kind kind;
};

// In the order the client reads them: the numbered patches from the last, the language's patch, the patch, then the base
// archives. What is not there (a patch-w.mpq...) is a private server's: not read.
constexpr Entry classic_archives[] = {
    {"patch-2.MPQ", Kind::needed},   {"patch.MPQ", Kind::needed},    {"interface.MPQ", Kind::optional},
    {"misc.MPQ", Kind::optional},    {"model.MPQ", Kind::optional},  {"texture.MPQ", Kind::optional},
    {"terrain.MPQ", Kind::needed},   {"wmo.MPQ", Kind::needed},      {"sound.MPQ", Kind::optional},
    {"fonts.MPQ", Kind::optional},   {"dbc.MPQ", Kind::needed},      {"speech.MPQ", Kind::optional},
    {"base.MPQ", Kind::unread},      {"backup.MPQ", Kind::unread},
};
constexpr Entry tbc_archives[] = {
    {"patch-2.MPQ", Kind::needed},
    {"@/patch-@-2.MPQ", Kind::needed},
    {"@/patch-@.MPQ", Kind::needed},
    {"patch.MPQ", Kind::needed},
    {"expansion.MPQ", Kind::needed},
    {"common.MPQ", Kind::needed},
    {"@/locale-@.MPQ", Kind::needed},
    {"@/speech-@.MPQ", Kind::optional},
    {"@/expansion-locale-@.MPQ", Kind::needed},
    {"@/expansion-speech-@.MPQ", Kind::optional},
    {"@/base-@.MPQ", Kind::unread},
    {"@/backup-@.MPQ", Kind::unread},
};
constexpr Entry wotlk_archives[] = {
    {"patch-3.MPQ", Kind::needed},
    {"patch-2.MPQ", Kind::needed},
    {"@/patch-@-3.MPQ", Kind::needed},
    {"@/patch-@-2.MPQ", Kind::needed},
    {"@/patch-@.MPQ", Kind::needed},
    {"patch.MPQ", Kind::needed},
    {"expansion.MPQ", Kind::needed},
    {"lichking.MPQ", Kind::needed},
    {"common.MPQ", Kind::needed},
    {"common-2.MPQ", Kind::needed},
    {"@/locale-@.MPQ", Kind::needed},
    {"@/speech-@.MPQ", Kind::optional},
    {"@/expansion-locale-@.MPQ", Kind::needed},
    {"@/lichking-locale-@.MPQ", Kind::needed},
    {"@/expansion-speech-@.MPQ", Kind::optional},
    {"@/lichking-speech-@.MPQ", Kind::optional},
    {"@/base-@.MPQ", Kind::unread},
    {"@/backup-@.MPQ", Kind::unread},
};

std::span<const Entry> archives_of(link::Expansion expansion)
{
    switch (expansion)
    {
    case link::Expansion::classic: return classic_archives;
    case link::Expansion::tbc: return tbc_archives;
    case link::Expansion::wotlk: break;
    }
    return wotlk_archives;
}

// The entries of a directory by their lower case name (the client's own file system does not tell the cases apart).
std::map<std::string, fs::directory_entry> listed(fs::path const& dir)
{
    std::map<std::string, fs::directory_entry> out;
    std::error_code error;
    for (fs::directory_iterator it{dir, error}, end; !error && it != end; it.increment(error))
        out.emplace(lower(cm::paths::to_utf8(it->path().filename())), *it);
    return out;
}

std::string with_locale(std::string_view name, std::string_view locale)
{
    std::string out;
    for (char const c : name)
        if (c == '@')
            out += locale;
        else
            out += c;
    return out;
}

} // namespace

std::string lower(std::string_view text)
{
    std::string out{text};
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::optional<ProgramVersion> program_version(std::span<const std::uint8_t> program) noexcept
{
    static constexpr std::uint8_t mark[] = {0xBD, 0x04, 0xEF, 0xFE}; // VS_FIXEDFILEINFO's signature
    auto const found = std::ranges::search(program, mark);
    if (found.empty())
        return std::nullopt;
    bytes::Reader r{program.subspan(static_cast<std::size_t>(found.begin() - program.begin()))};
    r.skip(8);
    ProgramVersion v;
    v.minor = r.u16();
    v.major = r.u16();
    v.build = r.u16();
    v.patch = r.u16();
    return r.ok() ? std::optional{v} : std::nullopt;
}

cm::expected<ClientFiles, std::string> ClientFiles::open(fs::path const& root, std::string const& locale)
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(root) + ": " + what); };
    auto const top = listed(root);
    auto const exe = top.find("wow.exe");
    auto const data = top.find("data");
    std::error_code error;
    if (exe == top.end() || data == top.end() || !fs::is_directory(data->second.path(), error))
        return fail("not a client's directory (it has WoW.exe and Data)");

    Bytes program;
    constexpr std::uintmax_t max_program = 64U << 20;
    if (auto const size = fs::file_size(exe->second.path(), error); !error && size <= max_program)
    {
        program.resize(static_cast<std::size_t>(size));
        std::ifstream in{exe->second.path(), std::ios::binary};
        if (!in.read(reinterpret_cast<char*>(program.data()), static_cast<std::streamsize>(program.size())))
            return fail("cannot read its WoW.exe");
    }
    auto const version = program_version(program);
    if (!version)
        return fail("its WoW.exe does not say its version");
    auto const known = std::ranges::find_if(known_clients, [&](Known const& k) {
        return k.version.build == version->build && k.version.major == version->major;
    });
    if (known == std::end(known_clients))
        return fail("version " + std::to_string(version->major) + "." + std::to_string(version->minor) + "." +
                    std::to_string(version->patch) + " (build " + std::to_string(version->build) +
                    "); the server knows 1.12.1 (5875), 2.4.3 (8606) and 3.3.5a (12340)");
    ClientFiles out;
    out.m_expansion = known->expansion;
    out.m_build = version->build;

    auto const place = [&out](fs::path const& path) {
        std::error_code unknown;
        auto const real = fs::canonical(path, unknown);
        out.m_places.push_back(unknown ? path : real);
    };
    place(root);
    place(exe->second.path());
    place(data->second.path());

    // Its archives there, by their lower case name in Data.
    std::map<std::string, fs::path> there;
    std::vector<std::string> languages;
    auto const is_archive = [&](fs::directory_entry const& entry) {
        std::error_code ignored;
        return lower(cm::paths::to_utf8(entry.path().extension())) == ".mpq" && entry.is_regular_file(ignored);
    };
    for (auto const& [name, entry] : listed(data->second.path()))
        if (is_archive(entry))
            there.emplace(name, entry.path());
        else if (std::error_code ignored; entry.is_directory(ignored))
            for (auto const& [inner, file] : listed(entry.path()))
                if (is_archive(file))
                {
                    there.emplace(std::string{name}.append("/").append(inner), file.path());
                    if (inner == "locale-" + name + ".mpq")
                        languages.push_back(cm::paths::to_utf8(entry.path().filename()));
                }

    if (out.m_expansion != link::Expansion::classic)
    {
        std::string all;
        for (auto const& language : languages)
            all += (all.empty() ? "" : ", ") + language;
        if (!locale.empty())
        {
            auto const chosen = std::ranges::find(languages, lower(locale), &lower);
            if (chosen == languages.end())
                return fail("no language " + locale + " (it has: " + (all.empty() ? "none" : all) + ")");
            out.m_locale = *chosen;
        }
        else if (languages.size() == 1)
            out.m_locale = languages.front();
        else
            return fail(languages.empty() ? "no language (Data/<language>/locale-<language>.MPQ is missing)"
                                          : "several languages, choose one (--locale): " + all);
    }

    std::string missing;
    for (auto const& [name, kind] : archives_of(out.m_expansion))
    {
        auto const full = with_locale(name, out.m_locale);
        auto const file = there.find(lower(full));
        if (file == there.end())
        {
            if (kind == Kind::needed)
                missing += (missing.empty() ? "" : ", ") + ("Data/" + full);
            continue;
        }
        place(file->second);
        if (kind != Kind::unread)
        {
            auto mpq = Mpq::open(file->second);
            if (!mpq && kind == Kind::needed)
                return cm::unexpected(mpq.error());
            if (mpq)
                out.m_archives.push_back({"Data/" + full, std::move(*mpq)});
        }
        there.erase(file);
    }
    if (!missing.empty())
        return fail("incomplete, it lacks " + missing);
    for (auto const& [name, path] : there)
        out.m_ignored.push_back("Data/" + (name.contains('/') ? cm::paths::to_utf8(path.parent_path().filename()) + "/" : std::string{}) +
                                cm::paths::to_utf8(path.filename()));
    return out;
}

std::optional<ClientFiles::Place> ClientFiles::find(std::string_view name) const noexcept
{
    for (std::size_t a = 0; a < m_archives.size(); ++a)
        if (auto const block = m_archives[a].mpq.find(name))
            return m_archives[a].mpq.deleted(*block) ? std::nullopt : std::optional{Place{a, *block}};
    return std::nullopt;
}

cm::expected<Bytes, std::string> ClientFiles::read(std::string_view name) const
{
    auto const place = find(name);
    if (!place)
        return cm::unexpected(std::string{name} + ": not in the client");
    auto const& archive = m_archives[place->archive];
    auto bytes = archive.mpq.read(place->block, name);
    if (!bytes)
        return cm::unexpected(archive.name + ": " + bytes.error());
    return bytes;
}

std::vector<std::string> ClientFiles::names(std::string_view prefix) const
{
    auto const start = lower(prefix);
    std::map<std::string, std::string> found;
    for (auto const& archive : m_archives)
        for (auto& name : archive.mpq.names())
            if (auto key = lower(name); key.starts_with(start) && !found.contains(key) && has(name))
                found.emplace(std::move(key), std::move(name));
    std::vector<std::string> out;
    out.reserve(found.size());
    for (auto& [key, name] : found)
        out.push_back(std::move(name));
    return out;
}

} // namespace cm::extract
