// SPDX-License-Identifier: MIT
#include "vault/db/Mirrors.h"

#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"
#include "vault/db/Leases.h"
#include "vault/db/Several.h"

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
using store::Error;

namespace
{

// Those whose version is not the one held, and those that are no more.
template <class Mirror, class Read>
cm::expected<void, Error> changed(std::vector<msg::MirrorVersion> const& held, Read const& read, std::vector<Mirror>& out, std::vector<std::uint32_t>& gone)
{
    std::vector<std::uint32_t> ids;
    ids.reserve(held.size());
    for (auto const& one : held)
        ids.push_back(one.id);
    auto found = read(ids);
    if (!found)
        return cm::unexpected(found.error());
    for (auto const& one : held)
        if (auto const it = found->find(one.id); it == found->end())
            gone.push_back(one.id);
        else if (it->second.version != one.version)
            out.push_back(it->second);
    return {};
}

} // namespace

cm::expected<msg::MirrorLoaded, Error> mirrors_of(store::Database& db, msg::MirrorLoad const& asked)
{
    std::map<std::uint32_t, msg::SocialProfile> profiles;
    auto const read = of_several(db,
        "SELECT i.character_id, p.party_id, p.row_version, g.guild_id, g.row_version FROM character_identity i LEFT JOIN party_member m ON m.character_id = i.character_id "
        "LEFT JOIN party p ON p.party_id = m.party_id LEFT JOIN guild_member s ON s.character_id = i.character_id "
        "LEFT JOIN guild g ON g.guild_id = s.guild_id WHERE i.realm_id = ? AND i.deleted_at IS NULL AND i.character_id IN ",
        "", asked.realm, asked.characters, [&](store::Statement const& row) {
            auto& one = profiles[static_cast<std::uint32_t>(row.int64(0))];
            one.found = true;
            one.group = static_cast<std::uint32_t>(row.optional_int64(1).value_or(0));
            one.group_version = from_db(row.optional_int64(2).value_or(0));
            one.guild = static_cast<std::uint32_t>(row.optional_int64(3).value_or(0));
            one.guild_version = from_db(row.optional_int64(4).value_or(0));
        });
    if (!read)
        return cm::unexpected(read.error());
    msg::MirrorLoaded out;
    out.profiles.reserve(asked.characters.size());
    for (auto const character : asked.characters)
    {
        auto const it = profiles.find(character);
        out.profiles.push_back(it != profiles.end() ? it->second : msg::SocialProfile{});
        out.profiles.back().character = character;
    }
    if (auto const done = changed(asked.groups, [&](std::vector<std::uint32_t> const& ids) { return groups_of(db, asked.realm, ids); }, out.groups, out.gone_groups); !done)
        return cm::unexpected(done.error());
    if (auto const done = changed(asked.guilds, [&](std::vector<std::uint32_t> const& ids) { return guilds_of(db, asked.realm, ids); }, out.guilds, out.gone_guilds); !done)
        return cm::unexpected(done.error());
    return out;
}

} // namespace cm::vault
