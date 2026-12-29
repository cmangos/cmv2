// SPDX-License-Identifier: MIT
// How the players move.
#include "map/World.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/WorldInfo.h"
#include "map/Version.h"

#include <algorithm>
#include <cmath>

namespace cm::map
{

namespace f = client::move_flag;
using client::MovementInfo;
using client::Opcode;
using link::Expansion;
using namespace std::chrono_literals;

namespace
{

constexpr std::uint32_t moves_per_second = 200; // more than any hand can do, or any mouse
constexpr std::int32_t most_ahead_ms = 500;     // of our clock: a client whose clock runs
constexpr std::size_t samples_kept = 6;
constexpr std::size_t orders_kept = 16;
constexpr float cell_size = 64;

std::uint64_t cell_of(std::uint32_t map, float x, float y) noexcept
{
    auto const at = [](float value) { return static_cast<std::uint16_t>(static_cast<std::int32_t>(std::floor(value / cell_size))); };
    return std::uint64_t{map} << 32U | std::uint64_t{at(x)} << 16U | at(y);
}

} // namespace

// Turns over every 49 days: compared by the difference.
std::uint32_t World::now_ms() const
{
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(m_now.time_since_epoch()).count());
}

// As one who comes now must know it: its last movement, on the same clock as those that follow.
MovementInfo World::motion_now(Player const& player) const
{
    auto out = player.motion;
    out.time = player.told_ms + static_cast<std::uint32_t>(std::max(static_cast<std::int32_t>(now_ms() - player.told_ms), 0));
    if (!player.moved)
        out.flags = 0;
    return out;
}

void World::on_move(Player& player, std::span<const std::uint8_t> body)
{
    MovementInfo info;
    if (read_move(player, body, info))
        move(player, info, m_moves.at(m_number), true);
}

void World::on_move_untold(Player& player, std::span<const std::uint8_t> body)
{
    MovementInfo info;
    if (read_move(player, body, info))
        move(player, info, m_moves.at(m_number), false);
}

bool World::read_move(Player& player, std::span<const std::uint8_t> body, MovementInfo& out)
{
    auto const second = std::chrono::duration_cast<std::chrono::seconds>(m_now.time_since_epoch()).count();
    if (std::exchange(player.second, second) != second)
        player.moves = 0;
    if (++player.moves > moves_per_second)
    {
        if (player.moves == moves_per_second + 1)
            m_handlers.flooded(player.character.identity.guid, "too many movements");
        return false;
    }
    auto const read = client::read_client_movement(body);
    // 3.3.5a says whom it moves: nobody else than itself here.
    if (!read || (client::since(Expansion::wotlk) ? read->guid != player.character.identity.guid : read->guid != 0))
        return false;
    if (player.rooted && player.pending.empty())
        return false; // it said it stands
    out = read->movement;
    return true;
}

void World::move(Player& player, MovementInfo info, Opcode told, bool relayed)
{
    if (player.moved && static_cast<std::int32_t>(info.time - player.motion.time) < 0)
        return; // older than the last one
    // Nothing carries anyone here.
    info.flags &= ~f::on_transport;
    info.transport = {};

    auto& place = player.place;
    place.x = info.x;
    place.y = info.y;
    place.z = info.z;
    place.orientation = info.orientation;
    if ((info.flags & (f::falling | f::falling_far)) == 0)
        player.ground = place;
    if (auto const cell = cell_of(place.map, place.x, place.y); cell != player.cell)
    {
        auto const guid = player.character.identity.guid;
        auto const before = m_cells.find(player.cell);
        before->second.erase(guid);
        if (before->second.empty())
            m_cells.erase(before);
        m_cells[cell].insert(guid);
        player.cell = cell;
    }
    // Up from its seat, and no more dancing.
    constexpr auto steps = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::ascending | f::descending;
    if ((info.flags & steps) != 0)
    {
        stand(player, 0);
        player.fields.set(client::Field::UNIT_NPC_EMOTESTATE, 0);
    }

    // Its time on our clock. The difference is taken again only when it stood: changed on its way, its others would see it jump.
    auto const now = now_ms();
    if (!player.moved || player.still)
    {
        auto const& samples = player.sync.samples;
        auto const best = std::ranges::min_element(samples, {}, &Sync::Sample::round_trip);
        player.delta = best != samples.end() ? best->delta : now - info.time;
    }
    auto time = info.time + player.delta;
    if (static_cast<std::int32_t>(time - now) > most_ahead_ms)
        time = now;
    if (static_cast<std::int32_t>(time - player.told_ms) <= 0)
        time = player.told_ms + 1;
    player.motion = info;
    player.moved = true;
    player.told_ms = time;
    player.moved_at = m_now;
    if (!relayed)
        return;
    player.still = (info.flags & f::in_motion) == 0;
    info.time = time;
    tell_moved(player, info, told);
}

void World::tell_moved(Player& player, MovementInfo info, Opcode opcode)
{
    auto const to = watchers(player, false);
    if (to.empty())
        return;
    Bytes body;
    in_version(m_version, [&]<Expansion E>() { client::write_moved<E>(body, player.character.identity.guid, info); });
    send(to, opcode, body);
}

// It stands where its last movement put it, whatever its client says.
void World::halt(Player& player)
{
    auto info = motion_now(player);
    info.flags = (info.flags & ~(f::in_motion | f::falling_far)) | f::root;
    info.jump_xy_speed = 0;
    player.motion.flags = info.flags;
    player.told_ms = info.time;
    player.still = true;
    tell_moved(player, info, Opcode::MSG_MOVE_ROOT);
}

// What its client did not simulate, a slow image: the others' clients must not play it.
void World::on_time_skipped(Player& player, std::span<const std::uint8_t> body)
{
    auto const skipped = client::read_time_skipped(body);
    if (!skipped || skipped->guid != player.character.identity.guid || !player.moved)
        return;
    // No more than the time that went by.
    auto const room = static_cast<std::int32_t>(now_ms() + static_cast<std::uint32_t>(most_ahead_ms) - player.told_ms);
    if (room <= 0 || skipped->ms == 0)
        return;
    auto const ms = std::min(skipped->ms, static_cast<std::uint32_t>(room));
    player.told_ms += ms;
    auto const to = watchers(player, false);
    if (to.empty())
        return;
    Bytes told;
    client::write_time_skipped_told(told, {.guid = skipped->guid, .ms = ms});
    send(to, Opcode::MSG_MOVE_TIME_SKIPPED, told);
}

void World::on_time_sync(Player& player, std::span<const std::uint8_t> body)
{
    auto const answer = client::read_time_sync_response(body);
    if (!answer)
        return;
    auto& sync = player.sync;
    auto const asked = sync.asked.find(answer->counter);
    if (asked == sync.asked.end())
        return;
    auto const round_trip = now_ms() - asked->second;
    sync.samples.push_back({.round_trip = round_trip, .delta = asked->second + (round_trip / 2) - answer->client_ms});
    if (sync.samples.size() > samples_kept)
        sync.samples.erase(sync.samples.begin());
    sync.asked.erase(asked);
}

// --- Rooted ---

void World::order_root(Player& player, bool root)
{
    player.rooted = root;
    player.rooted_at = m_now;
    if (player.pending.size() >= orders_kept)
        player.pending.erase(player.pending.begin()); // a client that obeys none
    player.pending.push_back({player.orders, root});
    send(player, root ? Opcode::SMSG_FORCE_MOVE_ROOT : Opcode::SMSG_FORCE_MOVE_UNROOT,
        client::write_move_order({.guid = player.character.identity.guid, .counter = player.orders++}));
}

void World::on_root_ack(Player& player, std::span<const std::uint8_t> body)
{
    on_order_ack(player, body, true);
}

void World::on_unroot_ack(Player& player, std::span<const std::uint8_t> body)
{
    on_order_ack(player, body, false);
}

void World::on_order_ack(Player& player, std::span<const std::uint8_t> body, bool root)
{
    auto const ack = client::read_move_order_ack(body);
    if (!ack || ack->guid != player.character.identity.guid)
        return;
    auto const order = std::ranges::find_if(player.pending, [&](Order const& one) { return one.counter == ack->counter && one.root == root; });
    if (order == player.pending.end())
        return;
    player.pending.erase(player.pending.begin(), order + 1); // those before it too
    auto const& said = ack->movement;
    if (!said)
        return root ? halt(player) : void();
    auto info = *said;
    info.flags = root ? (info.flags & ~(f::in_motion | f::falling_far)) | f::root : info.flags & ~f::root;
    auto const seat = stand_state(player);
    move(player, info, root ? Opcode::MSG_MOVE_ROOT : Opcode::MSG_MOVE_UNROOT, true);
    stand(player, seat);
}

} // namespace cm::map
