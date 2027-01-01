// SPDX-License-Identifier: MIT
#include "vault/db/Economy.h"

#include <cm/link/Limits.h>
#include <cm/link/Text.h>
#include <cm/link/msg/RowOps.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
using msg::EconomyResult;
using store::Error;

namespace
{

cm::unexpected<Refused> broken(Error error)
{
    return cm::unexpected(Refused{.error = std::move(error), .result = {}, .why = {}});
}

cm::unexpected<Refused> refuse(EconomyResult result, std::string why)
{
    return cm::unexpected(Refused{.error = {}, .result = result, .why = std::move(why)});
}

// The number was not taken. Nothing was done, but for one case: it was, and the answer is not known any more (a map that asks again
// after a long silence). The map does not know what became of the character: it drops it, and it is read again from here.
msg::EconomyReply not_taken(Answer const& answer, msg::EconomyParty const& by)
{
    msg::EconomyReply out;
    out.culprit = by.character;
    out.last_applied = answer.last_applied;
    out.detail = link::sanitize_text(answer.why, link::limits::text);
    switch (answer.verdict)
    {
    case Verdict::applied:
    case Verdict::stale_epoch: out.result = EconomyResult::stale_epoch; break;
    case Verdict::gap: out.result = EconomyResult::gap; break;
    case Verdict::not_holder: out.result = EconomyResult::not_holder; break;
    case Verdict::invalid: out.result = EconomyResult::invalid; break;
    case Verdict::not_known: out.result = EconomyResult::unavailable; break;
    }
    return out;
}

cm::expected<std::int64_t, Error> money_in(
    store::Database& db, std::uint32_t character, std::span<std::int64_t const> mails, std::span<std::int64_t const> auctions)
{
    auto const own = db.scalar_int64("SELECT money FROM character_progress WHERE character_id = ?", character);
    if (!own)
        return cm::unexpected(own.error());
    auto sum = own->value_or(0);
    for (auto const& [which, sql] : {std::pair{mails, "SELECT money FROM mail WHERE mail_id = ?"},
             {auctions, "SELECT deposit + current_bid FROM auction WHERE auction_id = ?"}})
        for (auto const id : which)
        {
            auto const in_it = db.scalar_int64(sql, id);
            if (!in_it)
                return cm::unexpected(in_it.error());
            sum += in_it->value_or(0);
        }
    return sum;
}

class Work
{
public:
    Work(store::Database& db, Action const& action, Acting const& acting) : m_db(db), m_action(action), m_acting(acting) {}

    cm::expected<Acted, Refused> run()
    {
        if (auto const there = items_are_there(); !there)
            return cm::unexpected(there.error());
        std::vector<std::int64_t> mails{m_action.mail};
        std::vector<std::int64_t> auctions{m_action.auction};
        auto const before = money_in(m_db, m_acting.character, mails, auctions);
        if (!before)
            return broken(before.error());

        auto effects = m_action.work(m_db, m_acting);
        if (!effects)
            return cm::unexpected(std::move(effects).error());
        auto const money = m_acting.money + effects->money;
        if (money < 0)
            return refuse(EconomyResult::not_enough_money, std::format("it has {}", m_acting.money));
        if (money > std::int64_t{msg::max_money})
            return refuse(EconomyResult::too_much_money, std::format("it would have {}", money));
        if (auto const written = m_db.exec("UPDATE character_progress SET money = ? WHERE character_id = ?", money, m_acting.character); !written)
            return broken(written.error());

        Acted out;
        out.reply.result = EconomyResult::ok;
        out.reply.record = from_db(effects->record);
        out.reply.changes.push_back({m_acting.character, static_cast<std::uint32_t>(money), {}, {}});
        for (auto const& move : effects->moves)
            if (auto const moved = this->move(move, out.reply.changes.front()); !moved)
                return cm::unexpected(moved.error());
        for (auto const& stack : effects->stacks)
            if (auto const done = this->stack(stack, out.reply.changes.front()); !done)
                return cm::unexpected(done.error());
        msg::rows::sort(out.reply.changes.front().items_added);
        out.told = std::move(effects->told);

        std::ranges::copy(effects->mails, std::back_inserter(mails));
        std::ranges::copy(effects->auctions, std::back_inserter(auctions));
        auto const after = money_in(m_db, m_acting.character, mails, auctions);
        if (!after)
            return broken(after.error());
        if (*after + effects->price != *before)
            return refuse(EconomyResult::invalid, std::format("the money went from {} to {}, for a price of {}", *before, *after, effects->price));
        return out;
    }

private:
    cm::expected<void, Refused> items_are_there() const
    {
        for (std::size_t i = 0; i < m_action.items.size(); ++i)
        {
            auto const& wanted = m_action.items[i];
            auto const id = to_db(wanted.item);
            if (std::ranges::contains(std::span{m_action.items}.first(i), wanted.item, &msg::ItemExpected::item))
                return refuse(EconomyResult::invalid, std::format("item {}: twice", id));
            auto const found = find_item(m_db, id);
            if (!found)
                return broken(found.error());
            auto const& item = *found;
            ItemPlace const place{{holder_kind(wanted.location.kind), to_db(wanted.location.owner), m_acting.map.realm},
                to_db(wanted.location.container), wanted.location.slot};
            if (!item || item->place != place || item->count != std::int64_t{wanted.count})
                return refuse(EconomyResult::item_not_found, std::format("item {}", id));
        }
        return {};
    }

    cm::expected<void, Refused> move(Effects::Move const& wanted, msg::PartyChange& change) const
    {
        Holder const own{HolderKind::character, m_acting.character, m_acting.map.realm};
        auto const found = find_item(m_db, wanted.item);
        if (!found)
            return broken(found.error());
        auto const inside = has_inside(m_db, wanted.item);
        if (!inside)
            return broken(inside.error());
        if (*inside)
            return refuse(EconomyResult::invalid, std::format("item {}: there is something in it", wanted.item));
        if (wanted.to.container != 0)
        {
            auto const there = find_item(m_db, wanted.to.container);
            if (!there)
                return broken(there.error());
            auto const& bag = *there;
            if (!bag || bag->place.holder != wanted.to.holder || bag->place.container != 0)
                return refuse(EconomyResult::invalid, std::format("item {}: into a bag that is not there", wanted.item));
        }
        if (auto const moved = move_item(m_db, wanted.item, wanted.to); !moved)
        {
            if (moved.error().kind == store::ErrorKind::constraint)
                return refuse(EconomyResult::slot_taken, std::format("item {}", wanted.item));
            return broken(moved.error());
        }
        if (auto const& before = *found; before && before->place.holder == own)
            change.items_removed.push_back(from_db(wanted.item));
        if (wanted.to.holder != own)
            return {};
        return add_rows(wanted.item, change);
    }

    cm::expected<void, Refused> stack(Effects::Stack const& wanted, msg::PartyChange& change) const
    {
        Holder const own{HolderKind::character, m_acting.character, m_acting.map.realm};
        auto const one = find_item(m_db, wanted.item);
        if (!one)
            return broken(one.error());
        auto const other = find_item(m_db, wanted.onto);
        if (!other)
            return broken(other.error());
        auto const& from = *one;
        auto const& onto = *other;
        if (!from || !onto || wanted.item == wanted.onto || from->entry != onto->entry || onto->place.holder != own)
            return refuse(EconomyResult::slot_taken, std::format("item {}: not one to put {} on", wanted.onto, wanted.item));
        for (auto const id : {wanted.item, wanted.onto})
        {
            auto const inside = has_inside(m_db, id);
            if (!inside)
                return broken(inside.error());
            if (*inside)
                return refuse(EconomyResult::invalid, std::format("item {}: there is something in it", id));
        }
        if (auto const more = m_db.exec("UPDATE item SET stack_count = stack_count + ? WHERE item_id = ?", from->count, wanted.onto); !more)
            return broken(more.error());
        if (auto const gone = m_db.exec("DELETE FROM item WHERE item_id = ?", wanted.item); !gone)
            return broken(gone.error());
        return add_rows(wanted.onto, change);
    }

    // What the character has at the end, with all that hangs on it.
    cm::expected<void, Refused> add_rows(std::int64_t item, msg::PartyChange& change) const
    {
        Holder const own{HolderKind::character, m_acting.character, m_acting.map.realm};
        auto rows = read_items(m_db, own, item);
        if (!rows)
            return broken(rows.error());
#define CM_VAULT_ADD(table) std::ranges::move(rows->table, std::back_inserter(change.items_added.table));
        CM_LINK_ITEM_DOMAINS(CM_VAULT_ADD)
#undef CM_VAULT_ADD
        return {};
    }

    store::Database& m_db;
    Action const& m_action;
    Acting const& m_acting;
};

} // namespace

cm::expected<Reads, Error> may_read(store::Database& db, MapOf const& map, std::uint32_t character, Epoch epoch)
{
    auto const there = db.scalar_int64("SELECT 1 FROM character_identity WHERE character_id = ? AND realm_id = ? AND deleted_at IS NULL", character, map.realm);
    if (!there)
        return cm::unexpected(there.error());
    if (!there->has_value())
        return Reads::not_found;
    return find_lease(db, character).transform([&](Lease const& lease) {
        return epoch < lease.epoch                                      ? Reads::stale_epoch
            : lease.process != map.process || epoch != lease.epoch ? Reads::not_holder
                                                                   : Reads::yes;
    });
}

cm::expected<Acted, Error> act(store::Database& db, MapOf const& map, Action const& action, std::int64_t now)
{
    auto const& by = action.by;
    link::Numbered const number{.entity = by.character, .epoch = by.epoch, .seq = by.seq};
    auto const taken = take_number(db, map, number);
    if (!taken)
        return cm::unexpected(taken.error());
    if (!taken->fresh)
    {
        if (taken->answer.verdict == Verdict::gap)
            if (auto const marked = ask_for_the_whole(db, map, number); !marked)
                return cm::unexpected(marked.error());
        return Acted{not_taken(taken->answer, by), {}};
    }

    auto const money = db.scalar_int64("SELECT money FROM character_progress WHERE character_id = ?", by.character);
    if (!money)
        return cm::unexpected(money.error());
    Acting const acting{.map = map, .character = by.character, .money = money->value_or(0), .now = now};
    auto done = store::atomically(db, [&] { return Work{db, action, acting}.run(); },
        [](Error const& error) { return Refused{.error = error, .result = {}, .why = {}}; });
    if (done)
        return std::move(*done);
    auto& refused = done.error();
    if (refused.error)
        return cm::unexpected(std::move(*refused.error));
    msg::EconomyReply out;
    out.result = refused.result;
    out.detail = link::sanitize_text(refused.why, link::limits::text);
    return Acted{std::move(out), {}};
}

} // namespace cm::vault
