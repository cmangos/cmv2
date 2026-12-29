// SPDX-License-Identifier: MIT
// Two characters of a realm, taken by the maps of a test, and what these write of them.
#pragma once

#include "Game.h"

#include "vault/db/Leases.h"
#include "vault/db/Saves.h"

#include <vector>

namespace cm::vault::test
{

namespace msg = link::msg;
namespace gen = link::msg::gen;

inline constexpr MapOf here{.process = 0xF000'0000'0000'0002, .realm = 3, .expansion = link::Expansion::wotlk};
inline constexpr MapOf there{.process = 2003, .realm = 3, .expansion = link::Expansion::wotlk};

struct Play : Game
{
    std::uint32_t maria = guid(make("Maria"));
    std::uint32_t bob = guid(make("Bob", 3, 8));

    static std::uint32_t guid(Character const& one) { return static_cast<std::uint32_t>(one.id); }

    Epoch taken(std::uint32_t character, MapOf const& map = here)
    {
        auto const epoch = take(*db, map.realm, character, map.process, now);
        BOOST_REQUIRE(epoch.has_value());
        BOOST_REQUIRE(epoch->has_value());
        return epoch->value_or(0);
    }
    static msg::WriteEntry write(std::uint32_t character, Epoch epoch, Seq seq, std::int64_t money)
    {
        msg::WriteEntry out{character, epoch, seq, {}};
        gen::CharacterProgressRow row;
        row.level = 13;
        row.money = money;
        row.health = 100;
        out.difference.changes.character_progress = {gen::OneOp::put, row};
        return out;
    }
    // The answer to a gap.
    static msg::WriteEntry whole(std::uint32_t character, Epoch epoch, Seq seq, std::int64_t money)
    {
        auto out = write(character, epoch, seq, money);
        out.difference.full_state = true;
        out.difference.state.character_progress = out.difference.changes.character_progress.row;
        auto& place = out.difference.state.character_place.emplace();
        place.map_id = 1;
        place.pos_x = 2.5;
        out.difference.state.character_sheet.emplace();
        out.difference.changes = {};
        return out;
    }
    std::vector<Answer> together(std::vector<msg::WriteEntry> const& writes, MapOf const& map = here,
        std::vector<msg::ItemUnits> const& consumed = {})
    {
        // As the writer does: one transaction, a part of it for each job.
        auto const done = db->transaction([&] { return save(*db, news, map, writes, consumed, now + 60); });
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        BOOST_REQUIRE(done->size() == writes.size());
        return *done;
    }
    Answer one(msg::WriteEntry const& wanted, MapOf const& map = here) { return together({wanted}, map).front(); }
    Lease lease(std::uint32_t character) { return find_lease(*db, character).value(); }
    Character read(std::uint32_t character) { return find_character(*db, 3, character).value(); }
    std::int64_t money(std::uint32_t character) { return read(character).money; }
    msg::CharacterImageReply loaded(std::uint32_t character, Epoch epoch, MapOf const& map = here)
    {
        return load(*db, map, character, epoch, now).value();
    }
};

} // namespace cm::vault::test
