// SPDX-License-Identifier: MIT
// What the page shows of the game: the spells, the items, the looks of the creatures, the zones, the factions, the talents, as the
// client has them. All of it comes from what cm_extract made of the user's own client (client.db, the icons, the painted maps):
// read here, never written, and cm_extract is never run from here. Without it, the answer says what lacks and what to type.
//
//     GameData data{"data/client"};
//     data.ask({{"what", "list"}, {"version", "wotlk"}, {"kind", "spells"}, {"text", "fire"}});
//
// Questions, each with "version" ("classic", "tbc", "wotlk"; not for "state") and "language" ("fr": its texts, if they are there):
//   state                                       what is there for each version, or why not
//   list     kind, text, only, offset           {"total":1525,"rows":[{"id":133,"name":"Fireball","icon":"spell_fire_flamebolt",...}]}
//   one      kind, id                           everything about it
//   talents  class (0: the first one)           {"classes":[...],"trees":[...]}
// kind: spells, items, creatures, zones, factions. A picture is named as cm_extract names it, without its folder nor ".png".
//
// What the client does not know (the name of an item, the life of a creature) is not there: it will come from the world database.
//
// It reads files, and opens the database for each question: never on the thread of a service. Not thread safe: one thread at a time.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <boost/json/object.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace cm::web
{

class GameData
{
public:
    static constexpr std::size_t rows_at_once = 60;
    static constexpr std::size_t max_picture = std::size_t{4} << 20U;

    struct Refused
    {
        std::string code; // "bad_request", "not_found", "no_data" (the files of cm_extract)
        std::string message;
    };

    explicit GameData(std::filesystem::path root) : m_root(std::move(root)) {}

    [[nodiscard]] cm::expected<boost::json::object, Refused> ask(boost::json::object const& question) const;
    // "wotlk/icons/spell_fire_flamebolt.png", "wotlk/worldmap/004.png": a PNG file, whole.
    [[nodiscard]] cm::expected<std::string, Refused> picture(std::string_view name) const;

private:
    [[nodiscard]] boost::json::object state() const;

    std::filesystem::path m_root;
};

} // namespace cm::web
