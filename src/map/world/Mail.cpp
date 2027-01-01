// SPDX-License-Identifier: MIT
#include "map/world/Mail.h"

#include "game/client/packets/Vendor.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

namespace cm::map::world
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
namespace slot = items::slot;
using client::Field;
using client::MailAction;
using client::MailError;
using client::MailResult;
using client::Opcode;
using items::Held;
using link::Expansion;
using msg::EconomyResult;
using rules::Rule;
using Error = items::InventoryError;
using Kind = MailRequest::Kind;
using Spot = items::Place;

namespace
{

constexpr std::size_t most_waiting = 32; // of a client; the real ones have two at once, and add-ons a few
constexpr std::size_t most_texts = 64;
constexpr std::int64_t most_money = std::numeric_limits<std::int32_t>::max(); // as the clients count it
constexpr std::uint32_t day = 86'400;

// What the clients call it.
constexpr std::uint32_t mail_bound_item = 72;  // InventoryResult, since 2.x
constexpr std::uint32_t not_same_account = 82; // since 3.x
constexpr auto already_taken = static_cast<MailError>(13); // what the official servers answer to who takes twice; the same words as internal
constexpr std::int64_t wrapped_bit = 0x08;   // ITEM_FIELD_FLAGS
constexpr std::int64_t readable_bit = 0x200;
constexpr std::uint32_t conjured = 0x02;     // the flags of its card
constexpr std::uint32_t bound_to_account = 0x08000000;
constexpr std::uint8_t binds_when_picked_up = 1;
constexpr std::uint8_t binds_for_a_quest = 4;
constexpr std::uint32_t held_back = 0x00040000 | 0x00080000; // UNIT_FIELD_FLAGS: stunned, in combat

MailAction action_of(Kind kind)
{
    switch (kind)
    {
    case Kind::take_money: return MailAction::take_money;
    case Kind::take_item: return MailAction::take_item;
    case Kind::give_back: return MailAction::give_back;
    case Kind::erase: return MailAction::erase;
    case Kind::copy_text: return MailAction::copy_text;
    case Kind::send:
    case Kind::list:
    case Kind::mark_read: break;
    }
    return MailAction::send;
}

std::uint32_t seconds(MapCopy const& m, Rule days)
{
    return static_cast<std::uint32_t>(std::llround(m.shared().game.of(days) * day));
}

// --- The answers ---

void answer(MapCopy const& m, entt::entity who, MailRequest const& request, MailError error, std::uint32_t bag_error = 0)
{
    if (request.kind == Kind::mark_read)
        return; // its client waits for nothing
    if (request.kind == Kind::list) // and here for a list, were it empty
        return m.send(who, Opcode::SMSG_MAIL_LIST_RESULT, client::write_mail_list({}, 0));
    m.send(who, Opcode::SMSG_SEND_MAIL_RESULT,
        client::write_mail_result({.mail = request.kind == Kind::send ? 0 : request.asked.mail, .action = action_of(request.kind), .error = error, .bag_error = bag_error}));
}

void answer(MapCopy const& m, entt::entity who, MailRequest const& request, items::Refusal const& refusal)
{
    if (refusal.error == Error::no_money)
        return answer(m, who, request, MailError::no_money);
    if (refusal.error == Error::too_much_money && client::before(Expansion::tbc))
        return answer(m, who, request, MailError::internal); // 1.12.1 has no word for it
    answer(m, who, request, MailError::bag_error, static_cast<std::uint32_t>(refusal.error));
}

// What the store refused.
void answer(MapCopy const& m, entt::entity who, MailRequest const& request, EconomyResult result)
{
    switch (result)
    {
    case EconomyResult::not_enough_money: return answer(m, who, request, MailError::no_money);
    case EconomyResult::recipient_not_found: return answer(m, who, request, request.kind == Kind::send ? MailError::nobody : MailError::internal);
    case EconomyResult::mailbox_full: return answer(m, who, request, MailError::box_full);
    case EconomyResult::wrong_side: return answer(m, who, request, MailError::wrong_side);
    case EconomyResult::other_account: return answer(m, who, request, MailError::bag_error, not_same_account);
    case EconomyResult::item_not_found: return answer(m, who, request, request.kind == Kind::send ? MailError::bad_item : already_taken);
    case EconomyResult::version_conflict: return answer(m, who, request, already_taken);
    default: return answer(m, who, request, MailError::internal);
    }
}

// --- The letters he was shown ---

msg::MailEntry* letter_of(PostOffice& post, std::uint32_t mail)
{
    auto const at = std::ranges::find(post.letters, mail, &msg::MailEntry::mail);
    return at == post.letters.end() ? nullptr : &*at;
}

bool can_go_back(msg::MailEntry const& letter)
{
    return letter.sender_kind == msg::MailSenderKind::player && letter.sender != 0 && !letter.returned && !letter.cod_payment;
}

gen::ItemRow const* item_of(msg::MailEntry const& letter, std::uint32_t number)
{
    auto const& all = letter.items.item;
    if (client::before(Expansion::tbc)) // its client names none: there is one
        return all.empty() ? nullptr : &all.front();
    auto const at = std::ranges::find(all, number, &number_of_mailed);
    return at == all.end() ? nullptr : &*at;
}

Deal::Gain gain_of(msg::MailEntry const& letter, gen::ItemRow const& row)
{
    Deal::Gain out{.like = row, .moved = true, .whole = true};
    auto const take = [&](auto const& from, auto& to) {
        std::ranges::copy_if(from, std::back_inserter(to), [&](auto const& of) { return of.item_id == row.item_id; });
    };
    take(letter.items.item_enchantment, out.enchantments);
    take(letter.items.item_spell_charge, out.charges);
    take(letter.items.item_gift, out.gifts);
    return out;
}

std::uint32_t carried(MapCopy const& m, entt::entity who, std::int32_t entry)
{
    std::uint32_t out = 0;
    for (auto const& row : m.registry().get<Character>(who).rows.item)
        if (row.entry == entry)
            out += static_cast<std::uint32_t>(row.stack_count);
    return out;
}

// A line of its chat. The place is always said, and it is never one that it made: as the official servers say it of what comes out of a letter.
void tell_received(MapCopy const& m, entt::entity who, Deal const& deal, std::vector<Got> const& got)
{
    for (auto const& piece : got)
    {
        auto const& like = deal.gains[piece.gain].like;
        client::ItemPush push;
        push.player = m.ref(who).guid;
        push.from_npc = true;
        push.place = piece.place;
        push.item = static_cast<std::uint32_t>(like.entry);
        push.suffix = static_cast<std::uint32_t>(like.suffix_factor);
        push.random_property = like.random_property;
        push.count = piece.count;
        push.total = carried(m, who, like.entry);
        m.send(who, Opcode::SMSG_ITEM_PUSH_RESULT, client::write_item_push(push));
    }
}

// --- What is asked of the store ---

// False: it was refused, and answered.
bool ask_the_store(MapCopy& m, entt::entity who, MailRequest const& request, PostAction const& action, Deal deal, std::vector<std::uint64_t> leaving = {})
{
    auto& post = post_of(m, who);
    auto const& handlers = m.shared().handlers;
    if (!handlers.post || !handlers.post(static_cast<Guid>(m.ref(who).guid), action))
    {
        answer(m, who, request, MailError::internal);
        return false;
    }
    post.doing = request;
    post.holds = true;
    post.deal = std::move(deal);
    post.leaving = std::move(leaving);
    return true;
}

// Why this item may not go by mail: none, it may.
struct Why
{
    MailError error = MailError::none;
    std::uint32_t bag_error = 0;
};
Why why_not_sent(MapCopy& m, entt::entity who, items::Holdings const& all, Held const* held, bool with_price, bool& own_only)
{
    auto const bad = Why{MailError::bad_item};
    auto const bound = client::since(Expansion::tbc) ? Why{MailError::bag_error, mail_bound_item} : bad;
    if (held == nullptr || !held->placed || held->fixed || held->shown || all.of_bank(held->place))
        return bad;
    auto const& rows = m.registry().get<Character>(who).rows;
    auto const row = std::ranges::find(rows.item, static_cast<std::int64_t>(held->id), &gen::ItemRow::item_id);
    if (row == rows.item.end() || std::ranges::contains(rows.item_loot, row->item_id, &gen::ItemLootRow::item_id))
        return bad; // or something is left in it
    auto const& kind = *held->kind;
    if (kind.bag() && std::ranges::contains(rows.item, row->item_id, &gen::ItemRow::container))
        return bad;
    if (held->place.bag == Spot::own && held->place.slot < slot::bag_end) // worn: as if it was taken off. A bag in its slot is not
        if (held->place.slot >= slot::equipment_end || (m.get(who, Field::UNIT_FIELD_FLAGS) & held_back) != 0)
            return bad;
    if (client::since(Expansion::wotlk) && (kind.flags & bound_to_account) != 0)
        own_only = own_only || held->bound;
    else if (held->bound || kind.bonding == binds_when_picked_up || kind.bonding == binds_for_a_quest)
        return bound;
    if ((kind.flags & conjured) != 0 || row->duration_s.value_or(0) != 0)
        return bound;
    if (with_price && (row->flags & wrapped_bit) != 0)
        return {MailError::wrapped_with_a_price};
    return {};
}

// The races that he may write to, a bit each; 0: all.
std::uint32_t races_of(MapCopy const& m, entt::entity who)
{
    auto const& shared = m.shared();
    if (shared.game.of(Rule::mail_both_sides) != 0 || m.registry().get<Client>(who).account.security >= game_master)
        return 0;
    auto const side = m.registry().get<Player>(who).side;
    std::uint32_t out = 0;
    for (std::uint8_t race = 1; race <= 32; ++race)
        if (auto const its = shared.tables->race(shared.version, race); its && its->side == side)
            out |= 1U << (race - 1U);
    return out;
}

void send(MapCopy& m, entt::entity who, MailRequest const& request)
{
    auto const& written = request.written;
    auto const refuse = [&](MailError error, std::uint32_t bag_error = 0) { answer(m, who, request, error, bag_error); };
    if (written.too_many)
        return refuse(MailError::too_many_items);
    if (written.to.empty() || written.to.size() > msg::max_name_bytes || link::sanitize_text(written.to, written.to.size()) != written.to)
        return refuse(MailError::nobody);
    auto const& character = m.registry().get<Character>(who);
    if (link::fold_case(written.to) == link::fold_case(character.identity.name))
        return refuse(MailError::to_oneself);
    if ((written.money != 0 && written.price != 0) || (written.price != 0 && written.items.empty()) || written.money > most_money || written.price > most_money)
        return refuse(MailError::internal); // no client asks for that
    auto const postage = std::llround(m.shared().game.of(Rule::mail_price)) * static_cast<std::int64_t>(std::max<std::size_t>(written.items.size(), 1));
    if (character.progress.money < postage + written.money)
        return refuse(MailError::no_money);
    if (!written.items.empty() && !items_known(m.shared()))
        return refuse(MailError::bad_item);

    msg::MailSend out;
    out.recipient = written.to;
    // A client keeps so many bytes, the store so many characters.
    out.subject = link::sanitize_text(written.subject, std::min(msg::max_mail_subject, client::max_mail_subject_bytes));
    out.body = link::sanitize_text(written.body, std::min(msg::max_mail_body, client::max_mail_body_bytes));
    // As one, or for himself: a game master plays too.
    bool const from_master = (m.get(who, Field::PLAYER_FLAGS) & player_flag::game_master) != 0;
    out.stationery = from_master ? client::masters_stationery : client::plain_stationery;
    out.money = written.money;
    out.cod = written.price;
    out.postage = static_cast<std::uint32_t>(postage);
    out.item_limit = static_cast<std::uint8_t>(client::max_mail_items());
    out.mailbox_limit = static_cast<std::uint16_t>(std::llround(m.shared().game.of(Rule::mail_box_size)));
    out.races = races_of(m, who);
    Deal deal{.money = -(postage + written.money)};
    std::vector<std::uint64_t> leaving;
    if (!written.items.empty())
    {
        auto const all = holdings(m, who);
        auto const& own = m.registry().get<Inventory>(who).items;
        for (auto const guid : written.items)
        {
            auto const item = std::ranges::find(own, guid, &OwnItem::guid);
            auto const held = item == own.end() ? all.items().end() : std::ranges::find(all.items(), item->id, &Held::id);
            auto const why = why_not_sent(m, who, all, held == all.items().end() ? nullptr : &*held, written.price != 0, out.own_only);
            if (why.error != MailError::none)
                return refuse(why.error, why.bag_error);
            if (std::ranges::contains(leaving, held->id))
                return refuse(MailError::bad_item); // twice
            auto const& row = *std::ranges::find(character.rows.item, static_cast<std::int64_t>(held->id), &gen::ItemRow::item_id);
            out.items.push_back({.item = held->id,
                .location = {.kind = msg::OwnerKind::character, .owner = m.ref(who).guid, .container = static_cast<std::uint64_t>(row.container), .slot = static_cast<std::uint16_t>(row.slot)},
                .count = held->count});
            leaving.push_back(held->id);
            deal.losses.push_back({.item = held->id});
        }
    }
    auto const delay = static_cast<std::uint32_t>(std::llround(m.shared().game.of(Rule::mail_delay)));
    bool const old = client::before(Expansion::tbc); // where nobody has his own letters at once, and money takes as long as items
    out.deliver_in = !written.items.empty() || (old && written.money != 0) ? delay : 0;
    out.own_deliver_in = old ? out.deliver_in : 0;
    // A player's letter stays a day more in 3.3.5a: so the official servers showed it.
    out.expire_in = written.price != 0 ? seconds(m, Rule::mail_days_with_price)
                    : from_master      ? seconds(m, Rule::mail_days_from_master)
                                       : seconds(m, Rule::mail_days) + (client::since(Expansion::wotlk) ? day : 0);
    (void)ask_the_store(m, who, request, out, std::move(deal), std::move(leaving));
}

void take_money(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    if (letter.money == 0)
        return answer(m, who, request, already_taken);
    Deal const deal{.money = letter.money};
    if (m.registry().get<Character>(who).progress.money > most_money - deal.money)
        return answer(m, who, request, items::Refusal{Error::too_much_money, 0, 0});
    (void)ask_the_store(m, who, request, msg::MailTakeMoney{.receiver = {}, .mail = letter.mail, .money = letter.money}, deal);
}

void take_item(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    auto const* const row = item_of(letter, request.asked.item);
    if (row == nullptr)
        return answer(m, who, request, already_taken);
    Deal deal{.gains = {gain_of(letter, *row)}, .money = -std::int64_t{letter.cod}};
    auto const where = where_it_goes(m, who, deal);
    if (!where)
        return answer(m, who, request, where.error());
    msg::MailTakeItem out;
    out.mail = letter.mail;
    out.item = {.item = static_cast<std::uint64_t>(row->item_id),
        .location = {.kind = msg::OwnerKind::mail, .owner = letter.mail, .container = 0, .slot = static_cast<std::uint16_t>(row->slot)}, .count = static_cast<std::uint32_t>(row->stack_count)};
    out.to = {.kind = msg::OwnerKind::character, .owner = m.ref(who).guid, .container = where->container, .slot = where->slot};
    out.onto = where->onto;
    out.onto_count = where->onto_count;
    out.cod = letter.cod;
    out.expire_in = seconds(m, Rule::mail_days); // of the letter that pays who sent it
    (void)ask_the_store(m, who, request, out, std::move(deal));
}

void give_back(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    if (!can_go_back(letter))
        return answer(m, who, request, MailError::internal);
    (void)ask_the_store(m, who, request,
        msg::MailReturn{.receiver = {}, .mail = letter.mail, .expire_in = seconds(m, Rule::mail_days) + (client::since(Expansion::wotlk) ? day : 0)},
        {});
}

void erase(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    // With what is left in it, only where its client has no way to send it back: it asked its player.
    bool const something = letter.money != 0 || !letter.items.item.empty();
    if (letter.cod != 0 || (something && can_go_back(letter)))
        return answer(m, who, request, MailError::internal);
    (void)ask_the_store(m, who, request, msg::MailDelete{.receiver = {}, .mail = letter.mail, .with_all = something}, {});
}

void mark_read(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    if (letter.read)
        return;
    auto const keep = client::before(Expansion::tbc) ? seconds(m, Rule::mail_days_read) : 0;
    (void)ask_the_store(m, who, request, msg::MailRead{.receiver = {}, .mail = letter.mail, .keep = keep, .copied = false}, {});
}

void copy_text(MapCopy& m, entt::entity who, MailRequest const& request, msg::MailEntry const& letter)
{
    if (letter.text == 0 || letter.copied || letter.stationery == client::masters_stationery) // no client asks for the last
        return answer(m, who, request, MailError::internal);
    auto paper = fresh(m, static_cast<std::uint32_t>(std::llround(m.shared().game.of(Rule::mail_copy_item))), 1);
    if (!paper || m.shared().goods.ids.left() == 0)
        return answer(m, who, request, MailError::internal);
    paper->like.text_id = static_cast<std::int64_t>(letter.text);
    if (letter.sender_kind == msg::MailSenderKind::player && letter.sender != 0)
        paper->like.creator_id = static_cast<std::int32_t>(letter.sender);
    if (client::since(Expansion::wotlk)) // the others see it by its text
        paper->like.flags |= readable_bit;
    Deal deal{.gains = {std::move(*paper)}};
    if (auto const where = where_it_goes(m, who, deal); !where)
        return answer(m, who, request, where.error());
    (void)ask_the_store(m, who, request, msg::MailRead{.receiver = {}, .mail = letter.mail, .keep = 0, .copied = true}, std::move(deal));
}

void list(MapCopy& m, entt::entity who, MailRequest const& request)
{
    auto const& handlers = m.shared().handlers;
    if (!handlers.look)
        return answer(m, who, request, MailError::internal);
    auto& post = post_of(m, who);
    post.doing = request;
    post.holds = false;
    post.listing = ++post.last_question;
    msg::MailList out;
    out.limit = static_cast<std::uint16_t>(std::llround(m.shared().game.of(Rule::mail_shown)));
    out.with_text = client::since(Expansion::wotlk);
    handlers.look(static_cast<Guid>(m.ref(who).guid), post.listing, out);
}

void carry_out(MapCopy& m, entt::entity who, MailRequest const& request)
{
    auto const mailbox = request.kind == Kind::send ? request.written.mailbox : request.asked.mailbox;
    if (request.bad || !at_mailbox(m, who, mailbox))
        return answer(m, who, request, MailError::internal);
    if (request.kind == Kind::list)
        return list(m, who, request);
    if (request.kind == Kind::send)
        return send(m, who, request);
    auto const* const found = letter_of(post_of(m, who), request.asked.mail);
    if (found == nullptr)
        return answer(m, who, request, MailError::internal);
    auto const letter = *found;
    switch (request.kind)
    {
    case Kind::take_money: return take_money(m, who, request, letter);
    case Kind::take_item: return take_item(m, who, request, letter);
    case Kind::mark_read: return mark_read(m, who, request, letter);
    case Kind::give_back: return give_back(m, who, request, letter);
    case Kind::erase: return erase(m, who, request, letter);
    case Kind::copy_text: return copy_text(m, who, request, letter);
    case Kind::send:
    case Kind::list: break;
    }
}

// The next ones, until one waits for the store.
void go_on(MapCopy& m, entt::entity who)
{
    auto& post = post_of(m, who);
    while (!post.doing && !post.waiting.empty())
    {
        auto const request = std::move(post.waiting.front());
        post.waiting.pop_front();
        carry_out(m, who, request);
    }
}

void ask(MapCopy& m, entt::entity who, MailRequest request)
{
    auto& post = post_of(m, who);
    if (post.waiting.size() >= most_waiting)
        return answer(m, who, request, MailError::internal);
    post.waiting.push_back(std::move(request));
    go_on(m, who);
}

// --- Done there ---

void done_here(MapCopy& m, entt::entity who, MailRequest const& request, Deal const& deal, std::vector<Got> const& got)
{
    auto& post = post_of(m, who);
    MailResult result{.mail = request.kind == Kind::send ? 0 : request.asked.mail, .action = action_of(request.kind)};
    if (request.kind == Kind::take_item)
    {
        result.item = request.asked.item;
        result.carried = carried(m, who, deal.gains.front().like.entry);
    }
    if (request.kind != Kind::mark_read)
        m.send(who, Opcode::SMSG_SEND_MAIL_RESULT, client::write_mail_result(result));
    if (!deal.gains.empty())
        tell_received(m, who, deal, got);

    auto* const letter = request.kind == Kind::send ? nullptr : letter_of(post, request.asked.mail);
    if (letter == nullptr)
        return;
    switch (request.kind)
    {
    case Kind::take_money: letter->money = 0; break;
    case Kind::take_item:
        letter->cod = 0;
        std::erase_if(letter->items.item, [&](gen::ItemRow const& row) { return row.item_id == deal.gains.front().like.item_id; });
        break;
    case Kind::mark_read: letter->read = true; break;
    case Kind::copy_text: letter->copied = true; break;
    case Kind::give_back:
    case Kind::erase: std::erase_if(post.letters, [&](auto const& one) { return one.mail == request.asked.mail; }); break;
    case Kind::send:
    case Kind::list: break;
    }
}

// --- The packets ---

template <Kind kind>
void on_asked(MapCopy& m, entt::entity who, Packet const& packet)
{
    MailRequest request{.kind = kind};
    auto const asked = kind == Kind::take_item ? client::read_mail_take_item(packet.body) : client::read_mail_asked(packet.body);
    if (asked)
        request.asked = *asked;
    request.bad = !asked;
    ask(m, who, std::move(request));
}

void on_list(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const mailbox = client::read_get_mail_list(packet.body);
    ask(m, who, {.kind = Kind::list, .asked = {.mailbox = mailbox.value_or(0)}, .written = {}, .bad = !mailbox});
}

void on_send(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto written = client::read_send_mail(packet.body);
    MailRequest request{.kind = Kind::send};
    request.bad = !written;
    if (written)
        request.written = std::move(*written);
    ask(m, who, std::move(request));
}

void on_next(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto const& handlers = m.shared().handlers;
    if (!handlers.look)
        return m.send(who, Opcode::MSG_QUERY_NEXT_MAIL_TIME, client::write_next_mail_time(client::no_mail));
    auto& post = post_of(m, who);
    handlers.look(static_cast<Guid>(m.ref(who).guid), ++post.last_question, msg::MailPending{});
}

void on_text(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_item_text_query(packet.body);
    if (!asked)
        return;
    auto& post = post_of(m, who);
    auto const& handlers = m.shared().handlers;
    std::uint64_t text = 0;
    if (!handlers.look || post.texts.size() >= most_texts || !may_read_text(m, who, *asked, text))
        return m.send(who, Opcode::SMSG_ITEM_TEXT_QUERY_RESPONSE, client::write_item_text(*asked, false, {}));
    post.texts[++post.last_question] = *asked;
    handlers.look(static_cast<Guid>(m.ref(who).guid), post.last_question, msg::ItemText{.text = text});
}

void leave(MapCopy& m, entt::entity who)
{
    m.shared().posts.erase(static_cast<Guid>(m.ref(who).guid));
}

} // namespace

PostOffice& post_of(MapCopy& m, entt::entity who)
{
    return m.shared().posts[static_cast<Guid>(m.ref(who).guid)];
}

bool is_at_the_post(MapCopy const& m, entt::entity who)
{
    auto const& posts = m.shared().posts;
    auto const at = posts.find(static_cast<Guid>(m.ref(who).guid));
    return at != posts.end() && at->second.doing && at->second.holds;
}

bool leaves_by_mail(MapCopy const& m, entt::entity who, std::uint64_t item)
{
    return is_at_the_post(m, who) && std::ranges::contains(m.shared().posts.at(static_cast<Guid>(m.ref(who).guid)).leaving, item);
}

bool mail_done(MapCopy& m, entt::entity who, msg::EconomyReply const* reply)
{
    auto& post = post_of(m, who);
    if (!post.doing || !post.holds)
        return reply == nullptr || reply->result != EconomyResult::ok;
    auto const request = *std::exchange(post.doing, std::nullopt); // from here on what he has may change again
    post.holds = false;
    post.leaving.clear();
    auto const deal = std::exchange(post.deal, {});
    if (reply == nullptr || reply->result != EconomyResult::ok)
    {
        answer(m, who, request, reply == nullptr ? EconomyResult::invalid : reply->result);
        go_on(m, who);
        return true;
    }
    auto const got = settle(m, who, deal);
    if (!got && request.kind != Kind::copy_text) // a copy is not in the letter: nothing is lost but paper
        return false;
    if (!got)
        answer(m, who, request, got.error());
    else
        done_here(m, who, request, deal, *got);
    go_on(m, who);
    return true;
}

void mail_answered(MapCopy& m, entt::entity who, std::uint64_t number, PostAnswer const& answer_)
{
    auto& post = post_of(m, who);
    if (post.doing && post.doing->kind == Kind::list && post.listing == number)
    {
        auto const request = *std::exchange(post.doing, std::nullopt);
        if (auto const* const box = std::get_if<msg::MailListReply>(&answer_); box != nullptr && box->result == msg::MailListResult::ok)
        {
            post.letters = box->mails;
            m.send(who, Opcode::SMSG_MAIL_LIST_RESULT, shown_list(m, *box));
        }
        else
            answer(m, who, request, MailError::internal);
        return go_on(m, who);
    }
    if (auto const asked = post.texts.extract(number))
    {
        auto const* const text = std::get_if<msg::ItemTextReply>(&answer_);
        return m.send(who, Opcode::SMSG_ITEM_TEXT_QUERY_RESPONSE,
            client::write_item_text(asked.mapped(), text != nullptr && text->found, text != nullptr ? std::string_view{text->text} : std::string_view{}));
    }
    auto const* const waiting = std::get_if<msg::MailSummary>(&answer_); // the store away: nothing is waited for
    m.send(who, Opcode::MSG_QUERY_NEXT_MAIL_TIME, waiting != nullptr ? shown_next(*waiting) : client::write_next_mail_time(client::no_mail));
}

void mail_noticed(MapCopy const& m, entt::entity who, msg::Notice const& notice)
{
    if (notice.kind == msg::NoticeKind::new_mail || notice.kind == msg::NoticeKind::mail_pending)
        m.send(who, Opcode::SMSG_RECEIVED_MAIL, client::write_received_mail(static_cast<float>(notice.delay)));
}

void mail(Subjects& to)
{
    to.packet(Opcode::CMSG_GET_MAIL_LIST, &on_list);
    to.packet(Opcode::CMSG_SEND_MAIL, &on_send);
    to.packet(Opcode::CMSG_MAIL_TAKE_MONEY, &on_asked<Kind::take_money>);
    to.packet(Opcode::CMSG_MAIL_TAKE_ITEM, &on_asked<Kind::take_item>);
    to.packet(Opcode::CMSG_MAIL_MARK_AS_READ, &on_asked<Kind::mark_read>);
    to.packet(Opcode::CMSG_MAIL_RETURN_TO_SENDER, &on_asked<Kind::give_back>);
    to.packet(Opcode::CMSG_MAIL_DELETE, &on_asked<Kind::erase>);
    to.packet(Opcode::CMSG_MAIL_CREATE_TEXT_ITEM, &on_asked<Kind::copy_text>);
    to.packet(Opcode::MSG_QUERY_NEXT_MAIL_TIME, &on_next);
    to.packet(Opcode::CMSG_ITEM_TEXT_QUERY, &on_text);
    to.leaves(&leave);
}

} // namespace cm::map::world
