// SPDX-License-Identifier: MIT
// From the directories of the clients to what is made of them (manifest/Manifest.h: where), one part at a time.
//
// A part is made beside, in <out>/<version>/<its place>.new, where progress.txt says each file when it is whole; cut, the
// next run takes them back if the client and the format of the part are the same. Whole, it takes the place of the old one
// by its name: a part is never half made, and the others are not touched. The files of the old one go when its manifest names
// them and they are still as they were made; one changed by hand, or added, stays in <its place>.old, and is said. A
// directory without a manifest is not ours: it is kept whole, as <its place>.old. When nothing is to do, nothing is written.
//
// <its place>.old comes back as <its place>, when that one lacks, only if it is ours and whole (a run cut between the two
// renames); else it is left there, and said.
//
// Never the client: nothing is written when one of these places is a client, holds one or is in one.
#pragma once

#include "extract/Parts.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::extract
{

struct ExtractOptions
{
    std::vector<std::filesystem::path> clients; // their directories (WoW.exe and Data), one of a version; only read
    std::filesystem::path out;
    std::vector<std::string> only; // the names of the parts to make; empty: all
    std::string locale;            // of the clients that have several
    unsigned threads = 2;
    std::function<void(std::string const&)> say; // a line of progress, from any thread but one at a time
    std::function<bool()> stop;                  // asked before each file, from any thread; true: stops there, to be taken up again
};

struct PartDone
{
    link::Expansion version = link::Expansion::classic;
    std::string part;
    std::filesystem::path place;      // where it is
    std::optional<std::string> error; // why it is not made; what was there before is as it was
    bool up_to_date = false;          // whole already, from this client: nothing done
    std::size_t files = 0;            // of its manifest
    std::size_t taken_back = 0;       // of them, made by a run before, cut
    std::uint64_t bytes = 0;          // the size of them all
    std::vector<std::string> notes;   // what lacks or was left aside
};

// An error of its own: nothing was begun. A part that fails does not keep the others from being made.
[[nodiscard]] cm::expected<std::vector<PartDone>, std::string> extract(ExtractOptions const& options, std::span<const Part> all);

} // namespace cm::extract
