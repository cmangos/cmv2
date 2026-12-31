// SPDX-License-Identifier: MIT
// What a client asks of its items: to move, to wear, to split, to destroy; its bank; and what a game master gives. Items.h.
#include "map/world/Items.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Inventory.h"
#include "game/client/packets/Vendor.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <string_view>

namespace cm::map::world
{

namespace slot = items::slot;
using client::Field;
using client::Opcode;
using items::Checked;
using items::Holdings;
using items::Refusal;
using Error = items::InventoryError;
using Spot = items::Place;

namespace
{

constexpr float beside = 5; // yards: how far one may be from a bank that is open

struct Banking
{
    Place at;
};

// What asks for a number at the store, one or more: a hand does not go faster.
constexpr double births_at_once = 40;
constexpr double births_per_second = 10;
struct Asked
{
    bool odd = false; // it did what the real clients do not: said once
    double births = births_at_once;
    Clock::time_point since;
};

void odd(MapCopy& m, entt::entity who, std::string_view what)
{
    if (!std::exchange(m.registry().get_or_emplace<Asked>(who).odd, true))
        m.shared().log.warning("character {}: its client asks of its items what no real one does ({}): refused; the next ones are not said", m.ref(who).guid, what);
}

bool may_bear(MapCopy& m, entt::entity who)
{
    auto& its = m.registry().get_or_emplace<Asked>(who);
    its.births = std::min(births_at_once, its.births + (std::chrono::duration<double>(m.now() - its.since).count() * births_per_second));
    its.since = m.now();
    if (its.births < 1)
        return false;
    its.births -= 1;
    return true;
}

// What refuses for what the character is doing: no bag is named then.
bool of_state(Error error) noexcept
{
    return error == Error::not_in_combat || error == Error::stunned || error == Error::dead || error == Error::not_now || error == Error::far_from_bank;
}

std::uint64_t guid_at(MapCopy const& m, entt::entity who, Spot at)
{
    auto const& all = m.registry().get<Inventory>(who).items;
    auto const bag = at.bag == Spot::own ? 0 : at.bag;
    auto const found = std::ranges::find_if(all, [&](OwnItem const& item) { return item.bag == bag && item.slot == at.slot; });
    return found == all.end() ? 0 : found->guid;
}

// Which of the two places of a request its refusal names first, and whether it names the bag.
enum class Named : std::uint8_t
{
    from, // the item alone
    from_to,
    to_from,
    to_from_bag,
};

template <class Request>
void ask(MapCopy& m, entt::entity who, client::ItemMove const& move, Named named, Request const& request)
{
    auto const from = guid_at(m, who, move.from);
    auto const to = named == Named::from ? 0 : guid_at(m, who, move.to);
    auto const refuse = [&](Refusal refusal) {
        if (refusal.error != Error::wrong_bag)
            refusal.bag = named == Named::to_from_bag && !of_state(refusal.error) ? move.to.bag : std::uint8_t{0};
        bool const first = named == Named::from || named == Named::from_to;
        tell_refusal(m, who, refusal, first ? from : to, first ? to : from);
    };
    if (!items_known(m.shared()))
        return refuse({Error::not_now, 0, 0});
    auto const before = holdings(m, who);
    if (move.from.slot == Spot::any || !before.valid(move.from) || !before.valid(move.to))
        odd(m, who, "a place it has not");
    auto after = before;
    Checked done = request(after, Who{m, who});
    if (done && after.items().size() > before.items().size() && after.items().back().count > 0 && !may_bear(m, who))
        done = cm::unexpected(Refusal{Error::not_now, 0, 0});
    if (done)
    {
        auto const applied = apply(m, who, before, after, nullptr);
        if (!applied)
            done = cm::unexpected(applied.error());
        else if (!applied->changed)
            done = cm::unexpected(Refusal{Error::nothing, 0, 0}); // no field will set them free
    }
    if (done)
        return;
    refuse(done.error());
    if (done.error().error == Error::far_from_bank && m.registry().remove<Banking>(who) != 0)
        m.send(who, Opcode::SMSG_SHOW_BANK, client::write_npc_guid(0)); // it closes
}

void on_swap(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const move = client::read_swap_item(packet.body);
    if (!move)
        return odd(m, who, move.error());
    ask(m, who, *move, Named::to_from_bag, [&](Holdings& all, Who const& it) { return all.swap(move->from, move->to, it); });
}

void on_swap_own(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const move = client::read_swap_inv_item(packet.body);
    if (!move)
        return odd(m, who, move.error());
    ask(m, who, *move, client::since(link::Expansion::wotlk) ? Named::to_from : Named::from_to,
        [&](Holdings& all, Who const& it) { return all.swap(move->from, move->to, it); });
}

void on_equip(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const from = client::read_item_place(packet.body);
    if (!from)
        return odd(m, who, from.error());
    ask(m, who, {*from, {}}, Named::from, [&](Holdings& all, Who const& it) { return all.equip(*from, it); });
}

void on_equip_slot(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_autoequip_item_slot(packet.body);
    if (!read)
        return odd(m, who, read.error());
    auto const& all = m.registry().get<Inventory>(who).items;
    auto const item = std::ranges::find(all, read->item, &OwnItem::guid);
    if (item == all.end())
    {
        odd(m, who, "an item it does not have");
        return tell_refusal(m, who, {Error::not_found, 0, 0}, read->item);
    }
    client::ItemMove const move{{item->bag == 0 ? Spot::own : item->bag, item->slot}, {Spot::own, read->slot}};
    ask(m, who, move, Named::from_to, [&](Holdings& its, Who const& it) {
        if (read->slot >= slot::bag_end) // it is a place to wear it
            return Checked{cm::unexpected(Refusal{Error::wrong_slot, 0, 0})};
        return its.swap(move.from, move.to, it);
    });
}

void on_store(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const move = client::read_autostore_bag_item(packet.body);
    if (!move)
        return odd(m, who, move.error());
    ask(m, who, *move, Named::from, [&](Holdings& all, Who const& it) { return all.store(move->from, move->to.bag, it); });
}

void on_split(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_split_item(packet.body);
    if (!read)
        return odd(m, who, read.error());
    if (read->count == 0)
        odd(m, who, "to split off nothing");
    ask(m, who, read->move, Named::from, [&](Holdings& all, Who const& it) { return all.split(read->move.from, read->move.to, read->count, it); });
}

void on_destroy(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_destroy_item(packet.body);
    if (!read)
        return odd(m, who, read.error());
    ask(m, who, read->move, Named::from, [&](Holdings& all, Who const& it) { return all.destroy(read->move.from, read->count, it); });
}

void on_ammo(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const entry = client::read_set_ammo(packet.body);
    if (!entry)
        return odd(m, who, entry.error());
    if (*entry != 0)
    {
        if (!items_known(m.shared()))
            return tell_refusal(m, who, {Error::not_now, 0, 0});
        if (auto const may = holdings(m, who).may_use_ammo(*entry, Who{m, who}); !may)
            return tell_refusal(m, who, may.error());
    }
    if (!m.set(who, Field::PLAYER_AMMO_ID, *entry, m.by(who)))
        return;
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (!sheet)
        sheet.emplace();
    sheet->ammo_entry = *entry == 0 ? std::nullopt : std::optional{static_cast<std::int32_t>(*entry)};
    changed_worn(m, who);
}

// --- The bank ---

void on_deposit(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const from = client::read_item_place(packet.body);
    if (!from)
        return odd(m, who, from.error());
    ask(m, who, {*from, {}}, Named::from, [&](Holdings& all, Who const& it) { return all.deposit(*from, it); });
}

void on_withdraw(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const from = client::read_item_place(packet.body);
    if (!from)
        return odd(m, who, from.error());
    ask(m, who, {*from, {}}, Named::from, [&](Holdings& all, Who const& it) { return all.withdraw(*from, it); });
}

// One more place for a bag: its bytes say so, or why not.
void on_buy_slot(MapCopy& m, entt::entity who, Packet const& packet)
{
    constexpr std::uint32_t no_more = 0;
    constexpr std::uint32_t too_poor = 1;
    constexpr std::uint32_t no_banker = 2;
    if (!client::read_npc_guid(packet.body))
        return;
    auto const refuse = [&](std::uint32_t why) { m.send(who, Opcode::SMSG_BUY_BANK_SLOT_RESULT, client::write_bank_slot_result(why)); };
    if (!at_bank(m, who))
        return refuse(no_banker);
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    auto const next = static_cast<std::uint32_t>((sheet ? std::max<int>(sheet->bank_bag_slots, 0) : 0) + 1);
    auto const* const price = m.shared().tables->bank_prices(m.shared().version).find(next);
    if (price == nullptr || next > (client::before(link::Expansion::tbc) ? 6U : 7U))
        return refuse(no_more);
    if (auto const paid = settle(m, who, {.money = -std::int64_t{price->cost}}); !paid)
        return refuse(too_poor);
    if (!sheet)
        sheet.emplace();
    sheet->bank_bag_slots = static_cast<std::int16_t>(next);
    m.set(who, Field::PLAYER_BYTES_2, (m.get(who, Field::PLAYER_BYTES_2) & 0xFF00FFFFU) | next << 16U, m.by(who));
}

// --- The commands ---

// .additem number [how many]; the number may be the item itself, as the chat names it: |cff...|Hitem:25:0:0:0|h[...]|h|r
void add_item(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::string_view link_mark = "Hitem:";
    constexpr std::string_view link_end = "|r";
    constexpr std::uint32_t most = 1000;
    std::string text{words.rest()};
    if (auto const at = text.find(link_mark); at != std::string::npos)
    {
        auto const number = std::string_view{text}.substr(at + link_mark.size());
        auto const end = text.rfind(link_end);
        text = std::string{number.substr(0, number.find_first_not_of("0123456789"))} + ' ' +
               (end == std::string::npos ? std::string{} : text.substr(end + link_end.size()));
    }
    Arguments plain{text};
    auto const entry = plain.number<std::uint32_t>();
    auto const count = plain.rest().empty() ? std::optional{1U} : plain.number<std::uint32_t>();
    if (!entry || !count || *count == 0 || *count > most || !plain.rest().empty())
        return system_line(m, who, std::format(".additem number [how many, {} at most]", most));
    if (!items_known(m.shared()))
        return system_line(m, who, "The items are not known here: " + m.shared().tables->items_why_not(m.shared().version));
    auto gain = fresh(m, *entry, *count);
    if (!gain)
        return system_line(m, who, std::format("There is no item {}.", *entry));
    auto const fits = room_for(m, who, *entry, *count);
    if (fits == 0)
    {
        Deal const all{.gains = {std::move(*gain)}};
        if (auto const refused = settle(m, who, all); !refused)
            tell_refusal(m, who, refused.error());
        return;
    }
    gain->like.stack_count = static_cast<std::int32_t>(fits);
    Deal const deal{.gains = {std::move(*gain)}};
    auto const got = settle(m, who, deal);
    if (!got)
        return tell_refusal(m, who, got.error());
    tell_got(m, who, deal, *got);
    if (fits != *count)
        system_line(m, who, std::format("{} of {}: there is no room for more.", fits, *count));
}

// .addmoney copper; below 0, it is taken
void add_money(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const copper = words.number<std::int64_t>();
    if (!copper || *copper == 0 || !words.rest().empty())
        return system_line(m, who, ".addmoney copper: 10000 for a gold; below 0, it is taken");
    if (auto const done = settle(m, who, {.losses = {}, .gains = {}, .money = *copper}); !done)
        return system_line(m, who, *copper < 0 ? "You have less." : "You could not carry it.");
    system_line(m, who, std::format("{} copper in all.", m.registry().get<Character>(who).progress.money));
}

// .bank
void bank(MapCopy& m, entt::entity who, Arguments& /*none*/)
{
    open_bank(m, who);
}

} // namespace

void open_bank(MapCopy& m, entt::entity who)
{
    m.registry().emplace_or_replace<Banking>(who, Banking{m.place(who)});
    m.send(who, Opcode::SMSG_SHOW_BANK, client::write_npc_guid(m.ref(who).guid)); // itself, until there are bankers
}

bool at_bank(MapCopy const& m, entt::entity who)
{
    auto const* const banking = m.registry().try_get<Banking>(who);
    return banking != nullptr && within(banking->at, m.place(who), beside);
}

void item_requests(Subjects& to)
{
    to.packet(Opcode::CMSG_SWAP_ITEM, &on_swap);
    to.packet(Opcode::CMSG_SWAP_INV_ITEM, &on_swap_own);
    to.packet(Opcode::CMSG_AUTOEQUIP_ITEM, &on_equip);
    to.packet(Opcode::CMSG_AUTOEQUIP_ITEM_SLOT, &on_equip_slot);
    to.packet(Opcode::CMSG_AUTOSTORE_BAG_ITEM, &on_store);
    to.packet(Opcode::CMSG_SPLIT_ITEM, &on_split);
    to.packet(Opcode::CMSG_DESTROYITEM, &on_destroy);
    to.packet(Opcode::CMSG_SET_AMMO, &on_ammo);
    to.packet(Opcode::CMSG_AUTOBANK_ITEM, &on_deposit);
    to.packet(Opcode::CMSG_AUTOSTORE_BANK_ITEM, &on_withdraw);
    to.packet(Opcode::CMSG_BUY_BANK_SLOT, &on_buy_slot);
    to.command({"additem", &add_item});
    to.command({"addmoney", &add_money});
    to.command({"bank", &bank});
    to.carries<Asked>();
}

} // namespace cm::map::world
