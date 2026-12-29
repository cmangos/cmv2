// SPDX-License-Identifier: MIT
#include "vault/db/Groups.h"

#include "vault/db/Characters.h"
#include "vault/db/Ids.h"
#include "vault/db/Leases.h"
#include "vault/db/Several.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
namespace bits = link::msg::group_member;
using msg::GroupChange;
using msg::GroupOp;
using msg::GroupResult;
using store::Error;
using Done = cm::expected<void, Error>;

namespace
{

std::int64_t bit(std::uint8_t flags, std::uint8_t which)
{
    return (flags & which) != 0 ? 1 : 0;
}

std::optional<std::int64_t> or_null(std::uint32_t character)
{
    return character != 0 ? std::optional{std::int64_t{character}} : std::nullopt;
}

cm::expected<std::uint32_t, Error> group_of(store::Database& db, std::int64_t character)
{
    return db.scalar_int64("SELECT party_id FROM party_member WHERE character_id = ?", character).transform([](std::optional<std::int64_t> id) {
        return static_cast<std::uint32_t>(id.value_or(0));
    });
}

// A group while it changes: each change is made on what the changes before it left, and remembered to be written, then told.
class Changing
{
public:
    Changing(std::uint8_t realm, msg::GroupMirror group) : m_realm(realm), m_group(std::move(group)) {}

    [[nodiscard]] msg::GroupMirror const& group() const { return m_group; }
    [[nodiscard]] msg::GroupMember const* member(std::uint32_t character) const
    {
        auto const it = std::ranges::find(m_group.members, character, &msg::GroupMember::character);
        return it != m_group.members.end() ? &*it : nullptr;
    }
    [[nodiscard]] std::size_t in_subgroup(std::uint8_t subgroup) const
    {
        return static_cast<std::size_t>(std::ranges::count(m_group.members, subgroup, &msg::GroupMember::subgroup));
    }

    void join(std::uint32_t character, std::string name, std::uint8_t subgroup)
    {
        m_group.members.push_back({character, subgroup, 0, name});
        auto& change = add(GroupChange::joined, character);
        change.subgroup = subgroup;
        change.name = std::move(name);
    }
    void set_member(std::uint32_t character, std::uint8_t subgroup, std::uint8_t flags)
    {
        auto const it = std::ranges::find(m_group.members, character, &msg::GroupMember::character);
        it->subgroup = subgroup;
        it->flags = flags;
        auto& change = add(GroupChange::member, character);
        change.subgroup = subgroup;
        change.flags = flags;
    }
    void rename(std::uint32_t character, std::string const& name)
    {
        std::ranges::find(m_group.members, character, &msg::GroupMember::character)->name = name;
        add(GroupChange::renamed, character).name = name;
    }
    void lead(std::uint32_t character)
    {
        m_group.leader = character;
        add(GroupChange::leader, character);
    }
    void loot(msg::LootMethod method, std::uint8_t threshold, std::uint32_t looter)
    {
        m_group.loot_method = method;
        m_group.loot_threshold = threshold;
        m_group.looter = looter;
        auto& change = add(GroupChange::loot, looter);
        change.loot_method = method;
        change.loot_threshold = threshold;
    }
    void make_raid()
    {
        m_group.raid = true;
        add(GroupChange::raid, 0).raid = true;
    }
    void difficulty(std::uint8_t dungeon, std::uint8_t raid)
    {
        m_group.dungeon_difficulty = dungeon;
        m_group.raid_difficulty = raid;
        auto& change = add(GroupChange::difficulty, 0);
        change.dungeon_difficulty = dungeon;
        change.raid_difficulty = raid;
    }
    // `character`: the one who leaves the other alone; `by`: who put it out. Nobody: it is ended as a whole.
    void disband(std::uint32_t character = 0, std::uint32_t by = 0) { add(GroupChange::disbanded, character).actor = by; }
    // `by`: who put it out; `next`: who leads then, if the leader goes and this one can.
    void leave(std::uint32_t character, std::uint32_t by, std::uint32_t next)
    {
        if (m_group.members.size() <= 2)
            return disband(character, by);
        std::erase_if(m_group.members, [&](msg::GroupMember const& one) { return one.character == character; });
        add(GroupChange::left, character).actor = by;
        if (character == m_group.leader)
            lead(member(next) != nullptr ? next : heir());
        if (character == m_group.looter)
            loot(m_group.loot_method, m_group.loot_threshold, m_group.loot_method == msg::LootMethod::master ? m_group.leader : 0);
    }

    // `created`: it has no row yet.
    [[nodiscard]] Done write(store::Database& db, News& news, bool created = false) &&
    {
        std::int64_t const id = m_group.group;
        if (std::ranges::contains(m_changes, GroupChange::disbanded, &msg::GroupChanged::change))
        {
            if (auto const gone = db.exec("DELETE FROM party_member WHERE party_id = ?", id); !gone)
                return cm::unexpected(gone.error());
            if (auto const gone = db.exec("DELETE FROM party WHERE party_id = ?", id); !gone)
                return cm::unexpected(gone.error());
        }
        else
        {
            if (auto const row = db.upsert("party", "party_id",
                    "realm_id, leader_id, is_raid, loot_method, loot_threshold, looter_id, dungeon_difficulty, raid_difficulty, row_version", id,
                    std::int64_t{m_realm}, m_group.leader, m_group.raid, m_group.loot_method, m_group.loot_threshold, or_null(m_group.looter),
                    m_group.dungeon_difficulty, m_group.raid_difficulty, to_db(m_group.version));
                !row)
                return cm::unexpected(row.error());
            auto order = created ? cm::expected<std::optional<std::int64_t>, Error>{0}
                                 : db.scalar_int64("SELECT MAX(join_order) FROM party_member WHERE party_id = ?", id);
            if (!order)
                return cm::unexpected(order.error());
            auto last = order->value_or(0);
            for (auto const& change : m_changes)
                if (auto const done = write_member(db, change, last); !done)
                    return done;
        }
        std::ranges::move(m_changes, std::back_inserter(news.groups));
        return {};
    }

private:
    msg::GroupChanged& add(GroupChange what, std::uint32_t character)
    {
        auto& change = m_changes.emplace_back();
        change.realm = m_realm;
        change.group = m_group.group;
        change.version = ++m_group.version;
        change.change = what;
        change.character = character;
        return change;
    }
    // The first who joined; an assistant before the others.
    [[nodiscard]] std::uint32_t heir() const
    {
        auto const assistant = std::ranges::find_if(m_group.members, [](msg::GroupMember const& one) { return (one.flags & bits::assistant) != 0; });
        return assistant != m_group.members.end() ? assistant->character : m_group.members.front().character;
    }
    [[nodiscard]] Done write_member(store::Database& db, msg::GroupChanged const& change, std::int64_t& last) const
    {
        std::int64_t const who = change.character;
        cm::expected<int, Error> done = 0;
        switch (change.change)
        {
        case GroupChange::joined:
            done = db.exec("INSERT INTO party_member (character_id, party_id, join_order, subgroup) VALUES (?, ?, ?, ?)", who,
                std::int64_t{change.group}, ++last, change.subgroup);
            break;
        case GroupChange::left: done = db.exec("DELETE FROM party_member WHERE character_id = ?", who); break;
        case GroupChange::member:
            done = db.exec("UPDATE party_member SET subgroup = ?, is_assistant = ?, is_main_tank = ?, is_main_assist = ? WHERE character_id = ?",
                change.subgroup, bit(change.flags, bits::assistant), bit(change.flags, bits::main_tank), bit(change.flags, bits::main_assist), who);
            break;
        case GroupChange::leader:
        case GroupChange::raid:
        case GroupChange::disbanded:
        case GroupChange::loot:
        case GroupChange::difficulty:
        case GroupChange::renamed: break; // in the row of the group, or of the character
        }
        if (!done)
            return cm::unexpected(done.error());
        return {};
    }

    std::uint8_t m_realm;
    msg::GroupMirror m_group;
    std::vector<msg::GroupChanged> m_changes;
};

// Who leads when `leaving` does no more: among those that a map has, an assistant of a raid first, then the first who joined. 0: nobody
// else plays.
cm::expected<std::uint32_t, Error> next_who_plays(store::Database& db, msg::GroupMirror const& group, std::uint32_t leaving)
{
    std::uint32_t out = 0;
    auto const read = store::each_row(
        db.query("SELECT m.character_id, m.is_assistant FROM party_member m JOIN character_lease l ON l.character_id = m.character_id WHERE "
                 "m.party_id = ? AND l.process_id IS NOT NULL AND m.character_id <> ? ORDER BY m.join_order",
            std::int64_t{group.group}, std::int64_t{leaving}),
        [&, assists = false](store::Statement const& row) mutable {
            bool const assistant = group.raid && row.int64(1) != 0;
            if (out != 0 && (assists || !assistant))
                return;
            out = static_cast<std::uint32_t>(row.int64(0));
            assists = assistant;
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// `next`: whom the social service proposes to lead then.
Done leave(store::Database& db, Changing& group, std::uint32_t character, std::uint32_t by = 0, std::uint32_t next = 0)
{
    if (character == group.group().leader && group.member(next) == nullptr)
    {
        auto const found = next_who_plays(db, group.group(), character);
        if (!found)
            return cm::unexpected(found.error());
        next = *found;
    }
    group.leave(character, by, next);
    return {};
}

using Decision = cm::expected<GroupResult, Error>;

// What the leader, or an assistant, does to one of the group, or to all of it. `system`: the social service itself asks.
class Deciding
{
public:
    Deciding(store::Database& db, msg::GroupEdit const& asked, Changing& group)
        : m_db(db), m_asked(asked), m_group(group), m_actor(group.member(asked.actor)), m_target(group.member(asked.target)), m_system(asked.actor == 0),
          m_leads(m_system || asked.actor == group.group().leader),
          m_officer(m_leads || (group.group().raid && m_actor != nullptr && (m_actor->flags & bits::assistant) != 0))
    {
    }

    [[nodiscard]] Decision operator()()
    {
        // The social service itself does no more than this.
        bool const may_be_system = m_asked.op == GroupOp::join || m_asked.op == GroupOp::remove || m_asked.op == GroupOp::set_leader || m_asked.op == GroupOp::disband;
        if (m_actor == nullptr && !(m_system && may_be_system))
            return GroupResult::not_in_group;
        switch (m_asked.op)
        {
        case GroupOp::create:
        case GroupOp::join: return join();
        case GroupOp::leave: return leave(m_db, m_group, m_asked.actor, 0, m_asked.target).transform([] { return GroupResult::ok; });
        case GroupOp::remove: return remove();
        case GroupOp::set_leader: return set_leader();
        case GroupOp::loot: return loot();
        case GroupOp::raid: return raid();
        case GroupOp::subgroup:
        case GroupOp::swap: return move();
        case GroupOp::assistant: return assistant();
        case GroupOp::role: return role();
        case GroupOp::difficulty: return difficulty();
        case GroupOp::disband:
            if (!m_leads)
                return GroupResult::not_leader;
            m_group.disband();
            return GroupResult::ok;
        }
        return GroupResult::invalid;
    }

private:
    [[nodiscard]] Decision join()
    {
        if (!m_officer)
            return GroupResult::not_leader;
        auto const there = name_of(m_db, m_asked.realm, m_asked.target);
        if (!there)
            return cm::unexpected(there.error());
        auto const& name = *there;
        if (!name)
            return GroupResult::target_not_found;
        auto const has_one = group_of(m_db, m_asked.target);
        if (!has_one)
            return cm::unexpected(has_one.error());
        if (*has_one != 0)
            return GroupResult::already_in_group;
        bool const is_raid = m_group.group().raid;
        if (m_group.group().members.size() >= (is_raid ? msg::raid_size : msg::party_size))
            return GroupResult::full;
        std::uint8_t subgroup = 0;
        while (is_raid && m_group.in_subgroup(subgroup) >= msg::subgroup_size)
            ++subgroup; // one has room: it is not full
        m_group.join(m_asked.target, *name, subgroup);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision remove()
    {
        if (!m_officer)
            return GroupResult::not_leader;
        if (m_target == nullptr)
            return who_is_not_there();
        if (m_target == m_actor)
            return GroupResult::invalid;
        if (m_asked.target == m_group.group().leader && !m_system)
            return GroupResult::not_leader;
        return leave(m_db, m_group, m_asked.target, m_asked.actor).transform([] { return GroupResult::ok; });
    }
    [[nodiscard]] Decision set_leader()
    {
        if (!m_leads)
            return GroupResult::not_leader;
        if (m_target == nullptr)
            return who_is_not_there();
        if (m_asked.target == m_group.group().leader)
            return GroupResult::invalid;
        m_group.lead(m_asked.target);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision loot()
    {
        if (!m_leads)
            return GroupResult::not_leader;
        if (m_asked.loot_threshold < msg::min_loot_threshold || m_asked.loot_threshold > msg::max_loot_threshold)
            return GroupResult::invalid;
        auto looter = m_asked.looter;
        if (looter == 0 && m_asked.loot_method == msg::LootMethod::master)
            looter = m_group.group().leader;
        if (looter != 0 && m_group.member(looter) == nullptr)
            return GroupResult::target_not_in_group;
        m_group.loot(m_asked.loot_method, m_asked.loot_threshold, looter);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision raid()
    {
        if (!m_leads)
            return GroupResult::not_leader;
        if (m_group.group().raid)
            return GroupResult::not_raid;
        m_group.make_raid();
        return GroupResult::ok;
    }
    [[nodiscard]] Decision move()
    {
        if (!m_group.group().raid)
            return GroupResult::not_raid;
        if (!m_officer)
            return GroupResult::not_leader;
        if (m_target == nullptr)
            return who_is_not_there();
        auto const target = *m_target;
        if (m_asked.op == GroupOp::subgroup)
        {
            if (target.subgroup == m_asked.subgroup)
                return GroupResult::ok;
            if (m_group.in_subgroup(m_asked.subgroup) >= msg::subgroup_size)
                return GroupResult::subgroup_full;
            m_group.set_member(target.character, m_asked.subgroup, target.flags);
            return GroupResult::ok;
        }
        auto const* const with = m_group.member(m_asked.other);
        if (with == nullptr)
            return GroupResult::target_not_in_group;
        auto const other = *with;
        if (other.character == target.character)
            return GroupResult::invalid;
        if (other.subgroup == target.subgroup)
            return GroupResult::ok;
        m_group.set_member(target.character, other.subgroup, target.flags);
        m_group.set_member(other.character, target.subgroup, other.flags);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision assistant()
    {
        if (!m_group.group().raid)
            return GroupResult::not_raid;
        if (!m_leads)
            return GroupResult::not_leader;
        if (m_target == nullptr)
            return who_is_not_there();
        set_flag(*m_target, bits::assistant, m_asked.on);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision role()
    {
        if (!m_group.group().raid)
            return GroupResult::not_raid;
        if (!m_officer)
            return GroupResult::not_leader;
        if (m_asked.flags != bits::main_tank && m_asked.flags != bits::main_assist)
            return GroupResult::invalid;
        if (m_target == nullptr)
            return who_is_not_there();
        if (m_asked.on) // one member at most has it: who had it has it no more
            for (auto const& one : std::vector{m_group.group().members})
                if (one.character != m_asked.target)
                    set_flag(one, m_asked.flags, false);
        set_flag(*m_target, m_asked.flags, m_asked.on);
        return GroupResult::ok;
    }
    [[nodiscard]] Decision difficulty()
    {
        if (!m_leads)
            return GroupResult::not_leader;
        auto const& group = m_group.group();
        if (m_asked.dungeon_difficulty != group.dungeon_difficulty || m_asked.raid_difficulty != group.raid_difficulty)
            m_group.difficulty(m_asked.dungeon_difficulty, m_asked.raid_difficulty);
        return GroupResult::ok;
    }

    void set_flag(msg::GroupMember const& one, std::uint8_t flag, bool on)
    {
        auto const flags = static_cast<std::uint8_t>(on ? one.flags | flag : one.flags & ~flag);
        if (flags != one.flags)
            m_group.set_member(one.character, one.subgroup, flags);
    }
    [[nodiscard]] Decision who_is_not_there() const
    {
        return name_of(m_db, m_asked.realm, m_asked.target).transform([](std::optional<std::string> const& name) {
            return name ? GroupResult::target_not_in_group : GroupResult::target_not_found;
        });
    }

    store::Database& m_db;
    msg::GroupEdit const& m_asked;
    Changing& m_group;
    msg::GroupMember const* m_actor;
    msg::GroupMember const* m_target;
    bool m_system;
    bool m_leads;
    bool m_officer;
};

cm::expected<msg::GroupEditResult, Error> create(store::Database& db, News& news, msg::GroupEdit const& asked)
{
    auto const refuse = [](GroupResult why) { return msg::GroupEditResult{.result = why, .group = 0, .version = 0}; };
    if (asked.actor == asked.target)
        return refuse(GroupResult::invalid);
    std::array<std::string, 2> names;
    std::array const both{asked.actor, asked.target};
    for (std::size_t i = 0; i < both.size(); ++i)
    {
        auto const there = name_of(db, asked.realm, both[i]);
        if (!there)
            return cm::unexpected(there.error());
        auto const& name = *there;
        if (!name)
            return refuse(i == 0 ? GroupResult::invalid : GroupResult::target_not_found);
        names[i] = *name;
    }
    auto const has_one = group_of(db, asked.target);
    if (!has_one)
        return cm::unexpected(has_one.error());
    if (*has_one != 0)
        return refuse(GroupResult::already_in_group);
    auto const taken = take_ids(db, IdKind::group);
    if (!taken)
        return cm::unexpected(taken.error());
    auto const& id = *taken;
    if (!id)
        return refuse(GroupResult::unavailable);
    msg::GroupMirror empty;
    empty.group = static_cast<std::uint32_t>(*id);
    empty.version = 0;
    empty.leader = asked.actor;
    Changing group{asked.realm, std::move(empty)};
    for (std::size_t i = 0; i < both.size(); ++i)
        group.join(both[i], std::move(names[i]), 0);
    msg::GroupEditResult const out{.result = GroupResult::ok, .group = group.group().group, .version = group.group().version};
    if (auto const written = std::move(group).write(db, news, true); !written)
        return cm::unexpected(written.error());
    return out;
}

// The group a character is in, with its realm; nothing: none.
cm::expected<std::optional<Changing>, Error> group_with(store::Database& db, std::int64_t character)
{
    auto const id = group_of(db, character);
    if (!id)
        return cm::unexpected(id.error());
    if (*id == 0)
        return std::nullopt;
    auto const realm = db.scalar_int64("SELECT realm_id FROM party WHERE party_id = ?", std::int64_t{*id});
    if (!realm)
        return cm::unexpected(realm.error());
    auto found = groups_of(db, realm->value_or(0), std::array{*id});
    if (!found)
        return cm::unexpected(found.error());
    if (found->empty())
        return std::nullopt;
    return Changing{static_cast<std::uint8_t>(realm->value_or(0)), std::move(found->begin()->second)};
}

} // namespace

cm::expected<std::map<std::uint32_t, msg::GroupMirror>, Error> groups_of(
    store::Database& db, std::int64_t realm, std::span<std::uint32_t const> groups)
{
    std::map<std::uint32_t, msg::GroupMirror> out;
    auto read = of_several(db,
        "SELECT party_id, row_version, is_raid, leader_id, loot_method, loot_threshold, looter_id, dungeon_difficulty, raid_difficulty FROM party "
        "WHERE realm_id = ? AND party_id IN ", "", realm, groups, [&](store::Statement const& row) {
            auto const byte = [&](int column) { return static_cast<std::uint8_t>(row.int64(column)); };
            auto& one = out[static_cast<std::uint32_t>(row.int64(0))];
            one.group = static_cast<std::uint32_t>(row.int64(0));
            one.version = from_db(row.int64(1));
            one.raid = row.int64(2) != 0;
            one.leader = static_cast<std::uint32_t>(row.int64(3));
            one.loot_method = static_cast<msg::LootMethod>(row.int64(4));
            one.loot_threshold = byte(5);
            one.looter = static_cast<std::uint32_t>(row.optional_int64(6).value_or(0));
            one.dungeon_difficulty = byte(7);
            one.raid_difficulty = byte(8);
        });
    if (read)
        read = of_several(db,
            "SELECT m.party_id, m.character_id, i.name, m.subgroup, m.is_assistant, m.is_main_tank, m.is_main_assist FROM party_member m JOIN "
            "character_identity i ON i.character_id = m.character_id WHERE i.realm_id = ? AND m.party_id IN ",
            " ORDER BY m.party_id, m.join_order", realm, groups, [&](store::Statement const& row) {
                auto const flag = [&](int column, std::uint8_t which) { return row.int64(column) != 0 ? which : 0; };
                if (auto const it = out.find(static_cast<std::uint32_t>(row.int64(0))); it != out.end())
                    it->second.members.push_back({static_cast<std::uint32_t>(row.int64(1)), static_cast<std::uint8_t>(row.int64(3)),
                        static_cast<std::uint8_t>(flag(4, bits::assistant) | flag(5, bits::main_tank) | flag(6, bits::main_assist)), row.text(2)});
            });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<msg::GroupEditResult, Error> edit_group(store::Database& db, News& news, msg::GroupEdit const& asked)
{
    return store::atomically(db, [&]() -> cm::expected<msg::GroupEditResult, Error> {
        auto id = asked.group;
        auto version = asked.version;
        if (asked.op == GroupOp::create)
        {
            auto const own = group_of(db, asked.actor);
            if (!own)
                return cm::unexpected(own.error());
            if (*own == 0)
                return create(db, news, asked);
            // Another of its invitations was accepted first: this one joins the same group.
            id = *own;
            version = 0;
        }
        else if (version == 0 && asked.op != GroupOp::join && asked.op != GroupOp::leave)
            return msg::GroupEditResult{.result = GroupResult::invalid, .group = id, .version = 0}; // asked again, it could be done twice
        auto found = groups_of(db, asked.realm, std::array{id});
        if (!found)
            return cm::unexpected(found.error());
        if (found->empty())
            return msg::GroupEditResult{.result = GroupResult::not_found, .group = 0, .version = 0};
        Changing group{asked.realm, std::move(found->begin()->second)};
        auto const before = group.group().version;
        if (version != 0 && version != before)
            return msg::GroupEditResult{.result = GroupResult::version_conflict, .group = id, .version = before};
        auto const decided = Deciding{db, asked, group}();
        if (!decided)
            return cm::unexpected(decided.error());
        msg::GroupEditResult out{.result = *decided, .group = id, .version = group.group().version};
        if (out.version == before) // refused, or it is so already
            return out;
        auto const news_before = news.groups.size();
        if (auto const written = std::move(group).write(db, news); !written)
            return cm::unexpected(written.error());
        if (news.groups.size() > news_before && news.groups.back().change == GroupChange::disbanded)
            out.group = 0;
        return out;
    });
}

Done group_member_quit(store::Database& db, News& news, std::int64_t character)
{
    auto found = group_with(db, character);
    if (!found)
        return cm::unexpected(found.error());
    auto& group = *found;
    if (!group || group->group().raid)
        return {};
    if (auto const left = leave(db, *group, static_cast<std::uint32_t>(character)); !left)
        return left;
    return std::move(*group).write(db, news);
}

Done group_member_deleted(store::Database& db, News& news, std::int64_t character)
{
    auto found = group_with(db, character);
    if (!found)
        return cm::unexpected(found.error());
    auto& group = *found;
    if (!group)
        return {};
    if (auto const left = leave(db, *group, static_cast<std::uint32_t>(character)); !left)
        return left;
    return std::move(*group).write(db, news);
}

Done group_member_renamed(store::Database& db, News& news, std::int64_t character, std::string const& name)
{
    auto found = group_with(db, character);
    if (!found)
        return cm::unexpected(found.error());
    auto& group = *found;
    if (!group)
        return {};
    group->rename(static_cast<std::uint32_t>(character), name);
    return std::move(*group).write(db, news);
}

} // namespace cm::vault
