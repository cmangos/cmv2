// SPDX-License-Identifier: MIT
#include "vault/db/Screen.h"

#include "vault/db/Several.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <utility>

namespace cm::vault
{

namespace
{

namespace msg = link::msg;
using Why = Refusal::Why;

Looks looks_of(msg::CharacterCreate const& asked)
{
    auto const& a = asked.appearance;
    return {asked.race, asked.class_id, asked.gender, a.skin, a.face, a.hair_style, a.hair_colour, a.facial_hair};
}

msg::CharacterSummary summary_of(Character const& one)
{
    msg::CharacterSummary out;
    out.identity.guid = static_cast<std::uint32_t>(one.id);
    out.identity.realm = static_cast<std::uint8_t>(one.realm);
    out.identity.account = static_cast<std::uint32_t>(one.account);
    out.identity.name = one.name;
    out.identity.race = one.looks.race;
    out.identity.class_id = one.looks.class_id;
    out.identity.gender = one.looks.gender;
    out.identity.appearance = {one.looks.skin, one.looks.face, one.looks.hair_style, one.looks.hair_color, one.looks.facial_style};
    out.level = static_cast<std::uint8_t>(std::clamp<std::int64_t>(one.level, 1, 255));
    out.position.map = static_cast<std::uint32_t>(one.place.at.map);
    out.position.zone = static_cast<std::uint32_t>(one.place.zone);
    out.position.x = static_cast<float>(one.place.at.x);
    out.position.y = static_cast<float>(one.place.at.y);
    out.position.z = static_cast<float>(one.place.at.z);
    out.position.orientation = static_cast<float>(one.place.at.orientation);
    if (one.played == 0)
        out.at_login |= msg::at_login::initialise;
    if (one.must_rename)
        out.at_login |= msg::at_login::rename;
    return out;
}

// Why one of another account, or of another realm, is not theirs to change; ok otherwise.
template <class Result>
Result whose(cm::expected<Character, Refusal> const& found, std::uint32_t account)
{
    if (!found)
        return Result::not_found;
    return found->account == account ? Result::ok : Result::not_yours;
}

} // namespace

cm::expected<std::vector<msg::CharacterSummary>, store::Error> screen_of(store::Database& db, std::int64_t realm, std::int64_t account)
{
    auto const all = characters_of(db, realm, account);
    if (!all)
        return cm::unexpected(all.error());
    std::vector<msg::CharacterSummary> out;
    std::vector<std::uint32_t> shown;
    for (auto const& one : *all)
        if (out.size() < msg::max_screen_characters)
        {
            out.push_back(summary_of(one));
            shown.push_back(out.back().identity.guid);
        }
    auto const of = [&](store::Statement const& row) -> msg::CharacterSummary& {
        return *std::ranges::find(out, static_cast<std::uint32_t>(row.int64(0)), [](auto const& one) { return one.identity.guid; });
    };
    auto const hidden = of_several(db,
        "SELECT i.character_id, s.helm_hidden, s.cloak_hidden FROM character_identity i JOIN character_sheet s ON s.character_id = i.character_id "
        "WHERE i.realm_id = ? AND i.character_id IN ",
        "", realm, shown, [&](store::Statement const& row) {
            of(row).display_flags = (row.int64(1) != 0 ? msg::display::hide_helm : 0U) | (row.int64(2) != 0 ? msg::display::hide_cloak : 0U);
        });
    if (!hidden)
        return cm::unexpected(hidden.error());
    // A ghost has a corpse: it is there from its release until it lives again.
    auto const ghosts = of_several(db,
        "SELECT i.character_id FROM character_identity i JOIN character_corpse c ON c.character_id = i.character_id WHERE i.realm_id = ? AND "
        "i.character_id IN ",
        "", realm, shown, [&](store::Statement const& row) { of(row).display_flags |= msg::display::ghost; });
    if (!ghosts)
        return cm::unexpected(ghosts.error());
    auto const guilds = of_several(db,
        "SELECT i.character_id, m.guild_id FROM character_identity i JOIN guild_member m ON m.character_id = i.character_id WHERE i.realm_id = ? AND "
        "i.character_id IN ",
        "", realm, shown, [&](store::Statement const& row) { of(row).guild = static_cast<std::uint32_t>(row.int64(1)); });
    if (!guilds)
        return cm::unexpected(guilds.error());
    auto const worn = of_several(db,
        "SELECT i.character_id, o.equip_slot, o.display_id, o.inventory_type, o.enchant_visual FROM character_identity i JOIN character_outfit o ON "
        "o.character_id = i.character_id WHERE i.realm_id = ? AND i.character_id IN ",
        " ORDER BY i.character_id, o.equip_slot", realm, shown, [&](store::Statement const& row) {
            auto& outfit = of(row).outfit;
            if (row.int64(1) < static_cast<std::int64_t>(msg::max_outfit_slots) && outfit.size() < msg::max_outfit_slots)
                outfit.push_back({static_cast<std::uint8_t>(row.int64(1)), static_cast<std::uint32_t>(row.int64(2)), static_cast<std::uint8_t>(row.int64(3)),
                    static_cast<std::uint32_t>(row.int64(4))});
        });
    if (!worn)
        return cm::unexpected(worn.error());
    return out;
}

cm::expected<msg::CharacterCreated, store::Error> create_at_screen(
    store::Database& db, msg::CharacterCreate const& asked, CreationRules const& rules, std::int64_t now)
{
    msg::CharacterCreated out;
    // The same one again: made a moment ago, never played.
    if (auto const there = find_character(db, asked.realm, std::string_view{asked.name}); there)
    {
        if (there->account == asked.account && there->looks == looks_of(asked) && there->played == 0 && now - there->created_at <= same_creation_s)
        {
            out.result = msg::CreateResult::ok;
            out.character = static_cast<std::uint32_t>(there->id);
            return out;
        }
    }
    else if (there.error().why == Why::database)
        return cm::unexpected(there.error().error);

    Character wanted;
    wanted.realm = asked.realm;
    wanted.account = asked.account;
    wanted.name = asked.name;
    wanted.looks = looks_of(asked);
    wanted.level = asked.level;
    wanted.place.at = {asked.start.map, asked.start.x, asked.start.y, asked.start.z, asked.start.orientation};
    wanted.place.zone = asked.start.zone;
    auto const made = create_character(db, std::move(wanted), rules, now);
    if (made)
    {
        out.result = msg::CreateResult::ok;
        out.character = static_cast<std::uint32_t>(made->id);
        return out;
    }
    auto const& refusal = made.error();
    out.name_problem = refusal.problem;
    switch (refusal.why)
    {
    case Why::database: return cm::unexpected(refusal.error);
    case Why::name_taken: out.result = msg::CreateResult::name_taken; break;
    case Why::name_invalid: out.result = msg::CreateResult::name_invalid; break;
    case Why::name_reserved: out.result = msg::CreateResult::name_reserved; break;
    case Why::too_many: out.result = msg::CreateResult::realm_limit; break;
    default: out.result = msg::CreateResult::unavailable; break;
    }
    return out;
}

cm::expected<msg::CharacterDeleted, store::Error> delete_at_screen(
    store::Database& db, News& news, msg::CharacterDelete const& asked, std::int64_t now)
{
    auto const found = find_character(db, asked.realm, std::int64_t{asked.character});
    if (!found && found.error().why == Why::database)
        return cm::unexpected(found.error().error);
    msg::CharacterDeleted out{.result = whose<msg::DeleteResult>(found, asked.account)};
    if (out.result != msg::DeleteResult::ok || found->deleted_at) // deleted already: what was asked is so
        return out;
    if (auto const done = delete_character(db, news, asked.realm, found->id, now); !done)
    {
        if (done.error().why == Why::database)
            return cm::unexpected(done.error().error);
        out.result = done.error().why == Why::not_found ? msg::DeleteResult::not_found : msg::DeleteResult::busy;
    }
    return out;
}

cm::expected<msg::CharacterRenamed, store::Error> rename_at_screen(
    store::Database& db, News& news, msg::CharacterRename const& asked, msg::NamingRules const& rules)
{
    return store::atomically(db, [&]() -> cm::expected<msg::CharacterRenamed, store::Error> {
        auto const found = find_character(db, asked.realm, std::int64_t{asked.character});
        if (!found && found.error().why == Why::database)
            return cm::unexpected(found.error().error);
        msg::CharacterRenamed out{.result = whose<msg::RenameResult>(found, asked.account), .name_problem = {}, .name = {}};
        if (out.result != msg::RenameResult::ok)
            return out;
        if (found->deleted_at)
        {
            out.result = msg::RenameResult::not_found;
            return out;
        }
        if (!found->must_rename)
        {
            bool const done_before = name_key(found->name) == name_key(asked.name);
            out.result = done_before ? msg::RenameResult::ok : msg::RenameResult::not_allowed;
            if (done_before)
                out.name = found->name;
            return out;
        }
        if (name_key(found->name) == name_key(asked.name))
        {
            out.result = msg::RenameResult::name_taken; // another one, it was told
            return out;
        }
        auto const renamed = rename_character(db, news, asked.realm, found->id, asked.name, rules);
        if (renamed)
        {
            out.name = *renamed;
            return out;
        }
        out.name_problem = renamed.error().problem;
        switch (renamed.error().why)
        {
        case Why::database: return cm::unexpected(renamed.error().error);
        case Why::name_taken: out.result = msg::RenameResult::name_taken; break;
        case Why::name_invalid: out.result = msg::RenameResult::name_invalid; break;
        case Why::name_reserved: out.result = msg::RenameResult::name_reserved; break;
        case Why::not_found: out.result = msg::RenameResult::not_found; break;
        default: out.result = msg::RenameResult::busy; break;
        }
        return out;
    });
}

} // namespace cm::vault
