// SPDX-License-Identifier: MIT
#include "relay/Translate.h"

#include "game/client/Version.h"

#include <algorithm>

namespace cm::relay
{

namespace lm = link::msg;
using client::ResponseCode;

ResponseCode response_of(lm::SessionVerdict verdict) noexcept
{
    switch (verdict)
    {
    case lm::SessionVerdict::ok: return ResponseCode::AUTH_OK;
    case lm::SessionVerdict::queued: return ResponseCode::AUTH_WAIT_QUEUE;
    case lm::SessionVerdict::unknown_account: return ResponseCode::AUTH_UNKNOWN_ACCOUNT;
    case lm::SessionVerdict::no_session_key: return ResponseCode::AUTH_SESSION_EXPIRED;
    case lm::SessionVerdict::bad_proof:
    case lm::SessionVerdict::locked_to_other_ip: return ResponseCode::AUTH_FAILED; // the second has no code of its own
    case lm::SessionVerdict::banned: return ResponseCode::AUTH_BANNED;
    case lm::SessionVerdict::build_refused: return ResponseCode::AUTH_VERSION_MISMATCH;
    case lm::SessionVerdict::unavailable:
    case lm::SessionVerdict::realm_closed: return ResponseCode::AUTH_UNAVAILABLE;
    }
    return ResponseCode::AUTH_SYSTEM_ERROR;
}

namespace
{

ResponseCode name_code(lm::NameProblem problem) noexcept
{
    switch (problem)
    {
    case lm::NameProblem::empty: return ResponseCode::CHAR_NAME_NO_NAME;
    case lm::NameProblem::too_short: return ResponseCode::CHAR_NAME_TOO_SHORT;
    case lm::NameProblem::too_long: return ResponseCode::CHAR_NAME_TOO_LONG;
    case lm::NameProblem::invalid_character: return ResponseCode::CHAR_NAME_INVALID_CHARACTER;
    case lm::NameProblem::mixed_alphabets: return ResponseCode::CHAR_NAME_MIXED_LANGUAGES;
    case lm::NameProblem::none: break;
    }
    return ResponseCode::CHAR_NAME_FAILURE;
}

} // namespace

ResponseCode create_code(lm::CharacterCreated const& created) noexcept
{
    switch (created.result)
    {
    case lm::CreateResult::ok: return ResponseCode::CHAR_CREATE_SUCCESS;
    case lm::CreateResult::name_taken: return ResponseCode::CHAR_CREATE_NAME_IN_USE;
    case lm::CreateResult::name_invalid: return name_code(created.name_problem);
    case lm::CreateResult::name_reserved: return ResponseCode::CHAR_NAME_RESERVED;
    case lm::CreateResult::realm_limit: return ResponseCode::CHAR_CREATE_SERVER_LIMIT;
    case lm::CreateResult::account_limit: return ResponseCode::CHAR_CREATE_ACCOUNT_LIMIT;
    case lm::CreateResult::not_allowed: return ResponseCode::CHAR_CREATE_FAILED;
    case lm::CreateResult::closed: return ResponseCode::CHAR_CREATE_DISABLED;
    case lm::CreateResult::faction_conflict: return ResponseCode::CHAR_CREATE_PVP_TEAMS_VIOLATION;
    case lm::CreateResult::unavailable: break;
    }
    return ResponseCode::CHAR_CREATE_ERROR;
}

ResponseCode rename_code(lm::CharacterRenamed const& renamed) noexcept
{
    switch (renamed.result)
    {
    case lm::RenameResult::ok: return ResponseCode::RESPONSE_SUCCESS;
    case lm::RenameResult::name_taken: return ResponseCode::CHAR_CREATE_NAME_IN_USE;
    case lm::RenameResult::name_invalid: return name_code(renamed.name_problem);
    case lm::RenameResult::name_reserved: return ResponseCode::CHAR_NAME_RESERVED;
    default: return ResponseCode::CHAR_NAME_FAILURE;
    }
}

ResponseCode delete_code(lm::DeleteResult result) noexcept
{
    if (result == lm::DeleteResult::ok)
        return ResponseCode::CHAR_DELETE_SUCCESS;
    return ResponseCode::CHAR_DELETE_FAILED;
}

lm::CharacterCreate to_create(client::CharCreate const& create)
{
    lm::CharacterCreate out;
    out.name = create.name;
    out.race = create.race;
    out.class_id = create.class_id;
    out.gender = create.gender;
    out.appearance.skin = create.skin;
    out.appearance.face = create.face;
    out.appearance.hair_style = create.hair_style;
    out.appearance.hair_colour = create.hair_colour;
    out.appearance.facial_hair = create.facial_hair;
    out.outfit = create.outfit;
    return out;
}

namespace
{

client::CharEnumEntry to_entry(lm::CharacterSummary const& summary)
{
    auto const& identity = summary.identity;
    bool const first_login = (summary.at_login & lm::at_login::initialise) != 0;
    bool const ghost = (summary.display_flags & link::msg::display::ghost) != 0;
    client::CharEnumEntry entry;
    entry.guid = identity.guid; // a player's GUID: its high part is 0
    entry.name = identity.name;
    entry.race = identity.race;
    entry.class_id = identity.class_id;
    entry.gender = identity.gender;
    entry.skin = identity.appearance.skin;
    entry.face = identity.appearance.face;
    entry.hair_style = identity.appearance.hair_style;
    entry.hair_colour = identity.appearance.hair_colour;
    entry.facial_hair = identity.appearance.facial_hair;
    // One that was never played: 1.12.1 and 2.4.3 know it by a level of 0, which they show as 1, and turn round the place of its
    // film; 3.3.5a shows the 0, and has a byte of its own for it.
    entry.level = first_login && summary.level == 1 && !client::since(client::Expansion::wotlk) ? 0 : summary.level;
    entry.zone = summary.position.zone;
    entry.map = summary.position.map;
    entry.x = summary.position.x;
    entry.y = summary.position.y;
    entry.z = summary.position.z;
    entry.guild = summary.guild;
    // No declined names are asked for; 1.12.1 has none.
    entry.flags = client::since(client::Expansion::tbc) ? client::char_flags::declined : 0;
    if ((summary.display_flags & link::msg::display::hide_helm) != 0)
        entry.flags |= client::char_flags::hide_helm;
    if ((summary.display_flags & link::msg::display::hide_cloak) != 0)
        entry.flags |= client::char_flags::hide_cloak;
    if (ghost)
        entry.flags |= client::char_flags::ghost;
    if ((summary.at_login & lm::at_login::rename) != 0)
        entry.flags |= client::char_flags::rename;
    entry.first_login = first_login;
    if (!ghost) // a ghost shows no pet
    {
        entry.pet_display = summary.pet.display;
        entry.pet_level = summary.pet.level;
        entry.pet_family = summary.pet.family;
    }
    for (auto const& slot : summary.outfit)
    {
        if (slot.slot < entry.items.size())
            entry.items[slot.slot] = client::CharEnumItem{slot.display, slot.inventory_type, slot.enchant_visual};
    }
    return entry;
}

} // namespace

std::vector<client::CharEnumEntry> to_char_enum(std::span<lm::CharacterSummary const> summaries)
{
    std::vector<lm::CharacterSummary const*> sorted;
    sorted.reserve(summaries.size());
    for (auto const& summary : summaries)
        sorted.push_back(&summary);
    std::ranges::sort(sorted, {}, [](auto const* s) { return s->identity.guid; });
    std::vector<client::CharEnumEntry> out;
    for (auto const* summary : sorted)
    {
        if (out.size() == client::max_char_enum)
            break;
        out.push_back(to_entry(*summary));
    }
    return out;
}

} // namespace cm::relay
