// SPDX-License-Identifier: MIT
// A database of the game: what the players have, and later the state of the world, for every realm. Only the store service
// opens it; the others ask it.
//
//   setting              the settings of the service
//   realm                one row per realm. To create a realm is to write a row, nothing else. Its data are here, unless `place`
//                        names a database of its own: a file, or one on a server. That one has the same tables, and the row of
//                        the realm too, its `place` empty
//   character_identity   who a character is: its realm, its account, its name, its looks. A deleted one stays, marked, until it is
//                        erased (Erase.h). `must_rename`:
//                        its player gives it another name before it can enter the world
//   character_name       the names in use, one per realm; a deleted character has none here, so that its name is free
//   reserved_name        the names nobody takes on a realm
//   character_place      where it is, and where it comes back if its map falls (the entrance of the instance it is in)
//   character_progress   its level, its money, its time played
//   character_sheet      its powers, its home, its rest, what it chose, what it was given at its start; no row: it never played since
//                        this table exists
//   character_outfit     what the character screen shows of its equipment
//   character_bits       the places it explored and the titles it has, a bit each
//   character_spell      its spells; character_spell_cooldown those it waits for, character_talent and character_glyph its talents,
//                        character_skill its skills (character_skill_forgotten: what they were), character_action its bars
//   character_aura       what works on it still, character_aura_effect how much
//   character_reputation where it stands with the factions
//   character_corpse     where it died, until it is back
//   character_equipment_set, character_equipment_set_item   what it puts on at once
//   character_lease      which map holds it, under which epoch, up to which numbered write (Leases.h, Saves.h); no row: none ever did
//   item_holder          what can have items: a character, a mail (Items.h)
//   item                 one row for each item there is, wherever it is; item_enchantment, item_spell_charge, item_gift (what it was
//                        before it was wrapped) and item_loot (what is left in it) go with it
//   mail                 the letters: who sends, who receives, the money, when it arrives and when it is too old (Mail.h)
//   item_text            what is written in one; it never changes, and an item may name it too
//   character_contact    the friends and the ignored of a character (Contacts.h)
//   party                a group of players: who leads it, what it is, how it shares what it finds (Groups.h)
//   party_member         who is in it, and where; one group for each character
//   guild                a guild: its name, one of each on a realm, its master, its texts (Guilds.h)
//   guild_rank           what each rank may do, the master's first
//   guild_member         who is in it, at which rank; one guild for each character
//   guild_event          its log, the last entries
//   auction              what is for sale: by whom, for how much, who offers the most, until when (Auctions.h); it holds its item
//   account_client_data, character_client_data, account_tutorial   the settings, keys and macros that a client keeps here, and the
//                        tutorials seen (ClientData.h). Those of an account are in the common database, whatever the realm
//   calendar_event       an event of the calendar: a player's, a guild's, an announcement (Calendar.h)
//   calendar_invite      who is invited to one, and what he answered
//   gm_ticket            what the players write to the game masters, and what these answer (Tickets.h)
//   high_mark            the next number of what has one: items, mails, texts (Ids.h)
//   id_reserve           the numbers given to a map for the items it will make
//
// Each table has one writer: the map that holds the character writes all of its rows and its items (OwnRows.h; schema/character/
// describes what travels: a column there and here), the store the rest. What a mail does goes through the store: it alone writes the
// money and the items of the character then (Economy.h).
//
// A table comes with what uses it, by a migration. Dates are Unix seconds (UTC). The number of a character is never given twice;
// everywhere else, a character is named by its realm and its number.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Migrations.h>

#include <cstdint>
#include <string_view>

namespace cm::vault
{

inline constexpr std::uint32_t application_id = 0x434D5641; // "CMVA"

[[nodiscard]] store::Schema schema();

struct Opened
{
    store::Database db;
    store::MigrationReport migration;
};

// Opens the database (made if there is none) and brings it to the latest migration, an existing one backed up first.
[[nodiscard]] cm::expected<Opened, store::Error> open_database(
    store::Place const& place, std::string_view software, std::int64_t now);

// The same on a database already open.
[[nodiscard]] cm::expected<store::MigrationReport, store::Error> migrate(
    store::Database& db, std::string_view software, std::int64_t now);

} // namespace cm::vault
