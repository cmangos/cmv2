// SPDX-License-Identifier: MIT
#include "vault/db/ClientData.h"

#include <cm/store/Units.h>

#include <bit>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
using store::Error;

namespace
{

// The slot to look for, when there is one only; -1: all of them.
std::int64_t only_one(std::uint32_t mask)
{
    return std::has_single_bit(mask) ? std::countr_zero(mask) : -1;
}

cm::expected<ClientSlots, Error> read_slots(
    cm::expected<store::Statement, Error> found, std::uint32_t mask, bool per_character, bool with_data)
{
    ClientSlots out;
    auto const read = store::each_row(std::move(found), [&](store::Statement const& row) {
        auto const slot = row.int64(0);
        if (slot < 0 || slot > msg::max_client_data_slot || (mask >> static_cast<unsigned>(slot) & 1U) == 0)
            return;
        auto& one = out.emplace_back();
        one.slot = static_cast<std::uint8_t>(slot);
        one.per_character = per_character;
        one.time = row.int64(1);
        one.size = static_cast<std::uint32_t>(row.int64(2));
        auto const digest = row.blob(3);
        one.digest.assign(digest.begin(), digest.end());
        if (with_data)
        {
            auto const data = row.blob(4);
            one.data.assign(data.begin(), data.end());
        }
    });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// Of this account and this realm, and alive.
cm::expected<bool, Error> is_its_own(store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character)
{
    return db.scalar_int64("SELECT count(*) FROM character_identity WHERE character_id = ? AND account_id = ? AND realm_id = ? AND "
                           "deleted_at IS NULL",
                 character, account, realm)
        .transform([](auto const& count) { return count.value_or(0) != 0; });
}

} // namespace

cm::expected<ClientSlots, Error> account_slots(store::Database& db, ClientAccount const& of, std::uint32_t mask, bool with_data)
{
    if (mask == 0)
        return ClientSlots{};
    auto const one = only_one(mask);
    return read_slots(db.query(with_data ? "SELECT slot, changed_at, text_size, digest, content FROM account_client_data WHERE account_id = ? AND "
                                           "client_family = ? AND (slot = ? OR ? < 0) ORDER BY slot"
                                         : "SELECT slot, changed_at, text_size, digest FROM account_client_data WHERE account_id = ? AND "
                                           "client_family = ? AND (slot = ? OR ? < 0) ORDER BY slot",
                          of.account, of.family, one, one),
        mask, false, with_data);
}

cm::expected<ClientSlots, Error> character_slots(
    store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character, std::uint32_t mask, bool with_data)
{
    if (mask == 0 || character == 0)
        return ClientSlots{};
    auto const own = is_its_own(db, realm, account, character);
    if (!own)
        return cm::unexpected(own.error());
    if (!*own)
        return ClientSlots{};
    auto const one = only_one(mask);
    return read_slots(db.query(with_data ? "SELECT slot, changed_at, text_size, digest, content FROM character_client_data WHERE character_id = ? "
                                           "AND (slot = ? OR ? < 0) ORDER BY slot"
                                         : "SELECT slot, changed_at, text_size, digest FROM character_client_data WHERE character_id = ? "
                                           "AND (slot = ? OR ? < 0) ORDER BY slot",
                          character, one, one),
        mask, true, with_data);
}

cm::expected<void, Error> write_account_slot(store::Database& db, ClientAccount const& of, msg::ClientDataSet const& slot)
{
    auto const done = slot.size == 0
        ? db.exec("DELETE FROM account_client_data WHERE account_id = ? AND client_family = ? AND slot = ?", of.account, of.family, slot.slot)
        : db.upsert("account_client_data", "account_id, client_family, slot", "changed_at, text_size, digest, content", of.account, of.family,
              slot.slot, slot.time, slot.size, slot.digest, slot.data);
    if (!done)
        return cm::unexpected(done.error());
    return {};
}

cm::expected<bool, Error> write_character_slot(
    store::Database& db, std::int64_t realm, std::int64_t account, msg::ClientDataSet const& slot)
{
    return store::atomically(db, [&]() -> cm::expected<bool, Error> {
        std::int64_t const character = slot.character;
        auto const own = is_its_own(db, realm, account, character);
        if (!own || !*own)
            return own;
        auto const done = slot.size == 0
            ? db.exec("DELETE FROM character_client_data WHERE character_id = ? AND slot = ?", character, slot.slot)
            : db.upsert("character_client_data", "character_id, slot", "changed_at, text_size, digest, content", character, slot.slot, slot.time,
                  slot.size, slot.digest, slot.data);
        if (!done)
            return cm::unexpected(done.error());
        return true;
    });
}

cm::expected<std::vector<std::uint8_t>, Error> tutorials_of(store::Database& db, ClientAccount const& of)
{
    std::vector<std::uint8_t> out;
    auto const read = store::each_row(db.query("SELECT seen FROM account_tutorial WHERE account_id = ? AND client_family = ?", of.account, of.family),
        [&](store::Statement const& row) {
            auto const seen = row.blob(0);
            out.assign(seen.begin(), seen.end());
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<void, Error> write_tutorials(store::Database& db, ClientAccount const& of, std::vector<std::uint8_t> bits)
{
    while (!bits.empty() && bits.back() == 0)
        bits.pop_back();
    auto const done = bits.empty()
        ? db.exec("DELETE FROM account_tutorial WHERE account_id = ? AND client_family = ?", of.account, of.family)
        : db.upsert("account_tutorial", "account_id, client_family", "seen", of.account, of.family, bits);
    if (!done)
        return cm::unexpected(done.error());
    return {};
}

cm::expected<void, Error> erase_client_data(store::Database& db, std::int64_t account)
{
    return store::atomically(db, [&]() -> cm::expected<void, Error> {
        for (auto const* const sql : {"DELETE FROM account_client_data WHERE account_id = ?", "DELETE FROM account_tutorial WHERE account_id = ?"})
            if (auto const gone = db.exec(sql, account); !gone)
                return cm::unexpected(gone.error());
        return {};
    });
}

} // namespace cm::vault
