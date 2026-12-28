// SPDX-License-Identifier: MIT
#include "login/protocol/RealmList.h"
#include "login/protocol/Builds.h"
#include "login/protocol/ClientData.h"
#include "login/protocol/Protocol.h"

#include <cm/bytes/Writer.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>

namespace cm::login
{

namespace
{

constexpr std::uint16_t classic_footer = 0x0002;
constexpr std::uint16_t modern_footer = 0x0010;
constexpr std::size_t max_classic_realms = std::numeric_limits<std::uint8_t>::max();
constexpr std::size_t max_modern_realms = std::numeric_limits<std::uint16_t>::max();
constexpr std::size_t max_body = std::numeric_limits<std::uint16_t>::max();

// The version shown with specify_build: the viewer's build when the realm serves it, else the realm's first build.
std::optional<BuildInfo> shown_version(RealmEntry const& realm, bool serves_viewer, std::uint16_t viewer_build)
{
    if (serves_viewer)
        return find_accepted_build(viewer_build);
    if (realm.builds.empty())
        return std::nullopt;
    return find_accepted_build(realm.builds.front());
}

// The realm is online and serves the viewer's build.
bool door_open(RealmEntry const& realm, std::uint16_t build)
{
    return realm.online && std::ranges::find(realm.builds, build) != realm.builds.end();
}

// One realm, without a problem.
std::vector<std::uint8_t> encode_entry(RealmSource const& source, RealmEntry const& realm, RealmListViewer const& viewer)
{
    auto const family = family_of(viewer.build);
    bool const locked = realm.allowed_security > viewer.gm_level || (realm.state == RealmState::locked && viewer.gm_level == 0);
    bool const serves_viewer = std::ranges::find(realm.builds, viewer.build) != realm.builds.end();
    auto const version = shown_version(realm, serves_viewer, viewer.build);

    std::uint8_t flags = realm.flags;
    if (!door_open(realm, viewer.build))
        flags |= realm_flag::offline;
    if (!version)
        flags = static_cast<std::uint8_t>(flags & ~realm_flag::specify_build);
    auto const characters = source.character_count(viewer.account_id, realm.id);
    auto const category = realm_category(viewer.build, realm.timezone);

    auto name = realm.name;
    bytes::Writer w{64};
    if (family == ClientFamily::classic)
    {
        // 1.12 has no lock and no version field: a locked realm shows offline, the version goes in the name.
        if (locked)
            flags |= realm_flag::offline;
        if ((flags & realm_flag::specify_build) != 0 && version)
        {
            flags = static_cast<std::uint8_t>(flags & ~realm_flag::specify_build);
            auto const text = " (" + std::to_string(version->major) + "," + std::to_string(version->minor) + "," +
                std::to_string(version->bugfix) + ")";
            if (name.size() + text.size() <= max_realm_name)
                name += text;
        }
        w.u32(realm.icon);
        w.u8(flags);
        w.cstring(name);
        w.cstring(realm.address);
        w.f32(realm.population);
        w.u8(characters);
        w.u8(category);
        w.u8(0);
    }
    else
    {
        w.u8(realm.icon);
        w.u8(locked ? 1 : 0);
        w.u8(flags);
        w.cstring(name);
        w.cstring(realm.address);
        w.f32(realm.population);
        w.u8(characters);
        w.u8(category);
        w.u8(static_cast<std::uint8_t>(realm.id));
        if ((flags & realm_flag::specify_build) != 0 && version)
        {
            w.u8(version->major);
            w.u8(version->minor);
            w.u8(version->bugfix);
            w.u16(version->build);
        }
    }
    return std::move(w).take();
}

} // namespace

std::optional<RealmProblem> realm_problem(RealmEntry const& realm) noexcept
{
    if (realm.name.size() > max_realm_name)
        return RealmProblem::name_too_long;
    if (realm.address.size() > max_realm_address)
        return RealmProblem::address_too_long;
    if (realm.name.find('\0') != std::string::npos || realm.address.find('\0') != std::string::npos)
        return RealmProblem::nul_character;
    return std::nullopt;
}

void show_load(RealmEntry& realm) noexcept
{
    auto const most = realm.max_players == 0 ? usual_players : realm.max_players;
    realm.population = std::min(2.0F * static_cast<float>(realm.players) / static_cast<float>(most), 2.0F);
    realm.flags = static_cast<std::uint8_t>(realm.flags & ~(realm_flag::recommended | realm_flag::new_realm | realm_flag::full));
    if (realm.state == RealmState::full || (realm.max_players != 0 && realm.players >= realm.max_players))
        realm.flags |= realm_flag::full;
    else if (realm.state == RealmState::recommended)
        realm.flags |= realm_flag::recommended;
    else if (realm.state == RealmState::new_realm)
        realm.flags |= realm_flag::new_realm;
}

std::vector<std::uint8_t> encode_realm_list(
    RealmSource const& source, RealmListViewer const& viewer, RealmListOptions const& options)
{
    auto const family = family_of(viewer.build);
    auto const max_realms = family == ClientFamily::classic ? max_classic_realms : max_modern_realms;
    // u32 0, the count, the footer.
    std::size_t const fixed_size = 4 + (family == ClientFamily::classic ? 1 : 2) + 2;

    std::vector<std::uint8_t> entries;
    std::size_t count = 0;
    for (auto const& realm : source.realms())
    {
        if (viewer.gm_level == 0 && realm.allowed_security > 0)
            continue; // hidden from players
        if (options.hide_offline && !door_open(realm, viewer.build))
            continue;
        if (realm_problem(realm))
            continue;
        if (count == max_realms)
            break;
        auto const entry = encode_entry(source, realm, viewer);
        if (fixed_size + entries.size() + entry.size() > max_body)
            continue;
        entries.insert(entries.end(), entry.begin(), entry.end());
        ++count;
    }

    bytes::Writer w{3 + fixed_size + entries.size()};
    w.u8(static_cast<std::uint8_t>(Command::realm_list));
    w.u16(static_cast<std::uint16_t>(fixed_size + entries.size()));
    w.u32(0);
    if (family == ClientFamily::classic)
        w.u8(static_cast<std::uint8_t>(count));
    else
        w.u16(static_cast<std::uint16_t>(count));
    w.bytes(entries);
    w.u16(family == ClientFamily::classic ? classic_footer : modern_footer);
    return std::move(w).take();
}

} // namespace cm::login
