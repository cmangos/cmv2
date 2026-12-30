// SPDX-License-Identifier: MIT
// A character that has factions, titles, items: as ItemsPlay.h plays it, entered once these are known.
#pragma once

#include "ItemsPlay.h"

#include "game/client/packets/WorldInfo.h"
#include "gamedata/Factions.h"
#include "gamedata/Titles.h"

#include <string>
#include <utility>
#include <vector>

namespace cm::map::test
{

namespace flag = gamedata::reputation_flag;

inline gamedata::Faction faction(std::uint32_t id, std::int32_t index, std::int32_t base, std::uint32_t flags, std::string_view name)
{
    return {.id = id, .index = index, .races = {0x7FF, 0, 0, 0}, .classes = {}, .bases = {base, 0, 0, 0}, .flags = {flags, 0, 0, 0}, .name = name};
}
inline std::vector<gamedata::Faction> some_factions()
{
    return {faction(369, 1, 500, 0x01, "Gadgetzan"), faction(169, 10, 0, 0x09, "Steamwheedle Cartel"), faction(72, 19, 3100, 0x111, "Stormwind"),
        faction(87, 0, -6500, 0x03, "Bloodsail Buccaneers"), faction(589, 27, 0, 0, "Wintersaber Trainers"), faction(70, 6, 0, 0x05, "Syndicate"),
        faction(576, 35, -3500, 0x02, "Timbermaw Hold"), faction(934, 62, -3500, 0x50, "The Scryers"), faction(947, 37, -42000, 0, "Thrallmar"),
        {.id = 1, .name = "PLAYER, Human"}, {.id = 980, .index = 43, .flags = {8, 0, 0, 0}, .name = "The Burning Crusade"}};
}

struct Sheet : Play
{
    enum class With : std::uint8_t
    {
        everything,
        no_client_data,
    };
    explicit Sheet(Expansion e, Character who = character(), With with = With::everything) : Play(e, character())
    {
        if (with == With::everything)
        {
            tables->set_factions(e, gamedata::Factions{gamedata::Table<gamedata::Faction>{some_factions()}, e == Expansion::classic ? 64U : 128U});
            if (e != Expansion::classic)
                tables->set_titles(e, gamedata::Table<gamedata::Title>{{{.id = 11, .bit = 1, .name = "Private %s", .name_of_a_woman = {}},
                    {.id = 78, .bit = 46, .name = "%s the Explorer", .name_of_a_woman = "%s the Explorer"}, {.id = 79, .bit = 47, .name = "Lord %s", .name_of_a_woman = "Lady %s"},
                    {.id = 140, .bit = 140, .name = "%s the Kingslayer", .name_of_a_woman = {}}}});
        }
        start();
        again(std::move(who));
    }
    // It comes in, alone, as a client just started.
    void again(Character who)
    {
        world->remove(who.identity.guid);
        client = {};
        enter(std::move(who));
        tick();
    }
    [[nodiscard]] Character state() const { return world->state(1, now).value(); }
    [[nodiscard]] std::vector<Bytes> heard(Opcode opcode, std::uint64_t session = 101) const
    {
        std::vector<Bytes> out;
        for (auto const& one : sent)
            if (one.opcode == opcode && std::ranges::contains(one.to, session))
                out.push_back(one.body);
        return out;
    }
    // What the chat of the server says, one after the other.
    [[nodiscard]] std::string lines() const
    {
        std::string out;
        for (auto const& body : heard(Opcode::SMSG_MESSAGECHAT))
        {
            // Its text is the last of it: a zero, then its tag.
            auto end = body.end() - 2;
            auto begin = end;
            while (begin != body.begin() && *(begin - 1) >= 0x20)
                --begin;
            out += std::string{begin, end} + "|";
        }
        return out;
    }
    void ask_of_it(Opcode opcode, Bytes const& body, Guid guid = 1)
    {
        post(opcode, body, guid);
        tick();
    }
};

inline Bytes word(std::uint32_t value)
{
    return {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

template <class F>
void in_each_version(F const& f)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(link::to_string(expansion))
            f(expansion);
}

} // namespace cm::map::test
