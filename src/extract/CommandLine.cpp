// SPDX-License-Identifier: MIT
#include "extract/CommandLine.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <thread>

namespace cm::extract
{

namespace
{

constexpr unsigned max_threads = 64;

std::string names_of(std::span<const Part> all)
{
    std::string out;
    for (auto const& part : all)
        out += (out.empty() ? "" : ",") + std::string{part.info.name};
    return out;
}

std::string usage(std::span<const Part> all)
{
    return std::format(R"(usage: cm_extract --client <folder> [--client <another>...] [options]

Reads your own World of Warcraft clients (1.12.1, 2.4.3, 3.3.5a: it knows which) and makes the files the server and
its administration page need. Nothing is ever written in a client.

  --client <folder>     where its WoW.exe and its Data are; once for each version of the game
  --out <folder>        where to write (by default data/client, beside this program)
  --only <parts>        only these, separated by commas: {}; the others are left as they are
  --locale <xxXX>       which language, for a client that has several (enUS, frFR...)
  --threads <n>         how many processors to use (by default half of them)
  --help, --version

Started again, it makes only what is missing, or what another client or another cm_extract made. Ctrl-C stops it: the
next run goes on from there.
)", names_of(all));
}

Answer wrong(std::string const& why)
{
    return {.text = std::format("cm_extract: {} (cm_extract --help)\n", why), .is_error = true};
}

} // namespace

Asked parse(std::span<std::string const> arguments, std::span<const Part> all)
{
    if (arguments.empty())
        return Answer{.text = usage(all), .is_error = true};
    ExtractOptions options;
    options.threads = std::clamp(std::thread::hardware_concurrency() / 2, 1U, 16U);
    std::vector<std::string_view> seen;
    for (std::size_t i = 0; i < arguments.size(); ++i)
    {
        std::string_view const word = arguments[i];
        if (word == "--help" || word == "-h")
            return Answer{.text = usage(all)};
        if (word == "--version")
            return Answer{.text = "cm_extract " CM_VERSION "\n"};
        auto const name = word.substr(0, word.find('='));
        if (std::ranges::none_of(std::initializer_list<std::string_view>{"--client", "--out", "--only", "--locale", "--threads"},
                                 [&](std::string_view known) { return known == name; }))
            return wrong(std::format("'{}' is not understood", word));
        if (name != "--client" && std::ranges::find(seen, name) != seen.end())
            return wrong(std::format("{} is given twice", name));
        seen.push_back(name);
        std::string_view value;
        if (name.size() < word.size())
            value = word.substr(name.size() + 1);
        else if (i + 1 < arguments.size())
            value = arguments[++i];
        if (value.empty() || (name.size() == word.size() && value.starts_with("--")))
            return wrong(std::format("{} needs a value", name));

        if (name == "--client")
            options.clients.push_back(cm::paths::from_utf8(value));
        else if (name == "--out")
            options.out = cm::paths::from_utf8(value);
        else if (name == "--locale")
            options.locale = value;
        else if (name == "--threads")
        {
            auto const [end, error] = std::from_chars(value.data(), value.data() + value.size(), options.threads);
            if (error != std::errc{} || end != value.data() + value.size() || options.threads < 1 || options.threads > max_threads)
                return wrong(std::format("--threads: a number from 1 to {}, not '{}'", max_threads, value));
        }
        else
            for (std::size_t at = 0; at <= value.size();)
            {
                auto const end = std::min(value.find(',', at), value.size());
                auto const part = value.substr(at, end - at);
                if (std::ranges::none_of(all, [&](Part const& known) { return known.info.name == part; }))
                    return wrong(std::format("--only: '{}' is not one of {}", part, names_of(all)));
                options.only.emplace_back(part);
                at = end + 1;
            }
    }
    if (options.clients.empty())
        return wrong("--client is needed: the folder of a World of Warcraft client");
    return options;
}

std::string report(std::span<const PartDone> done)
{
    std::string out;
    std::vector<std::string> notes;
    for (auto const& one : done)
    {
        auto const version = link::to_string(one.version);
        out += std::format("{} {}: ", version, one.part);
        if (one.error)
        {
            out += "NOT made: " + *one.error + "\n";
            continue;
        }
        out += std::format("{}, {} file{}, {:.1f} MiB", one.up_to_date ? "up to date" : "done", one.files, one.files == 1 ? "" : "s",
                           static_cast<double>(one.bytes) / (1U << 20));
        if (one.taken_back != 0)
            out += std::format(" ({} made by the run before)", one.taken_back);
        out += ", in " + cm::paths::to_utf8(one.place) + "\n";
        for (auto const& note : one.notes)
            if (auto line = std::format("note, {}: {}\n", version, note); std::ranges::find(notes, line) == notes.end())
                notes.push_back(std::move(line));
    }
    for (auto const& note : notes)
        out += note;
    return out;
}

} // namespace cm::extract
