// SPDX-License-Identifier: MIT
#include "social/lfg/DungeonFinder.h"

#include <algorithm>
#include <array>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;
using gamedata::DungeonSet;
using gamedata::Dungeons;
using msg::DungeonEventKind;
using msg::DungeonJoin;
using msg::DungeonNotice;
using msg::DungeonProposalState;
using msg::DungeonVerb;

namespace
{

constexpr int tries_for_one = 3; // to bring somebody into the party: it may be leaving its group

msg::DungeonEvent event_of(DungeonEventKind kind)
{
    msg::DungeonEvent out;
    out.kind = kind;
    return out;
}

bool in_battle(Player const& player)
{
    return player.facts.map_type == msg::MapType::battleground || player.facts.map_type == msg::MapType::arena;
}

std::uint32_t seconds(Clock::duration time)
{
    return static_cast<std::uint32_t>(std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::seconds>(time).count()));
}

} // namespace

DungeonFinder::DungeonFinder(Distributor& distributor, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
    FinderLimits limits, std::uint32_t seed)
    : m_distributor(distributor), m_presence(presence), m_rules(rules), m_people(people), m_mirrors(mirrors), m_limits(limits), m_random(seed), m_queue(limits.queue),
      // Above those of the service before this one: it did not make one a second all along.
      m_next_proposal(static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()))
{
}

void DungeonFinder::set_dungeons(std::shared_ptr<gamedata::Dungeons const> dungeons)
{
    // Another table: what the entries hold are places in the one before.
    while (!m_proposals.empty())
        fail(m_proposals.begin()->first, {}, Status::left);
    while (!m_entries.empty())
        out(m_entries.begin()->first, Status::left);
    m_dungeons = std::move(dungeons);
}

// --- What is sent ---

void DungeonFinder::send(Event const& event, Guid to)
{
    if (auto const* const player = m_presence.find(to))
        m_distributor.deliver(Level::group, event, player->route);
}

void DungeonFinder::send(Event const& event, Entry const& to)
{
    std::vector<msg::Route> routes;
    for (auto const& member : to.members)
        if (auto const* const player = m_presence.find(member.guid))
            routes.push_back(player->route);
    if (!routes.empty())
        m_distributor.deliver(Level::group, event, routes);
}

void DungeonFinder::notice(DungeonNotice what, std::span<const Guid> to)
{
    auto event = event_of(DungeonEventKind::notice);
    event.notice = what;
    for (auto const guid : to)
        send(event, guid);
}

DungeonFinder::Event DungeonFinder::status_event(Entry const& entry, Status status)
{
    auto event = event_of(DungeonEventKind::status);
    event.status = status;
    event.slots = entry.slots;
    event.queued = entry.state == State::queued;
    event.proposed = entry.state == State::proposed;
    return event;
}

DungeonFinder::Entry* DungeonFinder::entry_of(Guid guid)
{
    auto const it = m_of.find(guid);
    return it == m_of.end() ? nullptr : &m_entries.at(it->second);
}

msg::DungeonClosed DungeonFinder::closed_to(Player const& player) const
{
    msg::DungeonClosed out{.character = player.guid, .dungeons = {}};
    for (auto const& one : m_dungeons->all())
        if (auto const why = Dungeons::lock(one, player.facts.level); why != Dungeons::Lock::none && out.dungeons.size() < msg::max_dungeon_slots)
            out.dungeons.push_back({one.slot(), static_cast<std::uint32_t>(why)});
    return out;
}

// --- What a player asks ---

void DungeonFinder::command(Player const& asker, msg::DungeonCommand const& command, Clock::time_point now)
{
    m_now = now;
    if (m_rules.expansion != link::Expansion::wotlk)
        return;
    switch (command.verb)
    {
    case DungeonVerb::join: return join(asker, command);
    case DungeonVerb::leave: return leave(asker);
    case DungeonVerb::roles: return roles(asker, command.roles);
    case DungeonVerb::answer: return answer(asker, command.proposal, command.accept);
    case DungeonVerb::vote: return vote(asker, command.accept);
    case DungeonVerb::status: return tell_status(asker);
    case DungeonVerb::player_info: return tell_info(asker);
    case DungeonVerb::party_info: return tell_party_info(asker);
    case DungeonVerb::enter: return notice(DungeonNotice::not_open, std::array{asker.guid});
    }
}

void DungeonFinder::unavailable(msg::Route const& to, DungeonVerb verb)
{
    if (verb != DungeonVerb::join)
        return;
    auto event = event_of(DungeonEventKind::join);
    event.join = DungeonJoin::unavailable;
    m_distributor.deliver(Level::group, event, to);
    event = event_of(DungeonEventKind::status);
    event.status = Status::join_failed;
    m_distributor.deliver(Level::group, event, to);
}

void DungeonFinder::refuse(Player const& asker, DungeonJoin why, std::vector<msg::DungeonClosed> closed)
{
    ++m_counters.refused;
    auto event = event_of(DungeonEventKind::join);
    event.join = why;
    event.closed = std::move(closed);
    send(event, asker.guid);
    // Its client believes that it waits. One whose group does wait is told so again.
    if (auto const* const entry = entry_of(asker.guid))
        return send(status_event(*entry, Status::now), asker.guid);
    event = event_of(DungeonEventKind::status);
    event.status = Status::join_failed;
    send(event, asker.guid);
}

void DungeonFinder::join(Player const& asker, msg::DungeonCommand const& command)
{
    if (!m_dungeons)
        return refuse(asker, DungeonJoin::no_data);
    auto const* const group = m_mirrors.group_of(asker.guid);
    if (group != nullptr && group->leader != asker.guid)
        return refuse(asker, DungeonJoin::not_leader);
    if (auto const* const before = entry_of(asker.guid))
    {
        if (before->state == State::proposed)
            return; // it has something to answer first
        withdraw(*before, before->state == State::checking ? Status::check_aborted : Status::left);
    }
    if (m_making.contains(asker.guid))
        return;

    Entry entry;
    entry.group = group != nullptr ? group->id : 0;
    entry.members.push_back({asker.guid, static_cast<std::uint8_t>(command.roles & roles_of_class(asker.facts.class_id)), true});
    std::vector<Player const*> players{&asker};
    Party const* party = nullptr;
    if (group != nullptr)
    {
        if (group->raid || group->members.size() > dungeon_party)
            return refuse(asker, DungeonJoin::too_many);
        if (auto const it = m_parties.find(group->id); it != m_parties.end() && group->members.size() < dungeon_party)
            party = &it->second;
        for (auto const& member : group->members)
        {
            auto const* const player = m_presence.find(member.character);
            if (player == nullptr)
                return refuse(asker, DungeonJoin::member_away);
            if (player == &asker)
                continue;
            players.push_back(player);
            auto const known = party != nullptr ? party->roles.find(player->guid) : std::map<Guid, std::uint8_t>::const_iterator{};
            entry.members.push_back({player->guid, party != nullptr && known != party->roles.end() ? known->second : std::uint8_t{0}, false});
        }
    }
    if (std::ranges::any_of(players, [](Player const* player) { return in_battle(*player); }))
        return refuse(asker, DungeonJoin::in_battle);
    if ((entry.members.front().roles & dungeon_role::fight) == 0)
        return refuse(asker, DungeonJoin::no_role);

    // One that has lost somebody looks for another for the same dungeon, whatever it asks.
    entry.formed = party != nullptr;
    auto const asked = entry.formed ? std::vector{party->slot} : command.slots;
    if (asked.empty())
        return refuse(asker, DungeonJoin::no_such_dungeon);
    std::vector<std::size_t> places;
    for (auto const slot : asked)
    {
        auto const place = m_dungeons->place_of_slot(slot);
        if (!place)
            return refuse(asker, DungeonJoin::no_such_dungeon);
        auto const type = m_dungeons->all()[*place].type;
        if (type == Dungeons::Type::raid)
            return refuse(asker, std::ranges::all_of(asked, [](std::uint32_t one) { return one >> 24U == static_cast<std::uint32_t>(Dungeons::Type::raid); })
                                     ? DungeonJoin::raids
                                     : DungeonJoin::mixed);
        if (type == Dungeons::Type::random && asked.size() > 1)
            return refuse(asker, DungeonJoin::mixed);
        if (std::ranges::contains(places, *place))
            return refuse(asker, DungeonJoin::no_such_dungeon);
        places.push_back(*place);
    }
    DungeonSet open;
    open.set();
    for (auto const* const player : players)
        open &= m_dungeons->open_to(player->facts.level);
    for (auto const place : places)
        if (auto const its = m_dungeons->stands_for(place) & open; open.test(place) && its.any())
        {
            entry.dungeons |= its;
            entry.slots.push_back(m_dungeons->all()[place].slot());
        }
    if (entry.slots.empty())
    {
        if (group == nullptr)
            return refuse(asker, DungeonJoin::player_closed);
        std::vector<msg::DungeonClosed> closed;
        for (auto const* const player : players)
        {
            auto its = closed_to(*player);
            std::erase_if(its.dungeons, [&](msg::DungeonClosed::Dungeon const& one) { return !std::ranges::contains(asked, one.slot); });
            if (!its.dungeons.empty())
                closed.push_back(std::move(its));
        }
        return refuse(asker, DungeonJoin::party_closed, std::move(closed));
    }

    entry.id = m_next_entry++;
    for (auto const& member : entry.members)
    {
        if (auto const* const other = entry_of(member.guid)) // alone, before it came into the group: it should be out
            withdraw(*other, Status::left, true);
        m_of[member.guid] = entry.id;
    }
    auto& its = m_entries[entry.id] = std::move(entry);
    if (group == nullptr)
    {
        send(event_of(DungeonEventKind::join), asker.guid);
        enqueue(its);
        return send(status_event(its, Status::asked), its);
    }
    its.until = m_now + m_limits.check;
    send(status_event(its, Status::asked), its);
    tell_check(its, Check::going_on, true);
}

void DungeonFinder::leave(Player const& asker)
{
    auto* const entry = entry_of(asker.guid);
    if (entry == nullptr)
        return tell_status(asker);
    withdraw(*entry, Status::left);
}

void DungeonFinder::tell_status(Player const& asker)
{
    auto const* const entry = entry_of(asker.guid);
    if (entry == nullptr)
    {
        auto event = event_of(DungeonEventKind::status);
        event.both = true;
        return send(event, asker.guid);
    }
    auto event = status_event(*entry, Status::now);
    event.both = true;
    send(event, asker.guid);
    // Its client has just come back into the world, and has forgotten what it was asked.
    if (entry->state == State::proposed)
    {
        auto const& proposal = m_proposals.at(entry->proposal);
        if (!std::ranges::find(proposal.players, asker.guid, &Proposal::Player::guid)->answer)
            tell(proposal, DungeonProposalState::asked);
    }
    else if (entry->state == State::checking && !std::ranges::find(entry->members, asker.guid, &Member::guid)->answered)
        tell_check(*entry, Check::going_on);
}

void DungeonFinder::tell_info(Player const& asker)
{
    auto event = event_of(DungeonEventKind::player_info);
    if (m_dungeons)
    {
        event.closed.push_back(closed_to(asker));
        for (auto const& one : m_dungeons->all())
            if (one.type == Dungeons::Type::random && Dungeons::lock(one, asker.facts.level) == Dungeons::Lock::none)
                event.slots.push_back(one.slot());
    }
    send(event, asker.guid);
}

void DungeonFinder::tell_party_info(Player const& asker)
{
    auto const* const group = m_mirrors.group_of(asker.guid);
    if (group == nullptr || !m_dungeons)
        return;
    auto event = event_of(DungeonEventKind::party_info);
    for (auto const& member : group->members)
        if (auto const* const player = member.character != asker.guid && event.closed.size() < msg::max_dungeon_party ? m_presence.find(member.character) : nullptr)
            event.closed.push_back(closed_to(*player));
    send(event, asker.guid);
}

// --- The check of the roles ---

void DungeonFinder::tell_check(Entry const& entry, Check state, bool begins)
{
    auto event = event_of(DungeonEventKind::check);
    event.check = state;
    event.begins = begins;
    event.slots = entry.slots;
    for (auto const& member : entry.members)
    {
        auto const* const player = m_presence.find(member.guid);
        event.members.push_back({member.guid, member.answered, member.roles, player != nullptr ? player->facts.level : std::uint8_t{0}});
    }
    send(event, entry);
}

void DungeonFinder::roles(Player const& asker, std::uint8_t roles)
{
    auto* const entry = entry_of(asker.guid);
    if (entry == nullptr || entry->state != State::checking)
        return;
    auto& its = *std::ranges::find(entry->members, asker.guid, &Member::guid);
    if (its.answered)
        return; // once: each answer is a line in the chat of them all
    its.roles = roles & roles_of_class(asker.facts.class_id);
    if ((its.roles & dungeon_role::fight) == 0)
        its.roles = 0;
    its.answered = true;
    auto event = event_of(DungeonEventKind::chosen);
    event.members.push_back({its.guid, its.roles != 0, its.roles, asker.facts.level});
    send(event, *entry);
    if (its.roles == 0)
        return end_check(*entry, Check::refused);
    look_at_check(*entry);
}

void DungeonFinder::look_at_check(Entry& entry)
{
    if (!std::ranges::all_of(entry.members, &Member::answered))
        return tell_check(entry, Check::going_on);
    std::vector<std::uint8_t> would_play;
    for (auto const& member : entry.members)
        would_play.push_back(member.roles);
    std::array<std::uint8_t, dungeon_party> shared{};
    if (!share_out(would_play, shared))
        return end_check(entry, Check::wrong_roles);
    tell_check(entry, Check::done);
    enqueue(entry);
    send(status_event(entry, Status::waits), entry);
}

void DungeonFinder::end_check(Entry& entry, Check why)
{
    ++m_counters.refused;
    tell_check(entry, why);
    auto event = event_of(DungeonEventKind::join); // to who asked
    event.join = DungeonJoin::check_failed;
    event.check = why;
    send(event, entry.members.front().guid);
    out(entry.id, Status::join_failed);
}

// --- The queue ---

void DungeonFinder::enqueue(Entry& entry)
{
    if (entry.since == Clock::time_point{})
    {
        entry.since = m_now;
        ++m_counters.joined;
    }
    entry.state = State::queued;
    entry.proposal = 0;
    QueueEntry waiting;
    waiting.id = entry.id;
    waiting.dungeons = entry.dungeons;
    waiting.formed = entry.formed;
    waiting.slot = entry.slots.front() & 0xFFFFFFU;
    waiting.since = entry.since;
    std::vector<Player const*> mine;
    for (auto const& member : entry.members)
    {
        waiting.members.push_back({member.guid, member.roles});
        if (auto const* const player = m_presence.find(member.guid))
        {
            mine.push_back(player);
            waiting.side = m_rules.share(Together::group) ? std::uint8_t{0} : static_cast<std::uint8_t>(player->facts.faction);
        }
    }
    std::vector<EntryId> apart;
    m_queue.each([&](QueueEntry const& other) {
        for (auto const& member : other.members)
            if (auto const* const player = m_presence.find(member.guid);
                player != nullptr && std::ranges::any_of(mine, [&](Player const* one) { return m_people.ignores(one->guid, *player) || m_people.ignores(player->guid, *one); }))
                return apart.push_back(other.id);
    });
    m_queue.add(std::move(waiting), apart);
    m_to_search = true;
}

void DungeonFinder::out(EntryId id, Status why, bool both)
{
    auto const it = m_entries.find(id);
    if (it == m_entries.end())
        return;
    (void)m_queue.take(id);
    auto event = event_of(DungeonEventKind::status);
    event.status = why;
    event.both = both;
    send(event, it->second);
    for (auto const& member : it->second.members)
        m_of.erase(member.guid);
    m_entries.erase(it);
}

void DungeonFinder::withdraw(Entry const& entry, Status why, bool both)
{
    if (entry.state == State::proposed)
        return fail(entry.proposal, {entry.id}, why, both);
    if (entry.state == State::checking)
        tell_check(entry, Check::aborted);
    out(entry.id, why, both);
}

void DungeonFinder::search()
{
    if (!m_to_search || m_now < m_next_search)
        return;
    m_next_search = m_now + m_limits.search;
    m_to_search = false;
    while (auto const party = m_queue.find_party())
        propose(*party);
}

void DungeonFinder::tell_times()
{
    if (m_now < m_next_times)
        return;
    m_next_times = m_now + m_limits.times;
    if (m_queue.size() == 0)
        return;
    auto const needs = m_queue.needs();
    m_queue.each([&](QueueEntry const& entry) {
        auto event = event_of(DungeonEventKind::waits);
        auto const& needed = needs.at(entry.id);
        event.waits.dungeon = entry.slot;
        event.waits.tanks_needed = needed.tanks;
        event.waits.healers_needed = needed.healers;
        event.waits.damage_needed = needed.damage;
        event.waits.since = seconds(m_now - entry.since);
        for (auto const& member : entry.members)
        {
            auto const known = m_times.of(entry.slot, member.roles);
            event.waits.mine = known.mine.value_or(msg::DungeonWaits::unknown);
            event.waits.average = known.average.value_or(msg::DungeonWaits::unknown);
            event.waits.tank = known.tank.value_or(msg::DungeonWaits::unknown);
            event.waits.healer = known.healer.value_or(msg::DungeonWaits::unknown);
            event.waits.damage = known.damage.value_or(msg::DungeonWaits::unknown);
            send(event, member.guid);
        }
    });
}

// --- A proposal ---

void DungeonFinder::propose(DungeonParty const& party)
{
    ++m_counters.proposals;
    if (++m_next_proposal == 0)
        ++m_next_proposal;
    auto& proposal = m_proposals[m_next_proposal];
    proposal.id = m_next_proposal;
    proposal.leader = party.leader;
    proposal.until = m_now + m_limits.proposal;
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < party.dungeons.size(); ++i)
        if (party.dungeons.test(i))
            places.push_back(i);
    proposal.dungeon = places.at(std::uniform_int_distribution<std::size_t>{0, places.size() - 1}(m_random));
    for (auto const id : party.entries)
    {
        (void)m_queue.take(id);
        auto& entry = m_entries.at(id);
        entry.state = State::proposed;
        entry.proposal = proposal.id;
        send(status_event(entry, Status::proposed), entry);
    }
    for (auto const& one : party.players) // those of the party made before are there: they are not asked
        proposal.players.push_back({one.guid, one.entry, one.role, m_entries.at(one.entry).formed ? std::optional{true} : std::nullopt});
    tell(proposal, DungeonProposalState::asked);
}

void DungeonFinder::tell(Proposal const& proposal, DungeonProposalState state)
{
    auto const slot = m_dungeons->all().at(proposal.dungeon).slot();
    for (auto const& to : proposal.players)
    {
        auto const& entry = m_entries.at(to.entry);
        auto event = event_of(DungeonEventKind::proposal);
        event.proposal.id = proposal.id;
        // Who asked for a random one is not told which it is yet.
        event.proposal.slot = entry.slots.front() >> 24U == static_cast<std::uint32_t>(Dungeons::Type::random) ? entry.slots.front() : slot;
        event.proposal.state = state;
        event.proposal.silent = entry.formed;
        for (auto const& one : proposal.players)
            event.proposal.players.push_back({.roles = static_cast<std::uint8_t>(one.role | (one.guid == proposal.leader ? dungeon_role::leader : 0)),
                .self = one.guid == to.guid,
                .in_dungeon = m_entries.at(one.entry).formed,
                .same_group = entry.group != 0 && one.entry == to.entry,
                .answered = one.answer.has_value(),
                .accepted = one.answer.value_or(false)});
        send(event, to.guid);
    }
}

void DungeonFinder::answer(Player const& asker, std::uint32_t id, bool accept)
{
    auto const it = m_proposals.find(id);
    if (it == m_proposals.end())
        return;
    auto const its = std::ranges::find(it->second.players, asker.guid, &Proposal::Player::guid);
    if (its == it->second.players.end() || its->answer)
        return;
    its->answer = accept;
    if (!accept)
    {
        ++m_counters.declined;
        return fail(id, {its->entry}, Status::declined);
    }
    tell(it->second, DungeonProposalState::asked);
    if (std::ranges::all_of(it->second.players, [](Proposal::Player const& one) { return one.answer.has_value(); }))
        succeed(id);
}

void DungeonFinder::fail(std::uint32_t id, std::set<EntryId> const& because_of, Status why, bool both)
{
    auto const it = m_proposals.find(id);
    if (it == m_proposals.end())
        return;
    auto proposal = std::move(it->second);
    m_proposals.erase(it);
    if (why != Status::declined) // who declined said so; those of its group had nothing to say yet
        for (auto& one : proposal.players)
            if (because_of.contains(one.entry) && !one.answer)
                one.answer = false;
    tell(proposal, DungeonProposalState::failed);
    std::set<EntryId> entries;
    for (auto const& one : proposal.players)
        entries.insert(one.entry);
    for (auto const entry : entries)
        if (because_of.contains(entry))
            out(entry, why, both);
        else
        {
            auto& its = m_entries.at(entry);
            enqueue(its);
            send(status_event(its, Status::waits), its);
        }
}

void DungeonFinder::succeed(std::uint32_t id)
{
    auto const proposal = std::move(m_proposals.at(id));
    m_proposals.erase(id);
    tell(proposal, DungeonProposalState::accepted);
    auto making = std::make_shared<Making>();
    making->party.slot = m_dungeons->all().at(proposal.dungeon).slot();
    making->players.push_back(proposal.leader);
    std::set<EntryId> entries;
    for (auto const& one : proposal.players)
    {
        entries.insert(one.entry);
        making->party.roles[one.guid] = static_cast<std::uint8_t>(one.role | (one.guid == proposal.leader ? dungeon_role::leader : 0));
        if (one.guid != proposal.leader)
            making->players.push_back(one.guid);
        auto const& entry = m_entries.at(one.entry);
        if (!entry.formed)
            m_times.add(entry.slots.front() & 0xFFFFFFU, one.role, seconds(m_now - entry.since));
    }
    for (auto const entry : entries)
    {
        auto const members = m_entries.at(entry).members;
        bool const formed = m_entries.at(entry).formed;
        out(entry, Status::found); // first: the window of the proposal closes as a success at this one alone
        if (formed)
            continue;
        auto event = event_of(DungeonEventKind::status);
        event.status = Status::left;
        event.both = true;
        for (auto const& member : members)
            send(event, member.guid);
    }
    for (auto const guid : making->players)
        m_making[guid] = making;
    if (auto const* const group = m_mirrors.group_of(proposal.leader))
        making->group = group->id;
    make(making);
}

void DungeonFinder::make(std::shared_ptr<Making> const& making)
{
    auto& its = *making;
    // Who leads may have gone, before there was a group.
    while (its.group == 0 && its.players.size() > 1 && m_presence.find(its.players.front()) == nullptr)
        its.players.erase(its.players.begin());
    for (; its.next < its.players.size(); ++its.next, its.tries = 0)
    {
        auto const guid = its.players[its.next];
        auto const* const group = m_mirrors.group_of(guid);
        if (group != nullptr && group->id == its.group)
            its.in.insert(guid);
        if (its.in.contains(guid) || m_presence.find(guid) == nullptr || its.tries++ >= tries_for_one)
            continue;
        msg::GroupEdit edit;
        if (group != nullptr)
        {
            edit.op = msg::GroupOp::leave;
            edit.group = group->id;
            edit.actor = guid;
        }
        else
        {
            edit.op = its.group == 0 ? msg::GroupOp::create : msg::GroupOp::join;
            edit.group = its.group;
            edit.actor = its.group == 0 ? its.players.front() : 0;
            edit.target = guid;
        }
        return m_store(edit, [this, making, guid, leaves = group != nullptr](msg::GroupCode code, GroupId id) {
            if (code == msg::GroupCode::unavailable)
                return asked_all(*making);
            if (code == msg::GroupCode::ok && !leaves)
            {
                making->group = id;
                making->in.insert(guid);
            }
            make(making);
        });
    }
    asked_all(its);
}

void DungeonFinder::asked_all(Making& making)
{
    if (making.group != 0)
        making.in.insert(making.players.front());
    making.until = m_now + m_limits.mirror;
}

void DungeonFinder::look_at_making()
{
    std::set<std::shared_ptr<Making>> all;
    for (auto const& [guid, making] : m_making)
        if (making->until)
            all.insert(making);
    for (auto const& making : all)
    {
        auto const* const group = m_mirrors.group(making->group);
        bool const there = group != nullptr && std::ranges::all_of(making->in, [&](Guid guid) { return group->member(guid) != nullptr; });
        if (there || making->in.empty() || *making->until <= m_now)
            made(making, making->in.size() == dungeon_party);
    }
}

void DungeonFinder::made(std::shared_ptr<Making> const& making, bool whole)
{
    for (auto const guid : making->players)
        m_making.erase(guid);
    auto const* const group = m_mirrors.group(making->group);
    if (group == nullptr)
    {
        ++m_counters.not_made;
        return notice(DungeonNotice::not_made, making->players);
    }
    ++(whole ? m_counters.parties : m_counters.not_made);
    std::vector<Guid> there;
    for (auto const guid : making->players)
        if (group->member(guid) != nullptr)
            there.push_back(guid);
        else
            making->party.roles.erase(guid);
    m_parties[group->id] = making->party;
    m_list_again(group->id);
    msg::GroupEdit loot;
    loot.op = msg::GroupOp::loot;
    loot.group = group->id;
    loot.version = group->version;
    loot.actor = group->leader;
    loot.loot_method = msg::LootMethod::need_before_greed;
    m_store(loot, [](msg::GroupCode, GroupId) {}); // if not, its leader sees to it
    if (!whole)
        notice(DungeonNotice::not_made, making->players);
    notice(DungeonNotice::not_open, there);
}

void DungeonFinder::complete(msg::GroupView& view) const
{
    if (view.raid)
        return;
    Party const* party = nullptr;
    if (auto const it = m_parties.find(view.group); it != m_parties.end())
        party = &it->second;
    else if (auto const making = m_making.find(view.leader); making != m_making.end() && (making->second->group == 0 || making->second->group == view.group))
        party = &making->second->party;
    if (party == nullptr)
        return;
    view.dungeon = party->slot;
    for (auto& member : view.members)
        if (auto const role = party->roles.find(member.character); role != party->roles.end())
            member.dungeon_roles = role->second;
}

// --- A vote ---

bool DungeonFinder::vote_on(Player const& asker, GroupState const& group, Guid victim, std::string const& why)
{
    if (!m_parties.contains(group.id) || group.members.size() < 3 || victim == asker.guid || group.member(victim) == nullptr)
        return false;
    if (m_votes.contains(group.id))
        return true; // one at a time
    ++m_counters.votes;
    auto& vote = m_votes[group.id];
    vote.victim = victim;
    vote.why = why;
    vote.needed = static_cast<std::uint32_t>(group.members.size() / 2 + 1);
    vote.until = m_now + m_limits.vote;
    vote.votes[asker.guid] = true;
    if (m_presence.find(victim) != nullptr)
        vote.votes[victim] = false;
    look_at_vote(group.id);
    return true;
}

void DungeonFinder::vote(Player const& asker, bool agrees)
{
    auto const* const group = m_mirrors.group_of(asker.guid);
    auto const it = group != nullptr ? m_votes.find(group->id) : m_votes.end();
    if (it != m_votes.end() && it->second.votes.try_emplace(asker.guid, agrees).second)
        look_at_vote(group->id);
}

void DungeonFinder::tell(GroupId id, Vote const& vote, bool going_on)
{
    auto const* const group = m_mirrors.group(id);
    if (group == nullptr)
        return;
    auto event = event_of(DungeonEventKind::vote);
    event.vote.going_on = going_on;
    event.vote.victim = vote.victim;
    event.vote.votes = static_cast<std::uint32_t>(vote.votes.size());
    event.vote.agree = static_cast<std::uint32_t>(std::ranges::count_if(vote.votes, [](auto const& one) { return one.second; }));
    event.vote.seconds = seconds(vote.until - m_now);
    event.vote.needed = vote.needed;
    event.vote.reason = vote.why;
    for (auto const& member : group->members)
    {
        auto const its = vote.votes.find(member.character);
        event.vote.voted = its != vote.votes.end();
        event.vote.agrees = event.vote.voted && its->second;
        send(event, member.character);
    }
}

void DungeonFinder::look_at_vote(GroupId id)
{
    auto const it = m_votes.find(id);
    if (it == m_votes.end())
        return;
    auto const* const group = m_mirrors.group(id);
    auto const vote = it->second;
    if (group == nullptr || group->member(vote.victim) == nullptr)
    {
        m_votes.erase(it);
        return tell(id, vote, false);
    }
    auto const agree = std::ranges::count_if(vote.votes, [](auto const& one) { return one.second; });
    auto const left = std::ranges::count_if(
        group->members, [&](msg::GroupMember const& member) { return !vote.votes.contains(member.character) && m_presence.find(member.character) != nullptr; });
    bool const passed = agree >= vote.needed;
    bool const over = passed || agree + left < vote.needed || vote.until <= m_now;
    if (over)
        m_votes.erase(it);
    tell(id, vote, !over);
    if (passed)
        put_out(id, vote.victim);
}

void DungeonFinder::put_out(GroupId id, Guid victim)
{
    auto const* const group = m_mirrors.group(id);
    if (group == nullptr || !m_store)
        return;
    msg::GroupEdit edit;
    edit.group = id;
    edit.version = group->version;
    if (group->leader == victim)
    {
        // Another leads first: who leads is not put out.
        auto const next = std::ranges::find_if(
            group->members, [&](msg::GroupMember const& member) { return member.character != victim && m_presence.find(member.character) != nullptr; });
        if (next == group->members.end())
            return;
        edit.op = msg::GroupOp::set_leader;
        edit.target = next->character;
        return m_store(edit, [this, id, victim](msg::GroupCode code, GroupId) {
            if (auto const* const after = m_mirrors.group(id); code == msg::GroupCode::ok && after != nullptr && after->leader != victim)
                put_out(id, victim);
        });
    }
    ++m_counters.put_out;
    edit.op = msg::GroupOp::remove;
    edit.actor = group->leader;
    edit.target = victim;
    if (auto const party = m_parties.find(id); party != m_parties.end())
    {
        auto event = event_of(DungeonEventKind::look_again);
        event.slots.push_back(party->second.slot);
        send(event, group->leader);
    }
    m_store(edit, [](msg::GroupCode, GroupId) {});
}

// --- Who comes and goes ---

void DungeonFinder::leaving(std::span<const Guid> guids, Clock::time_point now)
{
    m_now = now;
    for (auto const guid : guids)
    {
        if (auto* const entry = entry_of(guid))
        {
            auto const why = entry->group != 0 ? Status::member_offline : Status::left;
            if (entry->state == State::checking)
                end_check(*entry, Check::aborted);
            else
                withdraw(*entry, why);
        }
        if (auto const* const group = m_mirrors.group_of(guid))
            look_at_vote(group->id);
    }
}

void DungeonFinder::changed(GroupState const* before, GroupState const* after)
{
    std::set<Guid> gone;
    std::set<Guid> come;
    if (before != nullptr)
        for (auto const& member : before->members)
            if (after == nullptr || after->member(member.character) == nullptr)
                gone.insert(member.character);
    if (after != nullptr)
        for (auto const& member : after->members)
            if (before == nullptr || before->member(member.character) == nullptr)
                come.insert(member.character);
    auto const id = before != nullptr ? before->id : after != nullptr ? after->id : 0;

    if (auto const party = m_parties.find(id); party != m_parties.end())
    {
        for (auto const guid : gone)
            party->second.roles.erase(guid);
        if (after == nullptr || after->raid)
        {
            m_parties.erase(party);
            m_votes.erase(id);
        }
    }
    for (auto const guid : come) // it waited alone
        if (auto const* const entry = entry_of(guid); entry != nullptr && entry->group == 0)
            withdraw(*entry, Status::left, true);
    auto const its = std::ranges::find_if(m_entries, [id](auto const& one) { return id != 0 && one.second.group == id; });
    if (its != m_entries.end() && (!gone.empty() || !come.empty() || after == nullptr || after->raid))
        lost(its->second, gone, come.empty() && after != nullptr && !after->raid ? after : nullptr);
    if (!gone.empty())
        look_at_vote(id);
}

// `after`: the group it still is; nothing: another one, or none.
void DungeonFinder::lost(Entry& entry, std::set<Guid> const& gone, GroupState const* after)
{
    if (after == nullptr || entry.state == State::proposed || (entry.state == State::queued && !entry.formed))
        return withdraw(entry, Status::left, true);
    auto event = event_of(DungeonEventKind::status);
    event.status = Status::left;
    event.both = true;
    for (auto const guid : gone)
        if (std::erase_if(entry.members, [guid](Member const& one) { return one.guid == guid; }) != 0)
        {
            m_of.erase(guid);
            send(event, guid);
        }
    if (entry.members.empty())
        return out(entry.id, Status::left);
    if (entry.state == State::checking)
        return look_at_check(entry);
    (void)m_queue.take(entry.id);
    enqueue(entry);
}

void DungeonFinder::tick(Clock::time_point now)
{
    m_now = now;
    std::vector<EntryId> late;
    for (auto const& [id, entry] : m_entries)
        if (entry.state == State::checking && entry.until <= now)
            late.push_back(id);
    for (auto const id : late)
        end_check(m_entries.at(id), Check::timed_out);

    std::vector<std::uint32_t> over;
    for (auto const& [id, proposal] : m_proposals)
        if (proposal.until <= now)
            over.push_back(id);
    for (auto const id : over)
    {
        std::set<EntryId> silent;
        for (auto const& one : m_proposals.at(id).players)
            if (!one.answer)
                silent.insert(one.entry);
        ++m_counters.unanswered;
        fail(id, silent, Status::no_answer);
    }

    std::vector<GroupId> votes;
    for (auto const& [id, vote] : m_votes)
        if (vote.until <= now)
            votes.push_back(id);
    for (auto const id : votes)
        look_at_vote(id);

    look_at_making();
    search();
    tell_times();
}

} // namespace cm::social
