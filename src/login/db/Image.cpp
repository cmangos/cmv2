// SPDX-License-Identifier: MIT
#include "login/db/Image.h"

#include "login/db/Accounts.h"
#include "login/db/Rows.h"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace cm::login::db
{

namespace
{

std::uint8_t to_byte(std::int64_t value) noexcept
{
    return static_cast<std::uint8_t>(std::clamp<std::int64_t>(value, 0, 255));
}

std::uint32_t to_u32(std::int64_t value) noexcept
{
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, 0xFFFFFFFF));
}

constexpr std::string_view account_columns =
    "SELECT account_id, username, salt, verifier, security_level, is_locked, locked_ip, totp_secret, failed_logins, "
    "clients, muted_until, flags, deleted_at FROM account";

AccountImage account_of(store::Statement const& row)
{
    AccountImage image;
    auto& account = image.record;
    account.id = to_u32(row.int64(0));
    account.name = row.text(1);
    auto const salt = row.fixed_blob<crypto::srp6::salt_size>(2);
    auto const verifier = row.fixed_blob<crypto::srp6::key_size>(3);
    account.credentials_valid = salt.has_value() && verifier.has_value();
    if (salt)
        account.salt = *salt;
    if (verifier)
        account.verifier = *verifier;
    account.gm_level = to_byte(row.int64(4));
    account.ip_locked = row.int64(5) != 0;
    account.locked_ip = row.text(6);
    account.totp_secret = row.text(7);
    image.failed_logins = to_u32(row.int64(8));
    account.clients = AllowedClients::stored(row.text_view(9));
    account.muted_until = row.optional_int64(10);
    account.flags = to_u32(row.int64(11));
    account.deleted = !row.is_null(12);
    return image;
}

constexpr std::string_view bans_in_force =
    "SELECT account_id, expires_at FROM account_ban WHERE lifted_at IS NULL AND (expires_at IS NULL OR expires_at > ?)";

// What a tracked write touched, noted by the code that writes (note_* below), on the writer's thread.
struct Tracking
{
    bool on = false;
    std::set<std::uint32_t> accounts;
    std::set<std::string> ips;
    bool realms = false;
    bool rules = false;
};

thread_local Tracking t_tracking;

} // namespace

cm::expected<void, store::Error> read_accounts(
    store::Database& db, std::int64_t now, std::function<void(AccountImage)> const& on_account)
{
    std::map<std::uint32_t, std::vector<AccountBan>> bans;
    auto const read_bans = each_row(db.query(bans_in_force, now), [&](store::Statement const& row) {
        bans[to_u32(row.int64(0))].push_back(AccountBan{row.optional_int64(1)});
    });
    if (!read_bans)
        return read_bans;
    return each_row(db.query(std::format("{} ORDER BY account_id", account_columns)), [&](store::Statement const& row) {
        auto image = account_of(row);
        if (auto const found = bans.find(image.record.id); found != bans.end())
            image.record.bans = std::move(found->second);
        on_account(std::move(image));
    });
}

cm::expected<std::optional<AccountImage>, store::Error> read_account(
    store::Database& db, std::uint32_t id, std::int64_t now)
{
    std::optional<AccountImage> image;
    auto const read = each_row(db.query(std::format("{} WHERE account_id = ?", account_columns), id),
        [&](store::Statement const& row) { image = account_of(row); });
    if (!read)
        return cm::unexpected(read.error());
    if (!image)
        return image;
    auto const bans = each_row(db.query(std::format("{} AND account_id = ?", bans_in_force), now, id),
        [&](store::Statement const& row) { image->record.bans.push_back(AccountBan{row.optional_int64(1)}); });
    if (!bans)
        return cm::unexpected(bans.error());
    return image;
}

cm::expected<std::vector<IpBanImage>, store::Error> read_ip_bans(store::Database& db, std::int64_t now)
{
    std::vector<IpBanImage> out;
    auto const read = each_row(
        db.query("SELECT ip, expires_at FROM ip_ban WHERE expires_at IS NULL OR expires_at > ?", now),
        [&](store::Statement const& row) { out.push_back(IpBanImage{row.text(0), row.optional_int64(1)}); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<std::optional<IpBanImage>, store::Error> read_ip_ban(
    store::Database& db, std::string const& ip, std::int64_t now)
{
    std::optional<IpBanImage> out;
    auto const read = each_row(
        db.query("SELECT ip, expires_at FROM ip_ban WHERE ip = ? AND (expires_at IS NULL OR expires_at > ?)", ip, now),
        [&](store::Statement const& row) { out = IpBanImage{row.text(0), row.optional_int64(1)}; });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<RealmsImage, store::Error> read_realms(store::Database& db)
{
    std::map<std::uint32_t, std::vector<std::uint16_t>> builds;
    if (auto const read = each_row(db.query("SELECT realm_id, build FROM realm_build ORDER BY realm_id, build"),
            [&](store::Statement const& row) {
                builds[to_u32(row.int64(0))].push_back(static_cast<std::uint16_t>(row.int64(1))); // checked: 1..65535
            });
        !read)
        return cm::unexpected(read.error());
    RealmsImage out;
    auto const read = each_row(db.query("SELECT realm_id, name, expansion, realm_type, timezone, flags, allowed_security, "
                                        "address, port, is_online, state, max_players, motd FROM realm ORDER BY realm_id"),
        [&](store::Statement const& row) {
            RealmEntry realm;
            realm.id = to_u32(row.int64(0));
            realm.name = row.text(1);
            realm.icon = to_byte(row.int64(3));
            realm.timezone = to_byte(row.int64(4));
            realm.flags = to_byte(row.int64(5));
            realm.allowed_security = to_byte(row.int64(6));
            realm.address = std::format("{}:{}", row.text_view(7), row.int64(8));
            if (auto const found = builds.find(realm.id); found != builds.end())
                realm.builds = found->second;
            else
                realm.builds = default_builds(row.int64(2));
            realm.expansion = to_byte(row.int64(2));
            realm.online = row.int64(9) != 0;
            realm.is_open = realm.online;
            auto const state = std::ranges::find(realm_state_names, row.text_view(10));
            realm.state = state == realm_state_names.end() ? RealmState::normal : static_cast<RealmState>(state - realm_state_names.begin());
            realm.max_players = to_u32(row.int64(11));
            realm.motd = row.text(12);
            out.realms.push_back(std::move(realm));
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

void begin_tracking() noexcept
{
    t_tracking = Tracking{};
    t_tracking.on = true;
}

void note_account(std::uint32_t id)
{
    if (t_tracking.on)
        t_tracking.accounts.insert(id);
}

void note_ip(std::string const& ip)
{
    if (t_tracking.on)
        t_tracking.ips.insert(ip);
}

void note_rules()
{
    if (t_tracking.on)
        t_tracking.rules = true;
}

void note_realms()
{
    if (t_tracking.on)
        t_tracking.realms = true;
}

cm::expected<ImageChanges, store::Error> end_tracking(store::Database& db, std::int64_t now)
{
    auto const noted = std::exchange(t_tracking, Tracking{});
    ImageChanges changes;
    for (auto const id : noted.accounts)
    {
        auto account = read_account(db, id, now);
        if (!account)
            return cm::unexpected(account.error());
        changes.accounts.emplace_back(id, std::move(*account));
    }
    for (auto const& ip : noted.ips)
    {
        auto ban = read_ip_ban(db, ip, now);
        if (!ban)
            return cm::unexpected(ban.error());
        changes.ip_bans.emplace_back(ip, std::move(*ban));
    }
    if (noted.realms)
    {
        auto read = read_realms(db);
        if (!read)
            return cm::unexpected(read.error());
        changes.realms = std::move(*read);
    }
    if (noted.rules)
    {
        auto read = rules::changes(db);
        if (!read)
            return cm::unexpected(read.error());
        changes.rules = std::move(*read);
    }
    return changes;
}

} // namespace cm::login::db
