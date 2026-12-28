// SPDX-License-Identifier: MIT
#include "extract/Extract.h"

#include <cm/paths/Paths.h>

#include <boost/interprocess/sync/file_lock.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <utility>

namespace cm::extract
{

namespace fs = std::filesystem;
using cm::paths::from_utf8;
using cm::paths::to_utf8;

namespace
{

// On Windows an antivirus or an indexer may hold for a moment what was just written.
#ifdef _WIN32
constexpr int rename_tries = 20;
#else
constexpr int rename_tries = 1;
#endif

constexpr std::string_view manifest_name = "manifest.txt";
constexpr std::string_view progress_name = "progress.txt";

class Sha256
{
public:
    Sha256() { EVP_DigestInit_ex(m_context.get(), EVP_sha256(), nullptr); }

    void add(std::span<const std::uint8_t> bytes) { EVP_DigestUpdate(m_context.get(), bytes.data(), bytes.size()); }
    void add_line(std::string_view text)
    {
        EVP_DigestUpdate(m_context.get(), text.data(), text.size());
        EVP_DigestUpdate(m_context.get(), "\n", 1);
    }
    [[nodiscard]] std::string hex()
    {
        std::array<std::uint8_t, 32> digest{};
        EVP_DigestFinal_ex(m_context.get(), digest.data(), nullptr);
        std::string out;
        for (auto const byte : digest)
            out += std::format("{:02x}", byte);
        return out;
    }

private:
    struct Free
    {
        void operator()(EVP_MD_CTX* context) const noexcept { EVP_MD_CTX_free(context); }
    };
    std::unique_ptr<EVP_MD_CTX, Free> m_context{EVP_MD_CTX_new()};
};

// The path of a file in a directory, as the manifests have it.
std::string name_in(fs::path const& dir, fs::path const& file)
{
    auto const text = file.lexically_relative(dir).generic_u8string();
    return {text.begin(), text.end()};
}

bool is_link(fs::path const& path)
{
    std::error_code error;
    auto const type = fs::symlink_status(path, error).type();
#ifdef _WIN32
    if (type == fs::file_type::junction)
        return true;
#endif
    return type == fs::file_type::symlink;
}

bool something_at(fs::path const& path)
{
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}

// None: it cannot be read, or is not a file.
std::optional<FileMark> mark_of(fs::path const& path)
{
    std::error_code error;
    if (!fs::is_regular_file(path, error))
        return std::nullopt;
    std::ifstream in{path, std::ios::binary};
    if (!in)
        return std::nullopt;
    Sha256 hash;
    FileMark out;
    std::vector<std::uint8_t> piece(256U << 10);
    while (in)
    {
        in.read(reinterpret_cast<char*>(piece.data()), static_cast<std::streamsize>(piece.size()));
        auto const size = static_cast<std::size_t>(in.gcount());
        hash.add(std::span{piece}.first(size));
        out.size += size;
    }
    if (!in.eof())
        return std::nullopt;
    out.hash = hash.hex();
    return out;
}

bool still(fs::path const& path, FileMark const& file)
{
    std::error_code error;
    if (auto const size = fs::file_size(path, error); error || size != file.size)
        return false;
    auto const now = mark_of(path);
    return now && now->hash == file.hash;
}

void move_to(fs::path const& from, fs::path const& to, std::error_code& error)
{
    fs::rename(from, to, error);
    for (int tries = 1; error && tries < rename_tries; ++tries)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        fs::rename(from, to, error);
    }
}

// Whole under its name, or not at all.
cm::expected<void, std::string> write_whole(fs::path const& path, std::string_view text)
{
    auto const part = fs::path{path}.concat(".part");
    {
        std::ofstream out{part, std::ios::binary | std::ios::trunc};
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out)
            return cm::unexpected(to_utf8(part) + ": cannot write it (is the disk full?)");
    }
    std::error_code error;
    move_to(part, path, error);
    if (error)
        return cm::unexpected(to_utf8(path) + ": " + error.message());
    return {};
}

// What the client is, for a part: its version, its archives' own tables, and what the part makes of them.
std::string print_of(ClientFiles const& client, PartInfo const& part)
{
    Sha256 hash;
    hash.add_line(std::format("{} {} {} {} {}", part.name, part.format, link::to_string(client.expansion()), client.build(),
                              client.locale()));
    for (auto const& archive : client.archives())
    {
        hash.add_line(std::format("{} {} {}", archive.name, archive.mpq.size(), archive.mpq.tables().size()));
        hash.add(archive.mpq.tables());
    }
    return hash.hex();
}

// What a system puts by itself in the directories one looks at: nobody's.
bool of_the_system(fs::path const& path)
{
    auto const name = lower(to_utf8(path.filename()));
    return name == ".ds_store" || name == "thumbs.db" || name == "desktop.ini";
}

// An old directory of a part: the files its manifest names that are still as they were made, then the directories left empty.
// False: something is left (`changed`: the files changed since).
bool remove_ours(fs::path const& dir, std::vector<std::string>* changed = nullptr)
{
    if (is_link(dir)) // what it leads to is not ours to remove
        return false;
    auto const manifest = read_manifest(dir / manifest_name);
    if (!manifest)
        return !something_at(dir);
    std::error_code error;
    std::map<fs::path, bool> inside; // the directories of the files: ours, not reached by a link
    auto const ours = [&](auto const& self, fs::path const& at) -> bool {
        if (at == dir)
            return true;
        if (auto const known = inside.find(at); known != inside.end())
            return known->second;
        return inside[at] = !is_link(at) && self(self, at.parent_path());
    };
    for (auto const& [name, file] : manifest->files)
    {
        // Its names begin with the directory's first name, which may be another by now ("icons.old").
        auto const path = dir / from_utf8(std::string_view{name}.substr(name.find('/') + 1));
        if (!ours(ours, path.parent_path()))
            continue;
        if (still(path, file))
            fs::remove(path, error);
        else if (changed != nullptr && something_at(path))
            changed->push_back(name);
    }
    for (auto it = inside.rbegin(); it != inside.rend(); ++it) // the deeper ones first
        if (it->second)
            fs::remove(it->first, error); // only when empty
    // The manifest last: without it, the rest would be taken for a directory made by hand.
    std::vector<fs::path> of_system;
    for (fs::directory_iterator at{dir, error}, end; !error && at != end; at.increment(error))
        if (of_the_system(at->path()))
            of_system.push_back(at->path());
        else if (at->path().filename() != fs::path{manifest_name})
            return false;
    if (error)
        return false;
    for (auto const& path : of_system)
        fs::remove(path, error);
    fs::remove(dir / manifest_name, error);
    return fs::remove(dir, error);
}

// `path` is `of`, or is in it, links followed. By what is on the disk, not by the names (their case, a mount).
bool within(fs::path const& path, fs::path const& of)
{
    std::error_code error;
    auto at = fs::weakly_canonical(path, error);
    if (error)
        at = path.lexically_normal();
    for (;; at = at.parent_path())
    {
        if (at == of || fs::equivalent(at, of, error))
            return true;
        if (!at.has_relative_path())
            return false;
    }
}

// Why a directory may not be written in, or put aside, whatever is in it: it is not one, or it is a client.
cm::expected<void, std::string> not_a_client(fs::path const& dir)
{
    std::error_code error;
    if (!something_at(dir))
        return {};
    auto const fail = [&](std::string const& what) {
        return cm::unexpected(to_utf8(dir) + " is there and is not cm_extract's (" + what +
                              "): move it away, or choose another --out");
    };
    if (!fs::is_directory(dir, error))
        return fail("not a directory");
    fs::directory_iterator it{dir, error};
    for (fs::directory_iterator const end; !error && it != end; it.increment(error))
        if (auto const name = to_utf8(it->path().filename()); lower(name) == "wow.exe" || lower(name) == "data")
            return fail("it has " + name);
    return error ? fail(error.message()) : cm::expected<void, std::string>{};
}

// Whole, and ours: what a run cut between its two renames left aside. Not what a run keeps there for the user (the files
// changed by hand alone, still with their manifest), nor another's.
bool whole_and_ours(fs::path const& dir)
{
    std::error_code error;
    if (is_link(dir) || !not_a_client(dir))
        return false;
    auto const manifest = read_manifest(dir / manifest_name);
    return manifest && manifest->whole && !manifest->files.empty() && std::ranges::all_of(manifest->files, [&](auto const& file) {
        return fs::is_regular_file(dir / from_utf8(std::string_view{file.first}.substr(file.first.find('/') + 1)), error);
    });
}

// One part of one client.
class Making
{
public:
    // `dir`: of the version, links followed. `clients`: the places of them all.
    Making(ExtractOptions const& options, Part const& part, ClientFiles const& client, fs::path const& out, fs::path dir,
           std::span<const fs::path> clients)
        : m_options{options}, m_part{part}, m_info{part.info}, m_client{client}, m_clients{clients}, m_out{out},
          m_dir{std::move(dir)}, m_place{m_info.shared ? out / m_info.place : m_dir / m_info.place},
          m_stage{m_dir / (std::string{m_info.shared ? m_info.name : m_info.place} + ".new")},
          m_old{fs::path{m_place}.concat(".old")}, m_print{print_of(client, part.info)}
    {
        m_done.version = client.expansion();
        m_done.part = m_info.name;
        m_done.place = m_place;
    }

    // Nothing of ours is ever put on a client, over it or in it. Only looks.
    [[nodiscard]] cm::expected<void, std::string> places_are_free() const
    {
        for (auto const& place : {m_dir, m_place, m_stage, m_old})
            if (auto const clear = clear_of_clients(place); !clear)
                return clear;
        if (auto const free = not_a_client(m_dir); !free)
            return free;
        return m_info.shared ? cm::expected<void, std::string>{} : not_a_client(m_place);
    }

    PartDone run()
    try
    {
        if (auto const made = m_info.shared ? make_shared_file() : make_directory(); !made)
            m_done.error = m_stopped ? "stopped; what is made is kept, the next run goes on" : made.error();
        return m_done;
    }
    catch (std::exception const& e)
    {
        m_done.error = e.what();
        return m_done;
    }

private:
    [[nodiscard]] cm::expected<void, std::string> clear_of_clients(fs::path const& path) const
    {
        for (auto const& place : m_clients)
            if (within(path, place) || within(place, path))
                return cm::unexpected(to_utf8(path) + ": the client is there (" + to_utf8(place) +
                                      "), where nothing is written: choose another --out");
        return {};
    }

    cm::expected<void, std::string> make_directory()
    {
        if (auto const free = places_are_free(); !free)
            return free;
        // Cut between the two renames of a run before: the old directory comes back, until the new one is ready.
        std::error_code error;
        if (!something_at(m_place) && something_at(m_old))
        {
            if (whole_and_ours(m_old))
                move_to(m_old, m_place, error);
            else
                say(to_utf8(m_old) + " is not a whole directory of cm_extract's: it is left as it is");
        }
        if (up_to_date())
            return {};
        if (auto const opened = open_stage(); !opened)
            return opened;
        auto const names = make();
        if (!names)
            return cm::unexpected(names.error());
        if (auto const listed = list(*names); !listed)
            return listed;
        m_progress.close();
        if (auto const written = write_whole(m_stage / m_info.place / manifest_name, to_text(manifest())); !written)
            return written;
        return take_place();
    }

    // Its file is not made beside: it holds the other versions. While it is written, no manifest says it is whole.
    cm::expected<void, std::string> make_shared_file()
    {
        if (auto const free = places_are_free(); !free)
            return free;
        std::error_code error;
        auto const own = manifest_path(m_out, m_client.expansion(), m_info);
        bool const there = fs::is_regular_file(m_place, error);
        if (something_at(m_place) && !there)
            return cm::unexpected(to_utf8(m_place) + " is there and is not cm_extract's (not a file): move it away");
        if (auto const before = read_manifest(own); there && before && before->whole && before->client == m_print)
        {
            m_done.up_to_date = true;
            m_done.notes = before->notes;
            m_done.bytes = fs::file_size(m_place, error);
            m_done.files = 1;
            return {};
        }
        // The file is gone: what the other versions had in it too.
        for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
            if (!there || version == m_client.expansion())
                if (auto const path = manifest_path(m_out, version, m_info); something_at(path) && !fs::remove(path, error))
                    return cm::unexpected(to_utf8(path) + ": cannot remove it: " + error.message());
        if (auto const opened = open_stage(); !opened)
            return opened;
        if (auto const names = make(); !names)
            return cm::unexpected(names.error());
        m_progress.close();
        if (!fs::is_regular_file(m_place, error))
            return cm::unexpected(to_utf8(m_place) + ": the part did not make it");
        if (auto const written = write_whole(own, to_text(manifest())); !written)
            return written;
        m_done.bytes = fs::file_size(m_place, error);
        m_done.files = 1;
        fs::remove_all(m_stage, error);
        return {};
    }

    void say(std::string const& line)
    {
        std::scoped_lock const lock{m_mutex};
        if (m_options.say)
            m_options.say(line);
    }

    void note(std::string text)
    {
        for (auto& c : text) // a line of the manifest
            if (static_cast<unsigned char>(c) < 0x20)
                c = '?';
        std::scoped_lock const lock{m_mutex};
        if (std::ranges::find(m_done.notes, text) == m_done.notes.end())
            m_done.notes.push_back(std::move(text));
    }

    void count(std::map<std::string, FileMark> const& files)
    {
        m_done.files = files.size();
        m_done.bytes = 0;
        for (auto const& [name, file] : files)
            m_done.bytes += file.size;
    }

    bool up_to_date()
    {
        auto const manifest = read_manifest(m_place / manifest_name);
        if (!manifest || !manifest->whole || manifest->client != m_print)
            return false;
        for (auto const& [name, file] : manifest->files)
            if (!still(m_dir / from_utf8(name), file))
            {
                say(to_utf8(m_dir / from_utf8(name)) + " is missing or changed: the " + m_done.part + " are made again");
                return false;
            }
        // What a run put aside, which one cut just after could not say.
        auto old = m_old;
        for (int n = 2; something_at(old); ++n)
        {
            say(to_utf8(old) + " is there: put aside by a run before, with the files changed by hand if any");
            old = fs::path{m_old}.concat(std::to_string(n));
        }
        // A run cut at its very end: its directory took its place, its list is still there.
        if (std::error_code error; !is_link(m_stage) && !something_at(m_stage / m_info.place) && read_progress(m_stage / progress_name))
            fs::remove_all(m_stage, error);
        m_done.up_to_date = true;
        m_done.notes = manifest->notes;
        count(manifest->files);
        return true;
    }

    // The directory being made: a run's before when it is of this client, else a new one.
    cm::expected<void, std::string> open_stage()
    {
        // Never written where a link leads.
        std::error_code error;
        auto const link = [](fs::path const& path) {
            return cm::unexpected(to_utf8(path) + " is a link, not cm_extract's: move it away");
        };
        if (is_link(m_stage))
            return link(m_stage);
        if (fs::is_directory(m_stage, error))
            for (fs::recursive_directory_iterator it{m_stage, error}, end; !error && it != end; it.increment(error))
                if (is_link(it->path()))
                    return link(it->path());

        auto const progress = m_stage / progress_name;
        auto const before = read_progress(progress);
        if (before && before->client == m_print)
        {
            for (auto const& [name, file] : before->files)
                if (still(m_stage / from_utf8(name), file))
                    m_files.emplace(name, file);
            for (auto const& [name, file] : m_files)
                m_before.insert(name);
            sweep();
        }
        else if (something_at(m_stage))
        {
            // Only one of ours, which its first line says (or empty: cut before it).
            if (!before && !(fs::is_directory(m_stage, error) && fs::is_empty(m_stage, error)))
                return cm::unexpected(to_utf8(m_stage) + " is not cm_extract's: move it away");
            fs::remove_all(m_stage, error);
        }
        if (fs::create_directories(m_stage, error); error)
            return cm::unexpected(to_utf8(m_stage) + ": " + error.message());
        // Written again, without what is no longer good; then a line at each file.
        auto text = progress_head(m_print);
        for (auto const& [name, file] : m_files)
            text += file_line(name, file);
        if (auto written = write_whole(progress, text); !written)
            return written;
        m_progress.open(progress, std::ios::binary | std::ios::app);
        if (!m_progress)
            return cm::unexpected(to_utf8(progress) + ": cannot write it");
        return {};
    }

    // Nothing in the directory being made but the files known whole, and its list.
    void sweep() const
    {
        std::error_code error;
        std::vector<fs::path> dirs;
        std::vector<fs::path> others;
        for (fs::recursive_directory_iterator it{m_stage, error}, end; !error && it != end; it.increment(error))
            if (it->is_directory(error))
                dirs.push_back(it->path());
            else if (auto const name = name_in(m_stage, it->path()); name != progress_name && !m_files.contains(name))
                others.push_back(it->path());
        for (auto const& path : others)
            fs::remove(path, error);
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) // the deeper ones first
            fs::remove(*it, error);                            // only when empty
    }

    PartResult make()
    {
        for (auto const& name : m_client.ignored())
            note(name + " is not of this version's client: not read");
        return m_part.make({
            .client = m_client,
            .dir = m_stage,
            .shared = m_out,
            .threads = std::max(1U, m_options.threads),
            .say = [this](std::string const& line) { say(std::format("{} {}: {}", link::to_string(m_done.version), m_done.part, line)); },
            .stop = [this] {
                if (!m_stopped && m_options.stop && m_options.stop())
                    m_stopped = true;
                return m_stopped.load();
            },
            .note = [this](std::string text) { note(std::move(text)); },
            .done = [this](std::string const& name) { done(name); },
            .made = [this](std::string const& name) { return m_before.contains(name); },
        });
    }

    void done(std::string const& name)
    {
        auto const mark = good_name(name) ? mark_of(m_stage / from_utf8(name)) : std::nullopt;
        if (!mark)
            return; // list() says it
        std::scoped_lock const lock{m_mutex};
        m_progress << file_line(name, *mark) << std::flush;
        m_files.insert_or_assign(name, *mark);
    }

    // The files are those the part answers, and no other.
    cm::expected<void, std::string> list(std::vector<std::string> const& names)
    {
        std::map<std::string, FileMark> files;
        for (auto const& name : names)
        {
            if (!good_name(name) || !name.starts_with(std::string{m_info.place} + "/") ||
                name == std::string{m_info.place} + "/" + std::string{manifest_name})
                return cm::unexpected("not a name for a file of the " + m_done.part + ": " + name);
            auto const known = m_files.find(name);
            auto const mark = known != m_files.end() ? std::optional{known->second} : mark_of(m_stage / from_utf8(name));
            if (!mark)
                return cm::unexpected(to_utf8(m_stage / from_utf8(name)) + ": it was to be made, and is not there");
            if (files.emplace(name, *mark).second && m_before.contains(name))
                ++m_done.taken_back;
        }
        m_files = std::move(files);
        sweep();
        std::error_code error;
        if (fs::create_directories(m_stage / m_info.place, error); error)
            return cm::unexpected(to_utf8(m_stage / m_info.place) + ": " + error.message());
        count(m_files);
        return {};
    }

    [[nodiscard]] Manifest manifest() const
    {
        Manifest out;
        out.part = m_info.name;
        out.format = m_info.format;
        out.version = link::to_string(m_client.expansion());
        out.build = m_client.build();
        out.locale = m_client.locale();
        out.client = m_print;
        for (auto const& archive : m_client.archives())
            out.archives.push_back(std::format("{} {}", archive.mpq.size(), archive.name));
        out.notes = m_done.notes;
        if (!m_info.shared)
            out.files = m_files;
        return out;
    }

    cm::expected<void, std::string> take_place()
    {
        if (auto const free = places_are_free(); !free) // still
            return free;
        std::error_code error;
        auto const made = m_stage / m_info.place;
        auto const failed = [&] { return cm::unexpected(to_utf8(made) + ": cannot take its place: " + error.message()); };
        if (!something_at(m_place))
        {
            if (move_to(made, m_place, error); error)
                return failed();
        }
        else
        {
            // An old one left by a run before: of ours, it goes; else it keeps its name, and this one takes another.
            auto old = m_old;
            for (int n = 2; !remove_ours(old); ++n)
            {
                old = fs::path{m_old}.concat(std::to_string(n));
                if (auto const clear = clear_of_clients(old); !clear)
                    return clear;
            }
            if (move_to(m_place, old, error); error)
                return cm::unexpected(to_utf8(m_place) + ": cannot be put aside: " + error.message());
            if (move_to(made, m_place, error); error)
            {
                std::error_code back;
                move_to(old, m_place, back);
                return failed();
            }
            std::vector<std::string> changed;
            bool const gone = remove_ours(old, &changed);
            for (auto const& name : changed)
                m_done.notes.push_back(name + " had been changed since it was made: the changed one is kept in " + to_utf8(old));
            if (!gone)
                m_done.notes.push_back("the directory that was there is kept, for what is not cm_extract's in it: " + to_utf8(old));
        }
        fs::remove_all(m_stage, error);
        return {};
    }

    ExtractOptions const& m_options;
    Part const& m_part;
    PartInfo const& m_info;
    ClientFiles const& m_client;
    std::span<const fs::path> m_clients;
    fs::path m_out;
    fs::path m_dir;
    fs::path m_place;
    fs::path m_stage;
    fs::path m_old;
    std::string m_print;
    std::mutex m_mutex; // what the threads of a part call
    std::ofstream m_progress;
    std::map<std::string, FileMark> m_files; // whole, in the directory being made
    std::set<std::string> m_before;          // of them, made by a run before
    std::atomic<bool> m_stopped{false};
    PartDone m_done;
};

// The parts take what the archives list: one whose list cannot be read would lack files without a word.
cm::expected<void, std::string> lists_are_whole(ClientFiles const& client)
{
    constexpr std::string_view list = "(listfile)";
    for (auto const& archive : client.archives())
        if (auto const block = archive.mpq.find(list); block && !archive.mpq.deleted(*block))
            if (auto const read = archive.mpq.read(*block, list); !read)
                return cm::unexpected(archive.name + ": " + read.error());
    return {};
}

std::string names_of(std::span<const Part> all)
{
    std::string out;
    for (auto const& part : all)
        out += (out.empty() ? "" : ", ") + std::string{part.info.name};
    return out;
}

} // namespace

cm::expected<std::vector<PartDone>, std::string> extract(ExtractOptions const& options, std::span<const Part> all)
try
{
    for (auto const& name : options.only)
        if (std::ranges::none_of(all, [&](Part const& part) { return part.info.name == name; }))
            return cm::unexpected("no part " + name + " (there are: " + names_of(all) + ")");
    auto const wanted = [&](Part const& part) {
        return options.only.empty() || std::ranges::find(options.only, part.info.name) != options.only.end();
    };

    // All of them first: a client that cannot be read is said before hours of work.
    std::map<link::Expansion, ClientFiles> clients;
    std::vector<fs::path> places;
    for (auto const& dir : options.clients)
    {
        auto client = ClientFiles::open(dir, options.locale);
        if (!client)
            return cm::unexpected(client.error());
        if (auto const whole = lists_are_whole(*client); !whole)
            return cm::unexpected(to_utf8(dir) + ": " + whole.error());
        places.insert(places.end(), client->places().begin(), client->places().end());
        auto const version = client->expansion();
        if (!clients.emplace(version, std::move(*client)).second)
            return cm::unexpected(to_utf8(dir) + ": a second client of the same version, " + std::string{link::to_string(version)});
    }
    if (clients.empty())
        return cm::unexpected(std::string{"no client given"});

    std::error_code error;
    auto const fail = [&](fs::path const& path) { return cm::unexpected(to_utf8(path) + ": " + error.message()); };
    // Absolute first: weakly_canonical leaves a relative path relative when its first directory is not there, and it
    // would then be found in no other.
    auto const asked = fs::absolute(options.out, error);
    if (error)
        return fail(options.out);
    auto const out = fs::weakly_canonical(asked, error);
    if (error)
        return fail(options.out);
    // All refused before anything is written, the lock included.
    for (auto const& place : places)
        if (within(out, place))
            return cm::unexpected(to_utf8(out) + ": in the client's directory, where nothing is written");
    std::vector<std::unique_ptr<Making>> work;
    for (auto const& [version, client] : clients)
    {
        // It may be a link to another place: what is made goes there.
        auto const dir = fs::weakly_canonical(out / link::to_string(version), error);
        if (error)
            return fail(out);
        for (auto const& part : all)
            if (wanted(part))
            {
                work.push_back(std::make_unique<Making>(options, part, client, out, dir, places));
                if (auto const free = work.back()->places_are_free(); !free)
                    return cm::unexpected(free.error());
            }
    }
    if (fs::create_directories(out, error); error)
        return fail(out);

    // One at a time in a directory.
    auto const lock_path = out / ".cm_extract.lock";
    if (std::ofstream const file{lock_path, std::ios::app}; !file)
        return cm::unexpected(to_utf8(lock_path) + ": cannot write it");
    boost::interprocess::file_lock lock{lock_path.c_str()};
    if (!lock.try_lock())
        return cm::unexpected(to_utf8(out) + ": another cm_extract is at work there");
    std::vector<PartDone> done;
    for (auto const& one : work)
    {
        done.push_back(one->run());
        if (options.stop && options.stop())
            break;
    }
    lock.unlock();
    return done;
}
catch (std::exception const& e)
{
    return cm::unexpected(to_utf8(options.out) + ": " + e.what());
}

} // namespace cm::extract
