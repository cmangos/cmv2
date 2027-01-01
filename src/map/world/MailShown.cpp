// SPDX-License-Identifier: MIT
// The letters as a client is shown them.
#include "map/world/Mail.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
using client::Field;
using client::MailFrom;

namespace
{

constexpr float day = 86'400;

MailFrom from_what(msg::MailSenderKind kind)
{
    switch (kind)
    {
    case msg::MailSenderKind::auction_house: return MailFrom::auction;
    case msg::MailSenderKind::creature: return MailFrom::creature;
    case msg::MailSenderKind::game_object: return MailFrom::object;
    case msg::MailSenderKind::player:
    case msg::MailSenderKind::item:
    case msg::MailSenderKind::system: break; // 3.3.5a has no such kind: as a player that nobody knows
    }
    return MailFrom::player;
}

std::uint64_t who_sent(msg::MailSenderKind kind, std::uint32_t player, std::int32_t other)
{
    return from_what(kind) != MailFrom::player ? static_cast<std::uint32_t>(other) : kind == msg::MailSenderKind::player ? player : 0;
}

client::MailItem shown_item(MapCopy& m, gen::CharacterRows const& rows, gen::ItemRow const& row)
{
    auto const item = own_item(rows, row, facts_of(kind_of(m.shared(), row)), 0, 0, 0);
    client::MailItem out;
    out.slot = static_cast<std::uint8_t>(row.slot);
    out.item = number_of_mailed(row);
    out.entry = static_cast<std::uint32_t>(row.entry);
    for (auto const& of : rows.item_enchantment)
        if (of.item_id == row.item_id && of.enchantment_id > 0 && of.enchant_slot >= 0 && static_cast<std::size_t>(of.enchant_slot) < out.enchantments.size())
            out.enchantments.at(static_cast<std::size_t>(of.enchant_slot)) = {.id = static_cast<std::uint32_t>(of.enchantment_id),
                .duration = static_cast<std::uint32_t>(std::max<std::int64_t>(of.duration_ms, 0)), .charges = static_cast<std::uint32_t>(std::max<std::int64_t>(of.charges, 0))};
    out.random_property = row.random_property;
    out.suffix = static_cast<std::uint32_t>(row.suffix_factor);
    out.count = static_cast<std::uint32_t>(row.stack_count);
    out.charges = static_cast<std::int32_t>(item.fields.get(Field::ITEM_FIELD_SPELL_CHARGES));
    out.max_durability = item.fields.get(Field::ITEM_FIELD_MAXDURABILITY);
    out.durability = item.fields.get(Field::ITEM_FIELD_DURABILITY);
    return out;
}

client::MailShown shown(MapCopy& m, msg::MailEntry const& letter)
{
    namespace flag = client::mail_flag;
    client::MailShown out;
    out.mail = static_cast<std::uint32_t>(letter.mail);
    out.from = from_what(letter.sender_kind);
    out.sender = who_sent(letter.sender_kind, letter.sender, letter.sender_entry);
    out.subject = letter.subject;
    out.text = letter.text <= 0xFFFFFFFF ? static_cast<std::uint32_t>(letter.text) : 0;
    out.body = letter.body;
    out.stationery = letter.stationery;
    out.money = letter.money;
    out.price = letter.cod;
    // One that came back has no text to copy: as the official servers say it.
    out.flags = (letter.read ? flag::read : 0) | (letter.returned ? flag::returned : 0) | (letter.copied || (letter.returned && letter.text == 0) ? flag::copied : 0) |
                (letter.cod_payment ? flag::payment : 0) | (letter.text != 0 ? flag::has_text : 0);
    out.days = static_cast<float>(letter.expire_in) / day;
    out.template_id = static_cast<std::uint32_t>(std::max(letter.mail_template, 0));
    gen::CharacterRows rows; // own_item() reads an item among those of a character
    rows.item_enchantment = letter.items.item_enchantment;
    rows.item_spell_charge = letter.items.item_spell_charge;
    for (auto const& row : letter.items.item)
        out.items.push_back(shown_item(m, rows, row));
    std::ranges::sort(out.items, {}, &client::MailItem::slot);
    return out;
}

} // namespace

std::uint32_t number_of_mailed(gen::ItemRow const& item)
{
    return static_cast<std::uint32_t>(item.slot) + 1; // not 0. No other of the letter has it, and the clients ask for no more
}

std::vector<std::uint8_t> shown_list(MapCopy& m, msg::MailListReply const& box)
{
    std::vector<client::MailShown> all;
    all.reserve(box.mails.size());
    for (auto const& letter : box.mails)
        all.push_back(shown(m, letter));
    return client::write_mail_list(all, box.total);
}

std::vector<std::uint8_t> shown_next(msg::MailSummary const& waiting)
{
    std::vector<client::MailSender> senders;
    for (auto const& one : waiting.waiting)
        senders.push_back({.from = from_what(one.kind), .sender = who_sent(one.kind, one.sender, one.sender_entry), .stationery = one.stationery,
            .seconds = one.arrives_in != 0 ? static_cast<float>(one.arrives_in) : -static_cast<float>(one.since)});
    auto const when = waiting.unread != 0 ? 0.0F : waiting.next_pending ? static_cast<float>(waiting.next_in) : client::no_mail;
    return client::write_next_mail_time(when, senders);
}

// Of a letter he was shown, or of an item of his: nobody else's.
bool may_read_text(MapCopy& m, entt::entity who, client::TextAsked const& asked, std::uint64_t& text)
{
    auto const& rows = m.registry().get<Character>(who).rows.item;
    text = asked.text;
    if (client::since(link::Expansion::wotlk))
    {
        auto const& all = m.registry().get<Inventory>(who).items;
        auto const item = std::ranges::find(all, asked.item, &OwnItem::guid);
        auto const row = item == all.end() ? rows.end() : std::ranges::find(rows, static_cast<std::int64_t>(item->id), &gen::ItemRow::item_id);
        if (row == rows.end() || !row->text_id || *row->text_id <= 0)
            return false;
        text = static_cast<std::uint64_t>(*row->text_id);
        return true;
    }
    return text != 0 && (std::ranges::contains(post_of(m, who).letters, text, &msg::MailEntry::text) ||
                            std::ranges::any_of(rows, [&](gen::ItemRow const& row) { return row.text_id == static_cast<std::int64_t>(text); }));
}

} // namespace cm::map::world
