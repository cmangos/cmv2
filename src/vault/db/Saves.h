// SPDX-License-Identifier: MIT
// A character read for the map that holds it, and what this map writes of it while it plays.
//
// A write is numbered (1, 2, 3... since the character was given) and carries absolute values: what changed, or the whole
// character. Its number is written in the same transaction as its data, against the lease as the database has it (Leases.h):
//
//   the next one           applied
//   already applied        nothing is written again, and the answer is the same: a map that heard nothing sends it again
//   one is missing         `gap`: nothing but the whole character is taken from then on
//   not the holder         refused for good: the map drops the character
//   what it cannot hold    refused for good, and the character is set aside: its last good state is kept
//
// Several characters written together (a trade) are one transaction: all of it, or nothing. The money and the items they have
// together stay the same, but for the items the map says were used up. If one of them is known to have been
// applied, all were, though another may be elsewhere since.
//
// Who quits the game leaves its party with its last write, in the versions where it does (Groups.h).
//
// To keep one more table: describe it (schema/character/), create it (Database.cpp), write and read it here, in put_changes(),
// put_all() and read_rows() (Items.h has those of the items). Until then a write that carries it is refused: nothing is dropped without a word.
#pragma once

#include "vault/db/Leases.h"
#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Durable.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::vault
{

// Who writes: a map, of one realm.
struct MapOf
{
    ProcessId process = 0;
    std::int64_t realm = 0;
    link::Expansion expansion = link::Expansion::wotlk;
};

enum class Verdict : std::uint8_t
{
    applied, // or it was already
    gap,     // see `last_applied`
    stale_epoch,
    not_holder,
    invalid,   // see `why`
    not_known, // an epoch that was never given here: no answer, the map tries again
};

struct Answer
{
    Verdict verdict = Verdict::not_known;
    Seq last_applied = 0;
    bool released = false; // applied, and nobody holds it any more
    std::string why{}; // NOLINT(readability-redundant-member-init): GCC wants it

    [[nodiscard]] bool operator==(Answer const&) const = default;
};

// Takes the number of a write, when it is the next one of who holds the character; otherwise says why not, or that it was applied
// already (`fresh` is false then too).
struct Numbering
{
    bool fresh = false;
    Answer answer;
};
struct WriteKind
{
    bool whole = false; // the whole character: any number after the last one
    bool last = false;  // it is given back with it
};
[[nodiscard]] cm::expected<Numbering, store::Error> take_number(
    store::Database& db, MapOf const& map, link::Numbered const& write, WriteKind kind = {});
// After a gap: nothing but the whole character is taken any more.
[[nodiscard]] cm::expected<void, store::Error> ask_for_the_whole(store::Database& db, MapOf const& map, link::Numbered const& write);

// One answer per character, in their order: all applied, or none. The refusal of one is a gap for the others.
[[nodiscard]] cm::expected<std::vector<Answer>, store::Error> save(store::Database& db, News& news, MapOf const& map,
    std::span<link::msg::WriteEntry const> writes, std::span<link::msg::ItemUnits const> consumed, std::int64_t now);

// The character as its last write left it, for the map that holds it. Reads only.
[[nodiscard]] cm::expected<link::msg::CharacterImageReply, store::Error> load(
    store::Database& db, MapOf const& map, std::int64_t character, Epoch epoch, std::int64_t now);

} // namespace cm::vault
