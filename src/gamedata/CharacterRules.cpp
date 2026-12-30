// SPDX-License-Identifier: MIT
#include "gamedata/CharacterRules.h"

#include <algorithm>

namespace cm::gamedata
{

namespace
{

constexpr std::uint8_t dwarf = 3;
constexpr std::uint8_t mage = 8;
constexpr std::uint8_t death_knight = 6;

enum class Offer : std::uint8_t
{
    unknown, // no such look
    refused, // not to this character
    made,
};

// CharSections' flags.
bool offered(CharSection const& section, link::Expansion version, std::uint8_t class_id)
{
    if (version < link::Expansion::wotlk)
        return (section.flags & 1U) == 0; // 1: a creature's
    constexpr unsigned at_creation = 1;   // 2 instead: at the barber's
    constexpr unsigned death_knights = 4;
    constexpr unsigned creatures = 8;
    constexpr unsigned ordinary = 16; // the faces that are not a death knight's have neither 4 nor this
    if ((section.flags & at_creation) == 0 || (section.flags & creatures) != 0)
        return false;
    return class_id == death_knight ? (section.flags & (death_knights | ordinary)) != 0 : (section.flags & death_knights) == 0;
}

bool in_mask(std::uint32_t mask, std::uint8_t number)
{
    return mask == 0 || (number >= 1 && number <= 32 && ((mask >> (number - 1U)) & 1U) != 0);
}

bool for_them(SkillRaceClassInfo const& rule, std::uint8_t race, std::uint8_t class_id)
{
    return in_mask(rule.race_mask, race) && in_mask(rule.class_mask, class_id);
}

} // namespace

cm::expected<CharacterData, std::string> CharacterData::read(ClientData& client)
{
    CharacterData out;
    out.version = client.version();
    std::string error;
    auto const take = [&]<class Row>(Table<Row>& table) {
        auto rows = client.read<Row>();
        if (!rows)
        {
            error = std::move(rows.error());
            return false;
        }
        table = std::move(*rows);
        return true;
    };
    if (take(out.races) && take(out.classes) && take(out.combinations) && take(out.outfits) && take(out.sections) &&
        take(out.facial_hairs) && take(out.skills) && take(out.skill_rules))
        return out;
    return cm::unexpected(std::move(error));
}

bool go_together(CharacterData const& data, std::uint8_t race, std::uint8_t class_id)
{
    auto const* const its_race = data.races.find(race);
    if (its_race == nullptr || (its_race->flags & ChrRace::not_a_players) != 0 || data.classes.find(class_id) == nullptr)
        return false;
    // 1.12.1's file has the dwarf mages the game never had; its character screen passes over them.
    if (data.version == link::Expansion::classic && race == dwarf && class_id == mage)
        return false;
    return std::ranges::any_of(data.combinations.rows(),
                               [&](CharBaseInfo const& one) { return one.race == race && one.class_id == class_id; });
}

std::uint32_t expansion_needed(CharacterData const& data, std::uint8_t race, std::uint8_t class_id)
{
    auto const* const its_race = data.races.find(race);
    auto const* const its_class = data.classes.find(class_id);
    return std::max(its_race == nullptr ? 0 : its_race->required_expansion, its_class == nullptr ? 0 : its_class->required_expansion);
}

bool looks_allowed(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex, Appearance const& looks)
{
    // A look may have two rows, a creature's and a player's.
    auto const offer = [&](CharSection::Part part, std::uint8_t variation, std::uint8_t color) {
        auto out = Offer::unknown;
        for (auto const& one : data.sections.rows())
            if (one.race == race && one.sex == sex && one.part == part && one.variation == variation && one.color == color)
            {
                if (offered(one, data.version, class_id))
                    return Offer::made;
                out = Offer::refused;
            }
        return out;
    };
    using enum CharSection::Part;
    if (offer(skin, 0, looks.skin) != Offer::made || offer(face, looks.face, looks.skin) != Offer::made ||
        offer(hair, looks.hair_style, looks.hair_color) != Offer::made)
        return false;
    // Not all of these are drawn on the face: tusks, horns and earrings have no CharSections.
    return std::ranges::any_of(data.facial_hairs.rows(),
                               [&](CharacterFacialHairStyle const& one) {
                                   return one.race == race && one.sex == sex && one.variation == looks.facial_hair;
                               }) &&
           offer(facial_hair, looks.facial_hair, looks.hair_color) != Offer::refused;
}

std::vector<StartItem> start_items(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex)
{
    return start_items(data.outfits, race, class_id, sex);
}

std::vector<StartItem> start_items(Table<CharStartOutfit> const& outfits, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex)
{
    std::vector<StartItem> out;
    auto const rows = outfits.rows();
    auto const outfit = std::ranges::find_if(
        rows, [&](CharStartOutfit const& one) { return one.race == race && one.class_id == class_id && one.sex == sex; });
    if (outfit == rows.end())
        return out;
    for (std::size_t i = 0; i < outfit->items.size(); ++i)
        if (outfit->items[i] > 0)
            out.push_back({static_cast<std::uint32_t>(outfit->items[i]), static_cast<std::uint32_t>(std::max(outfit->displays[i], 0)),
                           static_cast<std::uint8_t>(std::clamp(outfit->inventory_types[i], 0, 255))});
    return out;
}

SkillRaceClassInfo const* skill_rule(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint32_t skill)
{
    // The first one, as the client does: a few skills have two.
    for (auto const& rule : data.skill_rules.rows())
        if (rule.skill == skill && for_them(rule, race, class_id))
            return &rule;
    return nullptr;
}

std::vector<SkillRaceClassInfo const*> skills_open_to(CharacterData const& data, std::uint8_t race, std::uint8_t class_id)
{
    std::vector<SkillRaceClassInfo const*> out;
    for (auto const& rule : data.skill_rules.rows())
        if (for_them(rule, race, class_id) && std::ranges::find(out, rule.skill, &SkillRaceClassInfo::skill) == out.end())
            out.push_back(&rule);
    return out;
}

} // namespace cm::gamedata
