// SPDX-License-Identifier: MIT
#include "map/World.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "map/Version.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cm::map
{

using client::Field;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using namespace std::chrono_literals;

namespace
{

constexpr float cell_size = 64;
constexpr std::size_t creations_per_update = 64;
constexpr std::size_t max_questions = 10'000; // of names, not answered
constexpr std::uint8_t game_master = 2; // of the security of an account
constexpr std::uint32_t frozen = 0x00040000;   // UNIT_FIELD_FLAGS, while it logs out
constexpr std::uint32_t logging_out = 0x04;    // PLAYER_FIELD_BYTES, likewise, since 2.4.3

std::int32_t cell_at(float x) noexcept
{
    return static_cast<std::int32_t>(std::floor(x / cell_size));
}

std::uint64_t cell_of(std::uint32_t map, std::int32_t x, std::int32_t y) noexcept
{
    return std::uint64_t{map} << 32U | std::uint64_t{static_cast<std::uint16_t>(x)} << 16U | static_cast<std::uint16_t>(y);
}

template <class Place>
bool within(Place const& a, Place const& b, float range) noexcept
{
    auto const dx = a.x - b.x;
    auto const dy = a.y - b.y;
    auto const dz = a.z - b.z;
    return a.map == b.map && (dx * dx) + (dy * dy) + (dz * dz) <= range * range;
}

std::uint32_t whole_seconds(Clock::duration time)
{
    return static_cast<std::uint32_t>(std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::seconds>(time).count()));
}

} // namespace

World::World(Expansion version, std::shared_ptr<Tables const> tables, cm::log::Log& log, Handlers handlers, WorldRules rules)
    : m_version(version), m_tables(std::move(tables)), m_log(log), m_handlers(std::move(handlers)), m_rules(rules)
{
    VersionOf const scope{version};
    add_handlers();
}

void World::add_handlers()
{
    std::pair<Opcode, Handler> const all[]{{Opcode::CMSG_LOGOUT_REQUEST, &World::on_logout}, {Opcode::CMSG_LOGOUT_CANCEL, &World::on_logout_cancel},
        {Opcode::CMSG_NAME_QUERY, &World::on_name}, {Opcode::CMSG_PLAYED_TIME, &World::on_played}, {Opcode::CMSG_QUERY_TIME, &World::on_time},
        {Opcode::MSG_QUERY_NEXT_MAIL_TIME, &World::on_mail_time}, {Opcode::CMSG_ZONEUPDATE, &World::on_zone}, {Opcode::CMSG_REQUEST_RAID_INFO, &World::on_raids},
        {Opcode::CMSG_GMTICKET_GETTICKET, &World::on_ticket}, {Opcode::CMSG_MESSAGECHAT, &World::on_chat}, {Opcode::CMSG_TEXT_EMOTE, &World::on_text_emote},
        {Opcode::CMSG_EMOTE, &World::on_emote}, {Opcode::CMSG_STANDSTATECHANGE, &World::on_stand_state}, {Opcode::CMSG_TIME_SYNC_RESP, &World::on_time_sync},
        {Opcode::CMSG_MOVE_TIME_SKIPPED, &World::on_time_skipped}, {Opcode::CMSG_FORCE_MOVE_ROOT_ACK, &World::on_root_ack},
        {Opcode::CMSG_FORCE_MOVE_UNROOT_ACK, &World::on_unroot_ack}, {Opcode::CMSG_LOW_LEVEL_RAID, &World::on_low_level_raids},
        {Opcode::CMSG_LOW_LEVEL_RAID_USER, &World::on_low_level_raids}};
    for (auto const& [opcode, handler] : all)
        if (client::present(opcode)) // some came with a later version
            (void)m_table.on(opcode, handler);
    for (auto const& one : client::move_opcodes())
        if (auto const number = client::wire(one.opcode))
        {
            (void)m_table.on(one.opcode, one.relayed ? &World::on_move : &World::on_move_untold);
            m_moves.emplace(*number, one.opcode);
        }
}

void World::send(std::span<const std::uint64_t> sessions, Opcode opcode, Bytes const& body) const
{
    if (!sessions.empty())
        m_handlers.send(sessions, opcode, body);
}

void World::send(Player const& to, Opcode opcode, Bytes const& body) const
{
    send(std::array{to.session}, opcode, body);
}

std::vector<std::uint64_t> World::watchers(Player const& of, bool itself) const
{
    std::vector<std::uint64_t> out;
    if (itself)
        out.push_back(of.session);
    // Those who are to be told of it first, in the update that ends this turn, learn there how it is by then.
    for (auto const guid : of.seen)
        if (auto const& other = m_players.at(guid); std::ranges::find(other.appeared, of.character.identity.guid) == other.appeared.end())
            out.push_back(other.session);
    return out;
}

// --- In and out ---

bool World::enter(std::uint64_t session, Character character, link::msg::AccountFact const& account, Clock::time_point now)
{
    VersionOf const scope{m_version};
    m_now = now;
    auto const& who = character.identity;
    auto const race = m_tables->race(m_version, who.race);
    if (!race)
        return false;
    remove(who.guid);
    auto& p = m_players[who.guid];
    p.session = session;
    p.account = account;
    p.account_at = now;
    p.entered = now;
    p.side = race->side;
    p.languages = languages_of(who.race);
    p.fields = make_fields(character, *race, m_tables->stats().of(m_version, who.race, who.class_id));
    auto const& at = character.place;
    p.place = {static_cast<std::uint32_t>(at.map_id), static_cast<float>(at.pos_x), static_cast<float>(at.pos_y), static_cast<float>(at.pos_z),
        static_cast<float>(at.orientation)};
    p.ground = p.place;
    p.zone = static_cast<std::uint32_t>(at.zone_id);
    p.motion.x = p.place.x;
    p.motion.y = p.place.y;
    p.motion.z = p.place.z;
    p.motion.orientation = p.place.orientation;
    p.moved_at = now;
    p.told_ms = now_ms();
    p.cell = cell_of(p.place.map, cell_at(p.place.x), cell_at(p.place.y));
    p.character = std::move(character);
    auto const guid = p.character.identity.guid;
    m_cells[p.cell].insert(guid);
    m_names[guid] = p.character.identity;

    Tell const tell = [this, &p](Opcode opcode, Bytes const& body) { send(p, opcode, body); };
    tell_before(p.character, std::chrono::system_clock::now(), tell);
    create(p);
    tell_after(p.character, tell);
    ask_clock(p);
    return true;
}

void World::set_account(Guid guid, link::msg::AccountFact const& account, Clock::time_point now)
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return;
    at->second.account = account;
    at->second.account_at = now;
}

void World::create(Player& player)
{
    client::Movement at;
    at.time_ms = now_ms();
    at.x = player.place.x;
    at.y = player.place.y;
    at.z = player.place.z;
    at.orientation = player.place.orientation;
    Bytes body;
    in_version(m_version, [&]<Expansion E>() { client::write_create_self_head<E>(body, player.character.identity.guid, at); });
    client::write_values(body, player.fields.all(true));
    send(player, Opcode::SMSG_UPDATE_OBJECT, body);
    player.fields.told();
    player.made = true;
}

void World::remove(Guid guid)
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return;
    auto& leaving = at->second;
    for (auto const other : leaving.seen)
    {
        auto& watcher = m_players.at(other);
        watcher.seen.erase(guid);
        if (std::erase(watcher.appeared, guid) == 0)
            watcher.gone.push_back(guid);
    }
    auto const cell = m_cells.find(leaving.cell);
    cell->second.erase(guid);
    if (cell->second.empty())
        m_cells.erase(cell);
    m_players.erase(at);
}

std::optional<Character> World::state(Guid guid, Clock::time_point now) const
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return std::nullopt;
    VersionOf const scope{m_version};
    auto const& p = at->second;
    auto out = p.character;
    out.place.map_id = static_cast<std::int32_t>(p.ground.map);
    out.place.zone_id = static_cast<std::int32_t>(p.zone);
    out.place.pos_x = p.ground.x;
    out.place.pos_y = p.ground.y;
    out.place.pos_z = p.ground.z;
    out.place.orientation = p.place.orientation;
    auto const here = whole_seconds(now - p.entered);
    out.progress.played_total += here;
    out.progress.played_level += here;
    out.progress.health = p.fields.get(Field::UNIT_FIELD_HEALTH);
    return out;
}

void World::each(std::function<void(Present const&)> const& tell) const
{
    for (auto const& [guid, p] : m_players)
        tell({.character = p.character, .level = p.character.progress.level, .map = p.place.map, .zone = p.zone, .x = p.place.x, .y = p.place.y, .z = p.place.z,
            .entered = p.entered});
}

void World::packet(Guid guid, std::uint16_t number, std::span<const std::uint8_t> body, Clock::time_point now)
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return;
    VersionOf const scope{m_version};
    m_now = now;
    if (auto const* const handler = m_table.find(number))
    {
        m_number = number;
        (this->**handler)(at->second, body);
    }
}

// --- A turn ---

void World::turn(Clock::time_point now)
{
    VersionOf const scope{m_version};
    m_now = now;
    std::vector<Guid> out;
    for (auto& [guid, player] : m_players)
    {
        if (player.leaves && now >= *player.leaves)
            out.push_back(guid);
        if (player.rooted && !player.pending.empty() && now - player.rooted_at >= m_rules.order)
        {
            player.pending.clear(); // it does not say: it stands where it was
            halt(player);
        }
        if (player.sync.next <= now)
            ask_clock(player);
        if (!player.looked_from || !within(*player.looked_from, player.place, m_rules.look_again))
            look(player);
    }
    for (auto& one : m_players)
        tell_sights(one.second);
    tell_fields();
    for (auto const guid : out)
        m_handlers.logged_out(guid);
}

void World::look(Player& player)
{
    auto const guid = player.character.identity.guid;
    player.looked_from = player.place;
    std::vector<Guid> lost;
    for (auto const other : player.seen)
        if (!within(m_players.at(other).place, player.place, m_rules.lost))
            lost.push_back(other);
    auto const forget = [](Player& who, Guid whom) {
        who.seen.erase(whom);
        if (std::erase(who.appeared, whom) == 0)
            who.gone.push_back(whom);
    };
    for (auto const other : lost)
    {
        forget(player, other);
        forget(m_players.at(other), guid);
    }
    auto const reach = static_cast<std::int32_t>(std::ceil(m_rules.seen / cell_size));
    auto const x = cell_at(player.place.x);
    auto const y = cell_at(player.place.y);
    for (auto i = x - reach; i <= x + reach; ++i)
        for (auto j = y - reach; j <= y + reach; ++j)
        {
            auto const cell = m_cells.find(cell_of(player.place.map, i, j));
            if (cell == m_cells.end())
                continue;
            for (auto const other : cell->second)
            {
                auto& near = m_players.at(other);
                if (other == guid || player.seen.contains(other) || !within(near.place, player.place, m_rules.seen))
                    continue;
                player.seen.insert(other);
                player.appeared.push_back(other);
                near.seen.insert(guid);
                near.appeared.push_back(guid);
            }
        }
}

void World::tell_sights(Player& player)
{
    if (player.gone.empty() && player.appeared.empty())
        return;
    auto const gone = std::exchange(player.gone, {});
    auto const appeared = std::exchange(player.appeared, {});
    std::size_t told = 0;
    in_version(m_version, [&]<Expansion E>() {
        do
        {
            auto const now = std::min(creations_per_update, appeared.size() - told);
            bool const with_gone = told == 0 && !gone.empty();
            Bytes body;
            client::write_update_head<E>(body, static_cast<std::uint32_t>(now + (with_gone ? 1 : 0)));
            if (with_gone)
                client::write_out_of_range_block<E>(body, gone);
            for (std::size_t i = 0; i < now; ++i)
            {
                auto const& other = m_players.at(appeared[told + i]);
                client::write_create_player_block<E>(body, other.character.identity.guid, motion_now(other), client::Movement{}.speeds);
                client::write_values(body, other.fields.all(false));
            }
            told += now;
            send(player, Opcode::SMSG_UPDATE_OBJECT, body);
        } while (told < appeared.size());
    });
}

void World::tell_fields()
{
    for (auto& one : m_players)
    {
        auto const guid = one.first;
        auto& player = one.second;
        if (!player.fields.changed())
            continue;
        auto const write = [&](bool mine) {
            Bytes body;
            in_version(m_version, [&]<Expansion E>() { client::write_values_head<E>(body, guid); });
            client::write_values(body, player.fields.changes(mine));
            return body;
        };
        send(player, Opcode::SMSG_UPDATE_OBJECT, write(true));
        if (player.fields.changed_for_others())
            send(watchers(player, false), Opcode::SMSG_UPDATE_OBJECT, write(false));
        player.fields.told();
    }
}

void World::ask_clock(Player& player)
{
    auto& sync = player.sync;
    sync.next = m_now + (sync.counter == 0 ? 5s : 10s);
    if (!client::present(Opcode::SMSG_TIME_SYNC_REQ))
        return;
    if (sync.asked.size() >= 8)
        sync.asked.erase(sync.asked.begin());
    sync.asked[sync.counter] = now_ms();
    send(player, Opcode::SMSG_TIME_SYNC_REQ, client::write_time_sync_request(sync.counter++));
}

// --- Leaving ---

void World::on_logout(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    namespace f = client::move_flag;
    if ((player.motion.flags & (f::falling | f::falling_far)) != 0)
        return send(player, Opcode::SMSG_LOGOUT_RESPONSE, client::write_logout_response(1, false)); // not in the air
    bool const at_once = player.account.security >= game_master;
    send(player, Opcode::SMSG_LOGOUT_RESPONSE, client::write_logout_response(0, at_once));
    if (at_once)
        player.leaves = m_now;
    if (player.leaves)
        return;
    player.leaves = m_now + m_rules.logout;
    if (stand_state(player) == 0 && (player.motion.flags & (f::in_motion | f::swimming)) == 0)
        stand(player, 1);
    send(player, Opcode::SMSG_STANDSTATE_UPDATE, client::write_stand_state_update(stand_state(player)));
    order_root(player, true);
    player.fields.set(Field::UNIT_FIELD_FLAGS, player.fields.get(Field::UNIT_FIELD_FLAGS) | frozen);
    if (client::since(Expansion::tbc))
        player.fields.set(Field::PLAYER_FIELD_BYTES, player.fields.get(Field::PLAYER_FIELD_BYTES) | logging_out);
}

void World::on_logout_cancel(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    if (std::exchange(player.leaves, std::nullopt))
    {
        order_root(player, false);
        stand(player, 0);
        send(player, Opcode::SMSG_STANDSTATE_UPDATE, client::write_stand_state_update(0));
        player.fields.set(Field::UNIT_FIELD_FLAGS, player.fields.get(Field::UNIT_FIELD_FLAGS) & ~frozen);
        if (client::since(Expansion::tbc))
            player.fields.set(Field::PLAYER_FIELD_BYTES, player.fields.get(Field::PLAYER_FIELD_BYTES) & ~logging_out);
    }
    send(player, Opcode::SMSG_LOGOUT_CANCEL_ACK, {});
}

// --- Questions ---

void World::on_name(Player& player, std::span<const std::uint8_t> body)
{
    auto const guid = client::read_name_query(body);
    if (!guid || *guid > link::limits::max_character)
        return;
    auto const known = m_names.find(static_cast<Guid>(*guid));
    if (known == m_names.end())
    {
        // A friend that is not there, a member of its guild. Its client waits for the name, and the whole list with it.
        if (*guid == 0 || !m_handlers.who_is || (m_questions.size() >= max_questions && !m_questions.contains(static_cast<Guid>(*guid))))
            return;
        if (auto& askers = m_questions[static_cast<Guid>(*guid)]; askers.insert(player.character.identity.guid).second && askers.size() == 1)
            m_handlers.who_is(static_cast<Guid>(*guid));
        return;
    }
    auto const& who = known->second;
    if (auto const answer = client::write_name_query_response(
            {.guid = *guid, .name = who.name, .race = who.race, .gender = who.gender, .class_id = who.class_id, .declined_names = who.declined_names}))
        send(player, Opcode::SMSG_NAME_QUERY_RESPONSE, *answer);
}

void World::named(client::NameAnswer const& who)
{
    auto const at = m_questions.find(static_cast<Guid>(who.guid));
    if (at == m_questions.end())
        return;
    VersionOf const scope{m_version};
    std::vector<std::uint64_t> to;
    for (auto const asker : at->second)
        if (auto const player = m_players.find(asker); player != m_players.end())
            to.push_back(player->second.session);
    m_questions.erase(at);
    if (auto const answer = client::write_name_query_response(who))
        send(to, Opcode::SMSG_NAME_QUERY_RESPONSE, *answer);
}

void World::renamed(Guid guid)
{
    if (!m_players.contains(guid))
        m_names.erase(guid);
}

void World::on_played(Player& player, std::span<const std::uint8_t> body)
{
    auto const show = client::read_played_time(body);
    auto const here = whole_seconds(m_now - player.entered);
    auto const& progress = player.character.progress;
    if (show)
        send(player, Opcode::SMSG_PLAYED_TIME,
            client::write_played_time(static_cast<std::uint32_t>(progress.played_total) + here, static_cast<std::uint32_t>(progress.played_level) + here, *show));
}

void World::on_time(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    auto const now = std::chrono::system_clock::now();
    auto const day = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()) % 24h;
    send(player, Opcode::SMSG_QUERY_TIME_RESPONSE, client::write_query_time_response(now, static_cast<std::uint32_t>((24h - day).count())));
}

void World::on_mail_time(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    send(player, Opcode::MSG_QUERY_NEXT_MAIL_TIME, client::write_next_mail_time(false));
}

void World::on_zone(Player& player, std::span<const std::uint8_t> body)
{
    constexpr std::uint32_t last_zone = 0xFFFF; // of the client's
    auto const zone = client::read_zone_update(body);
    if (!zone || *zone == 0 || *zone > last_zone || *zone == player.zone)
        return;
    player.zone = *zone;
    tell_zone(player.place.map, player.zone, [this, &player](Opcode opcode, Bytes const& told) { send(player, opcode, told); });
    changed(player);
}

void World::on_raids(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    send(player, Opcode::SMSG_RAID_INSTANCE_INFO, client::write_raid_instance_info_none());
}

void World::on_ticket(Player& player, std::span<const std::uint8_t> /*empty*/)
{
    send(player, Opcode::SMSG_GMTICKET_GETTICKET, client::write_gm_ticket_none());
}

} // namespace cm::map
