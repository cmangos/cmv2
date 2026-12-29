// SPDX-License-Identifier: MIT
// The names of the zones of a version, as its clients have them: a word of a /who may be a part of one, and the social service, which
// asks the word of its players, knows the zones by their numbers only.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::relay
{

class ZoneNames
{
public:
    using Language = std::map<std::uint32_t, std::string>;

    // The languages in the order of gamedata::GameChannels: a client is known to speak one by the name it gives to a channel. Slow.
    [[nodiscard]] static cm::expected<ZoneNames, std::string> read(std::filesystem::path const& client_data, link::Expansion version);
    explicit ZoneNames(std::vector<Language> languages);

    // Those whose name has this in it, whatever the case, in that language; not known: in any.
    [[nodiscard]] std::vector<std::uint32_t> with(std::string_view part, std::optional<std::size_t> language) const;

private:
    std::vector<Language> m_languages; // in lower case
};

// By version; nothing: its data are not there.
using AllZoneNames = std::array<std::optional<ZoneNames>, link::expansion_count>;

} // namespace cm::relay
