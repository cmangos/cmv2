// SPDX-License-Identifier: MIT
// A part of what cm_extract makes (database, icons, world maps, terrain, objects), made alone or with the others.
#pragma once

#include "extract/client/ClientFiles.h"

#include <cm/bytes/Expected.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace cm::extract
{

struct PartContext
{
    ClientFiles const& client;
    std::filesystem::path dir;    // of this version of the game, being made: moved to its place once whole
    std::filesystem::path shared; // what is common to the versions (client.db); kept from a run to the next
    unsigned threads = 2;
    std::function<void(std::string const&)> say; // a line of progress
    std::function<bool()> stop;                  // asked before each file; true: stops there
    std::function<void(std::string)> note;       // what lacks or was left aside: kept in the manifest

    // For a part of many files, so that a run cut goes on where it was. Both may be empty, and called from any thread, as
    // those above. Without them, a part cut is made again from its start.
    std::function<void(std::string const& file)> done = {}; // this one is whole in `dir`
    std::function<bool(std::string const& file)> made = {}; // a run before made it, and it is still whole: not to be made again
};

// What a part answers: the files it made, relative to `dir`, with '/'.
using PartResult = cm::expected<std::vector<std::string>, std::string>;

} // namespace cm::extract
