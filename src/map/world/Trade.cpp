// SPDX-License-Identifier: MIT
#include "map/world/Trade.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Trade.h"
#include "game/client/packets/Vendor.h"
#include "map/world/Chat.h"
#include "map/world/Flights.h"
#include "map/world/Items.h"
#include "map/world/Logout.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
namespace slot = items::slot;
using namespace std::chrono_literals;
using client::Field;
using client::Opcode;
using client::TradeStatus;
using items::Held;
using items::Refusal;
using Error = items::InventoryError;

namespace
{

constexpr auto answers_within = 10s; // the client of who is asked answers by itself; one that does not know who asks says nothing
constexpr std::uint32_t ghost_bit = 0x10; // PLAYER_FLAGS
constexpr std::uint32_t stunned_bit = 0x00040000; // UNIT_FIELD_FLAGS
constexpr std::uint32_t fighting_bit = 0x00080000;
constexpr std::uint32_t wrapped_bit = 0x08; // ITEM_FIELD_FLAGS
constexpr std::uint8_t binds_when_picked_up = 1;
constexpr std::uint8_t binds_for_a_quest = 4;

enum class Stage : std::uint8_t
{
    asks,
    asked,
    open,
    written, // exchanged here, on its way to the disk
};

struct Offer
{
    std::array<std::uint64_t, client::trade_slots> items{}; // their numbers at the store; 0: none
    std::uint32_t money = 0;
    std::uint32_t changes = 1; // as its client counts them
    client::TradeOffer told{.others = true}; // to the other one
    bool accepted = false;
};

struct Trading
{
    EntityRef with;
    Stage stage = Stage::asks;
    std::uint32_t number = 0;
    std::uint64_t deadline = 0;
    Offer offer{};
    struct Given
    {
        std::uint32_t entry = 0;
        std::uint32_t suffix = 0;
        std::int32_t random_property = 0;
        std::uint32_t count = 0;
    };
    std::vector<Given> given{}; // to it: said with the end
};

// The most between the two, as the clients count it, in three dimensions: beyond, they close their windows.
float reach() noexcept
{
    return client::since(link::Expansion::wotlk) ? 11.11F : 14.0F;
}

bool is_dead(MapCopy const& m, entt::entity who)
{
    return m.get(who, Field::UNIT_FIELD_HEALTH) == 0 || (m.get(who, Field::PLAYER_FLAGS) & ghost_bit) != 0;
}
bool is_stunned(MapCopy const& m, entt::entity who)
{
    return (m.get(who, Field::UNIT_FIELD_FLAGS) & stunned_bit) != 0;
}

void tell(MapCopy const& m, entt::entity who, TradeStatus status)
{
    m.send(who, Opcode::SMSG_TRADE_STATUS, client::write_trade_status(status));
}

Trading* trading(MapCopy& m, entt::entity who)
{
    return m.registry().try_get<Trading>(who);
}
// The other one, if it is still there and still in this trade.
entt::entity other_of(MapCopy& m, entt::entity who)
{
    auto const other = m.find(trading(m, who)->with);
    auto const* const its = other == entt::null ? nullptr : trading(m, other);
    return its != nullptr && its->with == m.ref(who) ? other : entt::null;
}

// Its trade ends, for the two: what each is told. One that never had a window forgets it without a word: `busy`, which says something to
// who asked alone.
void end(MapCopy& m, entt::entity who, TradeStatus to_it, TradeStatus to_other)
{
    auto const other = other_of(m, who);
    m.registry().remove<Trading>(who);
    tell(m, who, to_it);
    if (other == entt::null)
        return;
    m.registry().remove<Trading>(other);
    tell(m, other, to_other);
}

// It has something else to do: it is told nothing, for that would end what it asks now.
void give_up(MapCopy& m, entt::entity who)
{
    auto const other = other_of(m, who);
    m.registry().remove<Trading>(who);
    if (other == entt::null)
        return;
    m.registry().remove<Trading>(other);
    tell(m, other, TradeStatus::busy);
}

void complete(MapCopy& m, entt::entity who)
{
    auto const its = std::move(*trading(m, who));
    m.registry().remove<Trading>(who);
    auto const& rows = m.registry().get<Character>(who).rows.item;
    for (auto const& given : its.given)
    {
        client::ItemPush push;
        push.player = m.ref(who).guid;
        push.from_npc = true; // received: as the official servers say it, with no place
        push.place = {0, 0};
        push.item = given.entry;
        push.suffix = given.suffix;
        push.random_property = given.random_property;
        push.count = given.count;
        for (auto const& row : rows)
            if (row.entry == static_cast<std::int32_t>(given.entry))
                push.total += static_cast<std::uint32_t>(row.stack_count);
        m.send(who, Opcode::SMSG_ITEM_PUSH_RESULT, client::write_item_push(push));
    }
    tell(m, who, TradeStatus::complete);
}

// --- What is offered ---

Held const* held_by_id(items::Holdings const& all, std::uint64_t id)
{
    auto const at = std::ranges::find_if(all.items(), [id](Held const& held) { return held.id == id && held.count > 0; });
    return id == 0 || at == all.items().end() ? nullptr : &*at;
}

// Whether it may be given to another now; the last place takes whatever is carried.
bool may_offer(MapCopy& m, entt::entity who, items::Holdings const& all, Held const* held, std::uint8_t place)
{
    if (held == nullptr || !held->placed || all.of_bank(held->place))
        return false;
    if (place == client::trade_shown_slot)
        return true;
    auto const& kind = *held->kind;
    if (held->bound || kind.bonding == binds_when_picked_up || kind.bonding == binds_for_a_quest || held->fixed)
        return false;
    if (std::ranges::contains(m.registry().get<Character>(who).rows.item_loot, static_cast<std::int64_t>(held->id), &gen::ItemLootRow::item_id))
        return false; // something is left in it
    if (held->place.bag != items::Place::own || held->place.slot >= slot::bag_end)
        return true;
    // Worn: as if it was taken off. A bag in its slot is not.
    return held->place.slot < slot::equipment_end && (m.get(who, Field::UNIT_FIELD_FLAGS) & (stunned_bit | fighting_bit)) == 0;
}

client::TradeOffer seen_offer(MapCopy& m, entt::entity who)
{
    auto const& its = *trading(m, who);
    auto const& own = m.registry().get<Inventory>(who).items;
    auto const& cards = m.shared().tables->item_cards(m.shared().version);
    client::TradeOffer out{.others = true, .trade = its.number, .changes = its.offer.changes, .version = its.offer.told.version, .money = its.offer.money};
    for (std::uint8_t place = 0; place < client::trade_slots; ++place)
    {
        auto const at = std::ranges::find(own, its.offer.items.at(place), &OwnItem::id);
        if (its.offer.items.at(place) == 0 || at == own.end())
            continue;
        auto const& f = at->fields;
        auto const& kind = kind_of(m.shared(), f.get(Field::OBJECT_FIELD_ENTRY));
        client::TradeItem item;
        item.slot = place;
        item.entry = f.get(Field::OBJECT_FIELD_ENTRY);
        item.display = kind.display;
        item.count = f.get(Field::ITEM_FIELD_STACK_COUNT);
        item.wrapped = (f.get(Field::ITEM_FIELD_FLAGS) & wrapped_bit) != 0;
        item.wrapped_by = f.get(Field::ITEM_FIELD_GIFTCREATOR);
        for (auto const& of : m.registry().get<Character>(who).rows.item_enchantment)
            if (of.item_id == static_cast<std::int64_t>(at->id) && of.enchantment_id > 0)
            {
                if (of.enchant_slot == 0)
                    item.enchantment = static_cast<std::uint32_t>(of.enchantment_id);
                else if (of.enchant_slot >= 2 && of.enchant_slot <= 4)
                    item.gems.at(static_cast<std::size_t>(of.enchant_slot - 2)) = static_cast<std::uint32_t>(of.enchantment_id);
            }
        item.made_by = f.get(Field::ITEM_FIELD_CREATOR);
        item.charges = f.get(Field::ITEM_FIELD_SPELL_CHARGES);
        item.suffix = f.get(Field::ITEM_FIELD_PROPERTY_SEED);
        item.random_property = f.get(Field::ITEM_FIELD_RANDOM_PROPERTIES_ID);
        if (auto const card = cards ? cards->find(item.entry) : std::nullopt)
            item.lock = card->numbers.lock;
        item.max_durability = f.get(Field::ITEM_FIELD_MAXDURABILITY);
        item.durability = f.get(Field::ITEM_FIELD_DURABILITY);
        out.items.push_back(item);
    }
    return out;
}

// Both take their accord back, and see the offer of `who` as it is.
void tell_offer(MapCopy& m, entt::entity who, entt::entity other, client::TradeOffer now)
{
    trading(m, who)->offer.accepted = false;
    trading(m, other)->offer.accepted = false;
    now.others = true;
    trading(m, who)->offer.told = now;
    if (auto body = client::write_trade_offer(now))
        m.send(other, Opcode::SMSG_TRADE_STATUS_EXTENDED, std::move(*body));
    now.others = false;
    if (auto body = client::write_trade_offer(now))
        m.send(who, Opcode::SMSG_TRADE_STATUS_EXTENDED, std::move(*body));
}

// The offer of `who`, if it is not what was told of it.
bool refresh(MapCopy& m, entt::entity who, entt::entity other)
{
    auto now = seen_offer(m, who);
    auto& told = trading(m, who)->offer.told;
    now.changes = told.changes; // counted, and told with the next one
    if (now == told)
        return false;
    now.changes = trading(m, who)->offer.changes;
    ++now.version;
    tell_offer(m, who, other, std::move(now));
    return true;
}

// --- Asking ---

// `begin`: they may trade. Whether one of them is in another trade is not looked at.
TradeStatus may_trade(MapCopy const& m, entt::entity who, entt::entity other)
{
    auto const& r = m.registry();
    if (is_dead(m, who))
        return TradeStatus::you_dead;
    if (is_leaving(m, who)) // it is stunned too, then
        return TradeStatus::you_leaving;
    if (is_stunned(m, who))
        return TradeStatus::you_stunned;
    if (is_flying(m, who) || (other != entt::null && is_flying(m, other)))
        return TradeStatus::too_far;
    if (other == entt::null || !r.all_of<Client, Player, Sight>(other) || !contains(r.get<Sight>(other).seen, m.ref(who).guid))
        return TradeStatus::no_target; // its client would not know who asks, and would say nothing
    if (other == who)
        return TradeStatus::busy;
    if (is_dead(m, other))
        return TradeStatus::target_dead;
    if (is_leaving(m, other))
        return TradeStatus::target_leaving;
    if (is_stunned(m, other))
        return TradeStatus::target_stunned;
    if (r.get<Player>(who).side != r.get<Player>(other).side)
        return TradeStatus::wrong_faction;
    if (!within(m.place(who), m.place(other), reach()))
        return TradeStatus::too_far;
    return TradeStatus::begin;
}

void no_answer(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const its = trading(m, who); its != nullptr && its->stage == Stage::asks && its->deadline == deadline.number)
        end(m, who, TradeStatus::busy, TradeStatus::busy);
}

void ask(MapCopy& m, entt::entity who, entt::entity other)
{
    trading(m, who)->deadline = m.later(m.now() + answers_within, who, &no_answer);
    m.send(other, Opcode::SMSG_TRADE_STATUS, client::write_trade_begin(m.ref(who).guid));
}

// `asker` was answered. `crossed`: by the same request.
void open(MapCopy& m, entt::entity asker, entt::entity other, bool crossed)
{
    if (auto const may = may_trade(m, asker, other); may != TradeStatus::begin)
        return end(m, asker, may, TradeStatus::busy);
    auto& last = m.shared().last_trade;
    last = last == 0xFFFFFFFF ? 1 : last + 1;
    for (auto const one : {asker, other})
    {
        auto& its = *trading(m, one);
        its.stage = Stage::open;
        its.number = last;
        its.offer = {};
        its.offer.told.trade = last;
    }
    // The official servers tell who asked too, just before. Its client answers that it is busy in 3.3.5a, which means nothing then.
    if (!crossed)
        m.send(asker, Opcode::SMSG_TRADE_STATUS, client::write_trade_begin(m.ref(other).guid));
    for (auto const one : {asker, other})
        m.send(one, Opcode::SMSG_TRADE_STATUS, client::write_trade_open(last));
}

void on_ask(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const wanted = client::read_npc_guid(packet.body);
    if (!wanted)
        return tell(m, who, TradeStatus::no_target);
    auto const other = m.find(*wanted);
    if (auto const* const its = trading(m, who))
    {
        if (its->stage == Stage::open || its->stage == Stage::written)
            return tell(m, who, TradeStatus::busy); // its window stays
        bool const same = other != entt::null && its->with == m.ref(other) && other_of(m, who) != entt::null;
        if (same && its->stage == Stage::asked)
            return open(m, other, who, true);
        if (same)
            return ask(m, who, other); // again: the other may know it by now
        give_up(m, who);
    }
    if (auto const may = may_trade(m, who, other); may != TradeStatus::begin)
        return tell(m, who, may);
    if (trading(m, other) != nullptr)
        return tell(m, who, TradeStatus::busy);
    m.registry().emplace<Trading>(who, Trading{.with = m.ref(other), .stage = Stage::asks});
    m.registry().emplace<Trading>(other, Trading{.with = m.ref(who), .stage = Stage::asked});
    ask(m, who, other);
}

bool is_asked(MapCopy& m, entt::entity who)
{
    auto const* const its = trading(m, who);
    return its != nullptr && its->stage == Stage::asked && other_of(m, who) != entt::null;
}

void on_begin(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (is_asked(m, who))
        open(m, other_of(m, who), who, false);
}
void on_busy(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (is_asked(m, who))
        end(m, who, TradeStatus::busy, TradeStatus::busy);
}
void on_ignore(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (is_asked(m, who))
        end(m, who, TradeStatus::busy, TradeStatus::ignores_you);
}

// The clients say it each time a window closes, up to three times, and when they leave a world: with no trade, it is nothing.
void on_cancel(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto const* const its = trading(m, who);
    if (its == nullptr)
        return;
    if (its->stage == Stage::open)
        end(m, who, TradeStatus::cancelled, TradeStatus::cancelled);
    else if (its->stage == Stage::asks)
        end(m, who, TradeStatus::cancelled, TradeStatus::busy);
    // Asked: of the window before, its client answers the request itself. Written: too late.
}

// --- Offering ---

entt::entity with_whom(MapCopy& m, entt::entity who)
{
    auto const* const its = trading(m, who);
    return its != nullptr && its->stage == Stage::open ? other_of(m, who) : entt::null;
}

// The clients also send these with no trade, just after one: nothing then.
void on_set_item(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const other = with_whom(m, who);
    auto const wanted = client::read_set_trade_item(packet.body);
    if (other == entt::null || !wanted)
        return;
    auto& offer = trading(m, who)->offer;
    ++offer.changes;
    auto const all = holdings(m, who);
    auto const* const held = all.valid(wanted->from) ? all.at(wanted->from) : nullptr;
    bool const known = wanted->slot < client::trade_slots && held != nullptr;
    if (known && offer.items.at(wanted->slot) != held->id && !std::ranges::contains(offer.items, held->id) && may_offer(m, who, all, held, wanted->slot))
        offer.items.at(wanted->slot) = held->id;
    else if (!known || offer.items.at(wanted->slot) != held->id) // the same again: 1.12.1 says so that it changed
        return tell_offer(m, who, other, seen_offer(m, who)); // its client takes back what it shows
    refresh(m, who, other);
}

void on_clear_item(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const other = with_whom(m, who);
    auto const place = client::read_clear_trade_item(packet.body);
    if (other == entt::null || !place)
        return;
    auto& offer = trading(m, who)->offer;
    ++offer.changes;
    if (*place < client::trade_slots)
        offer.items.at(*place) = 0;
    refresh(m, who, other);
}

void on_set_gold(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const other = with_whom(m, who);
    auto const money = client::read_set_trade_gold(packet.body);
    if (other == entt::null || !money)
        return;
    auto& offer = trading(m, who)->offer;
    ++offer.changes;
    if (*money > m.registry().get<Character>(who).progress.money)
        return tell_offer(m, who, other, seen_offer(m, who));
    offer.money = *money;
    refresh(m, who, other);
}

// --- Accepting ---

// What `who` gives. False: something of it may not be given any more.
bool add_to_deals(MapCopy& m, entt::entity who, Deal& its, Deal& others, std::vector<Trading::Given>& given)
{
    auto const& offer = trading(m, who)->offer;
    auto const& rows = m.registry().get<Character>(who).rows;
    auto const all = holdings(m, who);
    for (std::uint8_t place = 0; place < client::trade_shown_slot; ++place)
    {
        auto const id = offer.items.at(place);
        if (id == 0)
            continue;
        if (!may_offer(m, who, all, held_by_id(all, id), place))
            return false;
        auto const is_it = [item = static_cast<std::int64_t>(id)](auto const& row) { return row.item_id == item; };
        auto const of_it = [&](auto const& from, auto& to) { std::ranges::copy_if(from, std::back_inserter(to), is_it); };
        Deal::Gain gain{.like = *std::ranges::find_if(rows.item, is_it), .moved = true};
        of_it(rows.item_enchantment, gain.enchantments);
        of_it(rows.item_spell_charge, gain.charges);
        of_it(rows.item_gift, gain.gifts);
        its.losses.push_back({.item = id});
        given.push_back({.entry = static_cast<std::uint32_t>(gain.like.entry), .suffix = static_cast<std::uint32_t>(gain.like.suffix_factor),
            .random_property = gain.like.random_property, .count = static_cast<std::uint32_t>(gain.like.stack_count)});
        others.gains.push_back(std::move(gain));
    }
    its.money -= offer.money;
    others.money += offer.money;
    return true;
}

// Why it cannot be, to both. The window closes.
void refuse(MapCopy& m, entt::entity who, Refusal const& why)
{
    auto const other = other_of(m, who);
    auto const close = [&](Error error, bool both) {
        for (auto const one : {who, other})
            m.registry().remove<Trading>(one);
        m.send(who, Opcode::SMSG_TRADE_STATUS, client::write_trade_closed(static_cast<std::uint8_t>(error), true));
        if (both)
            m.send(other, Opcode::SMSG_TRADE_STATUS, client::write_trade_closed(static_cast<std::uint8_t>(error), false));
        else
            tell(m, other, TradeStatus::cancelled); // its client would say it of itself
    };
    switch (why.error)
    {
    case Error::bag_full:
    case Error::full:
    case Error::no_free_slot: return close(Error::bag_full, true);
    case Error::too_many: return close(Error::too_many, true);
    case Error::no_money: return close(Error::no_money, false);
    default: return end(m, who, TradeStatus::cancelled, TradeStatus::cancelled);
    }
}

// False, and nothing changed: `unfit` says why, unless it was not even tried.
bool give(MapCopy& m, entt::entity a, entt::entity b, std::optional<Unfit>& unfit)
{
    std::array<Deal, 2> deals;
    std::array<std::vector<Trading::Given>, 2> given; // to each
    if (!add_to_deals(m, a, deals[0], deals[1], given[1]) || !add_to_deals(m, b, deals[1], deals[0], given[0]))
    {
        unfit = Unfit{a, {Error::not_now, 0, 0}};
        return false;
    }
    std::array const offers{trading(m, a)->offer, trading(m, b)->offer};
    for (auto const who : {a, b})
        trading(m, who)->offer = {}; // they are not held back any more
    if (auto const done = exchange(m, a, deals[0], b, deals[1]); !done)
    {
        trading(m, a)->offer = offers[0];
        trading(m, b)->offer = offers[1];
        unfit = done.error();
        return false;
    }
    for (auto const& [who, its] : {std::pair{a, &given[0]}, std::pair{b, &given[1]}})
    {
        trading(m, who)->stage = Stage::written;
        trading(m, who)->given = std::move(*its);
    }
    return true;
}

void on_accept(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const other = with_whom(m, who);
    auto const version = client::read_accept_trade(packet.body);
    if (other == entt::null || !version)
        return;
    if (may_trade(m, who, other) != TradeStatus::begin)
        return end(m, who, TradeStatus::cancelled, TradeStatus::cancelled);
    bool const changed = refresh(m, who, other);
    if (refresh(m, other, who) || changed || *version != trading(m, other)->offer.told.version)
        return tell(m, who, TradeStatus::back_to_trade); // it is not what it saw
    for (auto const one : {who, other})
        if (trading(m, one)->offer.money > m.registry().get<Character>(one).progress.money)
            return refuse(m, one, {Error::no_money, 0, 0});
    trading(m, who)->offer.accepted = true;
    tell(m, other, TradeStatus::accepted);
    if (!trading(m, other)->offer.accepted)
        return;

    auto& shared = m.shared();
    std::array const guids{static_cast<Guid>(m.ref(who).guid), static_cast<Guid>(m.ref(other).guid)};
    std::optional<Unfit> unfit;
    auto const change = [&] { return give(m, who, other, unfit); };
    bool const done = shared.handlers.together ? shared.handlers.together(guids[0], guids[1], change) : change();
    if (done)
    {
        if (!shared.handlers.together) // nothing is kept here
            trade_kept(shared, guids[0], guids[1]);
        return;
    }
    if (unfit)
        return refuse(m, unfit->who, unfit->why);
    for (auto const one : {who, other})
    {
        trading(m, one)->offer.accepted = false;
        tell(m, one, TradeStatus::back_to_trade);
        system_line(m, one, "What you exchange cannot be saved now. Accept again in a moment.");
    }
}

void on_unaccept(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto const other = with_whom(m, who);
    if (other == entt::null || !std::exchange(trading(m, who)->offer.accepted, false))
        return; // it follows each offer it is told of, too
    tell(m, other, TradeStatus::not_accepted);
}

// --- While it lasts ---

void watch(MapCopy& m)
{
    std::vector<Link> all;
    for (auto const who : m.registry().view<Trading>())
        all.push_back({m.ref(who).guid, who});
    std::ranges::sort(all, {}, &Link::guid);
    for (auto const& [guid, who] : all)
    {
        auto const* const its = trading(m, who);
        if (its == nullptr || its->stage == Stage::written)
            continue;
        auto const other = other_of(m, who);
        if (other == entt::null) // out of this map
            end(m, who, its->stage == Stage::open ? TradeStatus::cancelled : its->stage == Stage::asks ? TradeStatus::no_target : TradeStatus::busy, TradeStatus::busy);
        else if (its->stage != Stage::open || guid > its->with.guid)
            continue; // once for the two
        else if (is_dead(m, who) || is_dead(m, other) || is_leaving(m, who) || is_leaving(m, other) || is_flying(m, who) || is_flying(m, other) || !within(m.place(who), m.place(other), reach()))
            end(m, who, TradeStatus::cancelled, TradeStatus::cancelled);
        else
        {
            refresh(m, who, other);
            refresh(m, other, who);
        }
    }
}

// To another map: told while its client is still on this one.
void depart(MapCopy& m, entt::entity who)
{
    auto const* const its = trading(m, who);
    if (its == nullptr)
        return;
    switch (its->stage)
    {
    case Stage::asks: return end(m, who, TradeStatus::cancelled, TradeStatus::busy);
    case Stage::asked: return end(m, who, TradeStatus::busy, TradeStatus::no_target);
    case Stage::open: return end(m, who, TradeStatus::cancelled, TradeStatus::cancelled);
    case Stage::written: return complete(m, who); // it goes with what it was given
    }
}

} // namespace

bool is_shown(MapCopy const& m, entt::entity who, std::uint64_t item)
{
    auto const* const its = m.registry().try_get<Trading>(who);
    return its != nullptr && item != 0 && std::ranges::contains(its->offer.items, item);
}

void trade_kept(Shared& shared, Guid a, Guid b)
{
    for (auto const guid : {a, b})
    {
        auto const at = shared.players.find(guid);
        if (at == shared.players.end())
            continue; // it left meanwhile, with what it was given
        auto& m = *at->second;
        auto const who = m.find(guid);
        if (auto const* const its = trading(m, who); its != nullptr && its->stage == Stage::written)
            complete(m, who);
    }
}

void trade(Subjects& to)
{
    to.packet(Opcode::CMSG_INITIATE_TRADE, &on_ask);
    to.packet(Opcode::CMSG_BEGIN_TRADE, &on_begin);
    to.packet(Opcode::CMSG_BUSY_TRADE, &on_busy);
    to.packet(Opcode::CMSG_IGNORE_TRADE, &on_ignore);
    to.packet(Opcode::CMSG_CANCEL_TRADE, &on_cancel);
    to.packet(Opcode::CMSG_SET_TRADE_ITEM, &on_set_item);
    to.packet(Opcode::CMSG_CLEAR_TRADE_ITEM, &on_clear_item);
    to.packet(Opcode::CMSG_SET_TRADE_GOLD, &on_set_gold);
    to.packet(Opcode::CMSG_ACCEPT_TRADE, &on_accept);
    to.packet(Opcode::CMSG_UNACCEPT_TRADE, &on_unaccept);
    to.step(Step::act, &watch);
    to.departs(&depart);
}

} // namespace cm::map::world
