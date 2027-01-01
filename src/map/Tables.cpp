// SPDX-License-Identifier: MIT
#include "map/Tables.h"

#include "game/spells/Charges.h"
#include "gamedata/Characters.h"
#include "gamedata/ClientData.h"

#include <functional>
#include <vector>

namespace cm::map
{

namespace
{

using link::Expansion;
using link::Faction;

// A client's table of the emotes said with a word: /wave.
struct EmotesText
{
    std::uint32_t id = 0;
    std::uint32_t emote = 0;

    static constexpr auto table() { return gamedata::describe("dbc_emotes_text", gamedata::column<&EmotesText::emote>("EmoteID")); }
};

struct Emotes
{
    static constexpr std::uint32_t a_state = 2; // of kind: it lasts

    std::uint32_t id = 0;
    std::uint32_t kind = 0;

    static constexpr auto table() { return gamedata::describe("dbc_emotes", gamedata::column<&Emotes::kind>("EmoteSpecProc")); }
};

constexpr std::uint32_t horde_language = 1; // ChrRace::base_language

// The players' races, the same in the three versions.
struct Known
{
    std::uint8_t id;
    Race race;
};
constexpr std::array known_races{
    Known{1, {{49, 50}, 1, Faction::alliance}},           // human
    Known{2, {{51, 52}, 2, Faction::horde}},              // orc
    Known{3, {{53, 54}, 3, Faction::alliance}},           // dwarf
    Known{4, {{55, 56}, 4, Faction::alliance}},           // night elf
    Known{5, {{57, 58}, 5, Faction::horde}},              // undead
    Known{6, {{59, 60}, 6, Faction::horde}},              // tauren
    Known{7, {{1563, 1564}, 115, Faction::alliance}},     // gnome
    Known{8, {{1478, 1479}, 116, Faction::horde}},        // troll
    Known{10, {{15476, 15475}, 1610, Faction::horde}},    // blood elf
    Known{11, {{16125, 16126}, 1629, Faction::alliance}}, // draenei
};

void read_growth(Expansion version, gamedata::ClientData* client, std::optional<Growth>& out,
    std::function<void(std::string const&)> const& say)
{
    auto const& base = rules::original_game(version).base;
    if (client != nullptr)
    {
        if (auto rates = gamedata::StatTables::read(*client))
        {
            out.emplace(*base, std::move(*rates));
            if (auto items = gamedata::ItemBonuses::read(*client))
                out->items = std::move(*items);
            else
                say(items.error());
            return;
        }
        else
            say(rates.error());
    }
    out.emplace(*base, gamedata::StatTables::without_client(version));
}

void settle_companions(Magic& magic)
{
    magic.companions = spells::Companions{magic.spells, rules::original_game(magic.spells.version).companions};
}

// What is wrong with the text, if something is: the client's own lines are known all the same.
std::string settle_stacking(Magic const& magic, std::optional<spells::Stacking>& out)
{
    std::vector<std::array<std::uint32_t, 9>> talents;
    for (auto const& talent : magic.talents.talents.rows())
        talents.push_back(talent.spells);
    std::string wrong;
    auto its = spells::Stacking::make(magic.spells, talents, spells::exclusive_auras());
    if (!its)
    {
        wrong = "exclusive_auras.txt: " + its.error();
        its = spells::Stacking::make(magic.spells, talents, {});
    }
    if (its)
        out.emplace(std::move(*its));
    return wrong;
}

} // namespace

Tables::Tables(gamedata::StartStats stats) : m_stats(std::move(stats))
{
    for (auto const& known : known_races)
        for (auto& game : m_games)
            game.races[known.id] = known.race;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        game(version).places.emplace(version);
}

std::shared_ptr<Tables const> Tables::read(std::filesystem::path const& client_data, std::filesystem::path const& items)
{
    auto out = std::make_shared<Tables>();
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto& game = out->game(version);
        if (!items.empty())
        {
            if (auto cards = gamedata::ItemCards::read(item_file(items, version)))
                game.items = std::make_shared<gamedata::ItemCards const>(std::move(*cards));
            else
                game.items_why_not = cards.error();
        }
        auto const say = [&game](std::string const& why) { game.why_not += (game.why_not.empty() ? "" : "; ") + why; };
        out->set_terrain(version, terrain::Terrains::open(client_data, version)); // it says itself what it lacks
        if (auto objects = terrain::Objects::of(client_data, version))
            out->set_objects(version, std::move(*objects));
        else
            game.objects_why_not = objects.error();
        auto client = gamedata::ClientData::open(client_data, version);
        read_growth(version, client ? &*client : nullptr, game.growth, say);
        if (!client)
        {
            say(client.error());
            continue;
        }
        auto const races = client->read<gamedata::ChrRace>();
        auto const texts = client->read<EmotesText>();
        auto const emotes = client->read<Emotes>();
        if (!races || !texts || !emotes)
        {
            say(!races ? races.error() : !texts ? texts.error() : emotes.error());
            continue;
        }
        if (auto shapes = gamedata::Shapes::read(*client))
            game.shapes = std::move(*shapes);
        else
            say(shapes.error());
        if (auto channels = gamedata::GameChannels::read(client_data, version))
            game.channels = std::move(*channels);
        else
            say(channels.error());
        if (auto places = gamedata::Places::read(client_data, version))
            game.places = std::move(*places);
        else
            say(places.error());
        if (auto graveyards = gamedata::Graveyards::read(*client))
        {
            game.graveyards = std::move(*graveyards);
            std::error_code error;
            if (auto const file = client_data / graveyards_file; std::filesystem::exists(file, error))
                if (auto const served = game.graveyards.serve_from(file, version); !served)
                    say(served.error());
        }
        else
            say(graveyards.error());
        if (auto flights = gamedata::Flights::read(*client))
            game.flights = std::move(*flights);
        else
            say(flights.error());
        if (auto transports = gamedata::Transports::read(*client))
            game.transports = std::move(*transports);
        else
            say(transports.error());
        auto skills = gamedata::SkillData::read(*client);
        auto spells = gamedata::SpellData::read(*client);
        auto talents = talents::Data::read(*client);
        if (skills && spells && talents)
        {
            spells::ClassMasks masks{version};
            std::error_code error;
            if (auto const file = client_data / spell_masks_file; std::filesystem::exists(file, error))
                if (auto const added = masks.add_from(file); !added)
                    say(added.error());
            game.magic.emplace(std::move(*skills), std::move(*spells), std::move(*talents), std::move(masks));
            auto notes = spells::ProcNotes::own(version);
            if (auto const file = client_data / procs_file; std::filesystem::exists(file, error))
                if (auto const added = notes.add_from(file); !added)
                    say(added.error());
            spells::give_charges(game.magic->spells, notes);
            settle_companions(*game.magic);
            if (auto const wrong = settle_stacking(*game.magic, game.stacking); !wrong.empty())
                say(wrong);
            game.procs.emplace(game.magic->spells, game.magic->masks, notes);
        }
        else
            say(!skills ? skills.error() : !spells ? spells.error() : talents.error());
        if (auto factions = gamedata::Factions::read(*client))
            game.factions = std::move(*factions);
        else
            say(factions.error());
        if (auto titles = client->read<gamedata::Title>())
            game.titles = std::move(*titles);
        else
            say(titles.error());
        if (auto places = client->read<gamedata::Explorable>())
            game.explorable = std::move(*places);
        else
            say(places.error());
        if (auto areas = client->read<AreaRules>())
            game.areas = std::move(*areas);
        else
            say(areas.error());
        auto outfits = client->read<gamedata::CharStartOutfit>();
        auto prices = client->read<BankSlotPrice>();
        if (outfits && prices)
        {
            game.outfits = std::move(*outfits);
            game.bank_prices = std::move(*prices);
        }
        else
            say(!outfits ? outfits.error() : prices.error());
        for (auto const& row : races->rows())
            if ((row.flags & gamedata::ChrRace::not_a_players) == 0)
                game.races[row.id] = {{row.male_display, row.female_display}, row.faction,
                    row.base_language == horde_language ? Faction::horde : Faction::alliance, row.cinematic};
        if (auto const classes = client->read<gamedata::ChrClass>())
            for (auto const& row : classes->rows())
                game.class_films[row.id] = row.cinematic;
        else
            say(classes.error());
        for (auto const& row : texts->rows())
        {
            auto const* const kind = emotes->find(row.emote);
            game.emotes[row.id] = {row.emote, kind != nullptr && kind->kind == Emotes::a_state};
        }
    }
    return out;
}

std::filesystem::path item_file(std::filesystem::path const& folder, Expansion version)
{
    constexpr std::array names{"items_1.12.1.txt", "items_2.4.3.txt", "items_3.3.5a.txt"};
    return folder / names.at(static_cast<std::size_t>(version));
}

void Tables::set_item_cards(Expansion version, gamedata::ItemCards cards)
{
    game(version).items = std::make_shared<gamedata::ItemCards const>(std::move(cards));
}

std::optional<Race> Tables::race(Expansion version, std::uint8_t race) const
{
    auto const& races = m_games.at(static_cast<std::size_t>(version)).races;
    auto const at = races.find(race);
    return at == races.end() ? std::nullopt : std::optional{at->second};
}

std::uint32_t Tables::film(Expansion version, std::uint8_t race, std::uint8_t class_id) const
{
    auto const& films = m_games.at(static_cast<std::size_t>(version)).class_films;
    if (auto const at = films.find(class_id); at != films.end() && at->second != 0)
        return at->second;
    auto const its = this->race(version, race);
    return its ? its->film : 0;
}

void Tables::set_film(Expansion version, std::uint8_t race, std::uint32_t film)
{
    game(version).races[race].film = film;
}

TextEmote Tables::emote(Expansion version, std::uint32_t text_emote) const
{
    auto const& emotes = m_games.at(static_cast<std::size_t>(version)).emotes;
    auto const at = emotes.find(text_emote);
    return at == emotes.end() ? TextEmote{} : at->second;
}

bool Tables::may_be_an_emote(Expansion version, std::uint32_t text_emote) const
{
    auto const& emotes = m_games.at(static_cast<std::size_t>(version)).emotes;
    return emotes.empty() || emotes.contains(text_emote);
}

void Tables::set_emote(Expansion version, std::uint32_t text_emote, TextEmote emote)
{
    game(version).emotes[text_emote] = emote;
}

std::optional<gamedata::GameChannels> const& Tables::channels(Expansion version) const
{
    return m_games.at(static_cast<std::size_t>(version)).channels;
}

void Tables::set_channels(Expansion version, gamedata::GameChannels channels)
{
    game(version).channels = std::move(channels);
}

void Tables::set_places(Expansion version, gamedata::Places places)
{
    game(version).places = std::move(places);
}

Magic const* Tables::magic(Expansion version) const noexcept
{
    auto const& magic = m_games.at(static_cast<std::size_t>(version)).magic;
    return magic ? &*magic : nullptr;
}

void Tables::set_magic(Expansion version, Magic magic, std::string_view procs)
{
    auto& its = game(version);
    its.magic = std::move(magic);
    auto notes = spells::ProcNotes::own(version);
    if (auto const added = notes.add(procs); !added)
        its.why_not += added.error();
    spells::give_charges(its.magic->spells, notes);
    settle_companions(*its.magic);
    its.why_not += settle_stacking(*its.magic, its.stacking);
    its.procs.emplace(its.magic->spells, its.magic->masks, notes);
}

spells::ProcTable const* Tables::procs(Expansion version) const noexcept
{
    auto const& procs = m_games.at(static_cast<std::size_t>(version)).procs;
    return procs ? &*procs : nullptr;
}

spells::Stacking const* Tables::stacking(Expansion version) const noexcept
{
    auto const& stacking = m_games.at(static_cast<std::size_t>(version)).stacking;
    return stacking ? &*stacking : nullptr;
}

Growth const* Tables::growth(Expansion version) const noexcept
{
    auto const& growth = m_games.at(static_cast<std::size_t>(version)).growth;
    return growth ? &*growth : nullptr;
}

void Tables::set_growth(Expansion version, Growth growth)
{
    game(version).growth = std::move(growth);
}

std::string const& Tables::why_not(Expansion version) const noexcept
{
    return m_games.at(static_cast<std::size_t>(version)).why_not;
}

} // namespace cm::map
