// SPDX-License-Identifier: MIT
#include "vault/db/Mail.h"

#include "vault/db/Ids.h"
#include "vault/db/Names.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
using msg::EconomyResult;
using msg::MailSenderKind;
using store::Error;
using Outcome = cm::expected<Effects, Refused>;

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

struct Letter
{
    std::int64_t id = 0;
    std::int64_t realm = 0;
    std::int64_t receiver = 0;
    MailSenderKind sender_kind = MailSenderKind::player;
    std::optional<std::int64_t> sender; // a player
    std::int64_t stationery = 41;
    std::string subject;
    std::optional<std::int64_t> text;
    std::int64_t money = 0;
    std::int64_t price = 0; // cash on delivery
    bool returned = false;
    bool payment = false;   // of a cash on delivery
    std::int64_t deliver_at = 0;
    std::int64_t expire_at = 0;
    std::optional<std::int64_t> sender_entry{}; // which auction house

    // By who receives it. What was sent back, or pays for something, goes no further.
    [[nodiscard]] bool can_go_back() const { return sender_kind == MailSenderKind::player && sender && !returned && !payment; }
    [[nodiscard]] Holder holder() const { return {HolderKind::mail, id, realm}; }
};

template <class... Args>
cm::expected<std::vector<Letter>, Error> letters(store::Database& db, std::string_view where, Args const&... args)
{
    std::vector<Letter> out;
    auto const read = store::each_row(
        db.query(std::format("SELECT mail_id, realm_id, receiver_id, sender_kind, sender_character_id, stationery, subject, text_id, money, cod, "
                             "is_returned, is_cod_payment, deliver_at, expire_at FROM mail WHERE {}",
                     where),
            args...),
        [&](store::Statement const& row) {
            out.push_back({row.int64(0), row.int64(1), row.int64(2), static_cast<MailSenderKind>(row.int64(3)), row.optional_int64(4), row.int64(5),
                row.text(6), row.optional_int64(7), row.int64(8), row.int64(9), row.int64(10) != 0, row.int64(11) != 0, row.int64(12), row.int64(13)});
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// In the mailbox of who asks, and arrived. What he sees may be old: it went back since, or it was deleted.
cm::expected<Letter, Refused> in_the_mailbox(store::Database& db, Acting const& by, std::uint64_t mail)
{
    auto found = letters(db, "mail_id = ? AND receiver_id = ? AND realm_id = ? AND deliver_at <= ?", to_db(mail), by.character, by.map.realm, by.now);
    if (!found)
        return broken(found.error());
    if (found->empty())
        return refuse(EconomyResult::version_conflict, std::format("mail {} is not in its mailbox", mail));
    return std::move(found->front());
}

cm::expected<bool, Error> lives(store::Database& db, std::int64_t realm, std::int64_t character)
{
    auto const there =
        db.scalar_int64("SELECT 1 FROM character_identity WHERE character_id = ? AND realm_id = ? AND deleted_at IS NULL", character, realm);
    if (!there)
        return cm::unexpected(there.error());
    return there->has_value();
}

// Its number is given here.
cm::expected<std::int64_t, Refused> add(store::Database& db, Letter letter)
{
    auto const taken = take_ids(db, IdKind::mail);
    if (!taken)
        return broken(taken.error());
    auto const& id = *taken;
    if (!id)
        return refuse(EconomyResult::limit_reached, "no number is left for a mail");
    letter.id = *id;
    if (auto const holder = add_holder(db, letter.holder()); !holder)
        return broken(holder.error());
    auto const written = db.exec("INSERT INTO mail (mail_id, realm_id, receiver_id, sender_kind, sender_character_id, stationery, subject, "
                                 "text_id, money, cod, is_cod_payment, deliver_at, expire_at, sender_entry) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        letter.id, letter.realm, letter.receiver, letter.sender_kind, letter.sender, letter.stationery, letter.subject, letter.text,
        letter.money, letter.price, letter.payment, letter.deliver_at, letter.expire_at, letter.sender_entry);
    if (!written)
        return broken(written.error());
    return letter.id;
}

// With its text, unless an item was made of it. An item still in it: the database refuses.
cm::expected<void, Error> remove(store::Database& db, Letter const& letter)
{
    if (auto const gone = db.exec("DELETE FROM mail WHERE mail_id = ?", letter.id); !gone)
        return cm::unexpected(gone.error());
    if (auto const gone = remove_holder(db, letter.holder()); !gone)
        return gone;
    return letter.text ? remove_unused_text(db, *letter.text) : cm::expected<void, Error>{};
}

// Whoever sent it is still there to take it back, deleted or not: once erased, there is nobody any more.
cm::expected<bool, Error> sender_is_there(store::Database& db, Letter const& letter)
{
    return db.scalar_int64("SELECT 1 FROM character_identity WHERE character_id = ? AND realm_id = ?", letter.sender.value_or(0), letter.realm)
        .transform([](auto const& one) { return one.has_value(); });
}

struct Two
{
    std::int64_t race = 0; // of the first
    bool one_account = false;
};
cm::expected<Two, Error> about_two(store::Database& db, std::int64_t first, std::int64_t second)
{
    Two out;
    auto const read = store::each_row(
        db.query("SELECT a.race, CASE WHEN a.account_id = b.account_id THEN 1 ELSE 0 END FROM character_identity a, character_identity b "
                 "WHERE a.character_id = ? AND b.character_id = ?",
            first, second),
        [&](store::Statement const& row) { out = {row.int64(0), row.int64(1) != 0}; });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// How long it stays where it goes back to: as long as it had here. One that never was here: a day at least, or it would be gone the
// next minute.
std::int64_t stays_there(Letter const& letter)
{
    return std::max<std::int64_t>(letter.expire_at - letter.deliver_at, 86'400);
}

// It goes where it came from, with all that is still in it, and nobody pays for that.
cm::expected<Told, Error> send_back(store::Database& db, Letter const& letter, std::int64_t arrives, std::int64_t stays)
{
    auto const sender = letter.sender.value_or(0);
    auto const turned = db.exec("UPDATE mail SET receiver_id = ?, sender_character_id = ?, is_returned = 1, is_read = 0, cod = 0, deliver_at = ?, "
                                "expire_at = ? WHERE mail_id = ?",
        sender, letter.receiver, arrives, arrives + stays, letter.id);
    if (!turned)
        return cm::unexpected(turned.error());
    return Told{static_cast<std::uint32_t>(sender), letter.id, static_cast<std::uint32_t>(letter.receiver), arrives};
}

cm::expected<std::int64_t, Error> items_in(store::Database& db, Letter const& letter)
{
    auto const count = db.scalar_int64("SELECT count(*) FROM item WHERE holder_kind = ? AND holder_id = ?", HolderKind::mail, letter.id);
    if (!count)
        return cm::unexpected(count.error());
    return count->value_or(0);
}

// --- What is asked ---

Outcome send(store::Database& db, Acting const& by, msg::MailSend const& wanted)
{
    if (wanted.items.size() > wanted.item_limit)
        return refuse(EconomyResult::invalid, std::format("{} items, and a mail takes {}", wanted.items.size(), wanted.item_limit));
    for (auto const& item : wanted.items)
        if (item.location.kind != msg::OwnerKind::character || item.location.owner != by.character)
            return refuse(EconomyResult::invalid, std::format("item {} is not the sender's", item.item));
    auto const found = db.scalar_int64(
        "SELECT character_id FROM character_name WHERE realm_id = ? AND name_key = ?", by.map.realm, name_key(wanted.recipient));
    if (!found)
        return broken(found.error());
    auto const& receiver = *found;
    if (!receiver)
        return refuse(EconomyResult::recipient_not_found, wanted.recipient);
    auto const who = about_two(db, *receiver, by.character);
    if (!who)
        return broken(who.error());
    // Returned, it would come back to the same mailbox, and be taken there as if it never had left.
    if (*receiver == by.character)
        return refuse(EconomyResult::invalid, "a mail to oneself");
    if (wanted.mailbox_limit != 0)
    {
        auto const has = db.scalar_int64("SELECT count(*) FROM mail WHERE receiver_id = ?", *receiver);
        if (!has)
            return broken(has.error());
        if (has->value_or(0) >= wanted.mailbox_limit)
            return refuse(EconomyResult::mailbox_full, wanted.recipient);
    }
    if (wanted.races != 0 && (who->race < 1 || who->race > 32 || (wanted.races >> (who->race - 1) & 1U) == 0))
        return refuse(EconomyResult::wrong_side, wanted.recipient);
    if (wanted.own_only && !who->one_account)
        return refuse(EconomyResult::other_account, wanted.recipient);

    Letter letter;
    letter.realm = by.map.realm;
    letter.receiver = *receiver;
    letter.sender = by.character;
    letter.stationery = wanted.stationery;
    letter.subject = wanted.subject;
    letter.money = wanted.money;
    letter.price = wanted.cod;
    letter.deliver_at = by.now + (who->one_account ? wanted.own_deliver_in : wanted.deliver_in);
    letter.expire_at = letter.deliver_at + wanted.expire_in;
    if (!wanted.body.empty())
    {
        auto const taken = take_ids(db, IdKind::text);
        if (!taken)
            return broken(taken.error());
        auto const& text = *taken;
        if (!text)
            return refuse(EconomyResult::limit_reached, "no number is left for a text");
        auto const written = db.exec("INSERT INTO item_text (text_id, realm_id, body_text, created_at) VALUES (?, ?, ?, ?)", *text,
            by.map.realm, wanted.body, by.now);
        if (!written)
            return broken(written.error());
        letter.text = text;
    }
    auto const id = add(db, letter);
    if (!id)
        return cm::unexpected(id.error());
    letter.id = *id;

    Effects out;
    out.money = -(std::int64_t{wanted.money} + wanted.postage);
    out.price = wanted.postage;
    out.mails = {letter.id};
    out.record = letter.id;
    for (std::size_t i = 0; i < wanted.items.size(); ++i)
        out.moves.push_back({to_db(wanted.items[i].item), {letter.holder(), 0, static_cast<std::int64_t>(i)}});
    out.told.push_back({static_cast<std::uint32_t>(letter.receiver), letter.id, by.character, letter.deliver_at});
    return out;
}

Outcome take_item(store::Database& db, Acting const& by, msg::MailTakeItem const& wanted)
{
    auto const letter = in_the_mailbox(db, by, wanted.mail);
    if (!letter)
        return cm::unexpected(letter.error());
    auto const& from = wanted.item.location;
    if (from.kind != msg::OwnerKind::mail || from.owner != wanted.mail || wanted.to.kind != msg::OwnerKind::character ||
        wanted.to.owner != by.character)
        return refuse(EconomyResult::invalid, "from this mail to who receives it, nowhere else");
    if (letter->price != std::int64_t{wanted.cod})
        return refuse(EconomyResult::version_conflict, std::format("mail {} asks for {}", wanted.mail, letter->price));

    Effects out;
    out.record = letter->id;
    Holder const own{HolderKind::character, by.character, by.map.realm};
    if (wanted.onto != 0)
        out.stacks.push_back({to_db(wanted.item.item), to_db(wanted.onto)});
    else
        out.moves.push_back({to_db(wanted.item.item), {own, to_db(wanted.to.container), wanted.to.slot}});
    if (letter->price == 0)
        return out;
    auto const sender = letter->sender;
    if (!letter->can_go_back() || !sender)
        return refuse(EconomyResult::invalid, std::format("mail {} asks for money for nobody", wanted.mail));
    if (auto const paid = db.exec("UPDATE mail SET cod = 0 WHERE mail_id = ?", letter->id); !paid)
        return broken(paid.error());
    Letter payment;
    payment.realm = letter->realm;
    payment.receiver = *sender;
    payment.sender = by.character;
    payment.subject = letter->subject;
    payment.money = letter->price;
    payment.payment = true;
    payment.deliver_at = by.now;
    payment.expire_at = by.now + wanted.expire_in;
    auto const id = add(db, payment);
    if (!id)
        return cm::unexpected(id.error());
    out.money = -letter->price;
    out.mails = {*id};
    out.told.push_back({static_cast<std::uint32_t>(payment.receiver), *id, by.character, by.now});
    return out;
}

Outcome take_money(store::Database& db, Acting const& by, msg::MailTakeMoney const& wanted)
{
    auto const letter = in_the_mailbox(db, by, wanted.mail);
    if (!letter)
        return cm::unexpected(letter.error());
    if (wanted.money == 0 || letter->money != std::int64_t{wanted.money})
        return refuse(EconomyResult::version_conflict, std::format("there is {} in mail {}", letter->money, wanted.mail));
    if (auto const emptied = db.exec("UPDATE mail SET money = 0 WHERE mail_id = ?", letter->id); !emptied)
        return broken(emptied.error());
    Effects out;
    out.money = letter->money;
    out.record = letter->id;
    return out;
}

Outcome mark_read(store::Database& db, Acting const& by, msg::MailRead const& wanted)
{
    auto const letter = in_the_mailbox(db, by, wanted.mail);
    if (!letter)
        return cm::unexpected(letter.error());
    if (wanted.copied)
    {
        auto const copied = db.exec("UPDATE mail SET is_copied = 1 WHERE mail_id = ? AND is_copied = 0", letter->id);
        if (!copied)
            return broken(copied.error());
        if (*copied == 0)
            return refuse(EconomyResult::version_conflict, std::format("the text of mail {} was copied already", wanted.mail));
    }
    else
    {
        auto const until = wanted.keep == 0 || letter->price != 0 ? letter->expire_at : std::min(letter->expire_at, by.now + wanted.keep);
        if (auto const done = db.exec("UPDATE mail SET is_read = 1, expire_at = ? WHERE mail_id = ?", until, letter->id); !done)
            return broken(done.error());
    }
    Effects out;
    out.record = letter->id;
    return out;
}

Outcome give_back(store::Database& db, Acting const& by, msg::MailReturn const& wanted)
{
    auto const letter = in_the_mailbox(db, by, wanted.mail);
    if (!letter)
        return cm::unexpected(letter.error());
    if (!letter->can_go_back())
        return refuse(EconomyResult::invalid, std::format("mail {} does not go back", wanted.mail));
    auto const there = lives(db, letter->realm, letter->sender.value_or(0));
    if (!there)
        return broken(there.error());
    if (!*there)
        return refuse(EconomyResult::recipient_not_found, std::format("who sent mail {} is gone", wanted.mail));
    auto const items = items_in(db, *letter);
    if (!items)
        return broken(items.error());
    auto const who = about_two(db, *letter->sender, by.character);
    if (!who)
        return broken(who.error());
    auto const wait = *items == 0 ? 0U : who->one_account ? wanted.own_deliver_in : wanted.deliver_in;
    auto const told = send_back(db, *letter, by.now + wait, wanted.expire_in);
    if (!told)
        return broken(told.error());
    Effects out;
    out.record = letter->id;
    out.told = {*told};
    return out;
}

Outcome throw_away(store::Database& db, Acting const& by, msg::MailDelete const& wanted)
{
    auto const letter = in_the_mailbox(db, by, wanted.mail);
    if (!letter)
        return cm::unexpected(letter.error());
    auto const items = items_in(db, *letter);
    if (!items)
        return broken(items.error());
    if ((*items != 0 || letter->money != 0) && (!wanted.with_all || letter->price != 0))
        return refuse(EconomyResult::version_conflict, std::format("there is something left in mail {}", wanted.mail));
    if (auto const gone = destroy_items(db, letter->holder()).and_then([&] { return remove(db, *letter); }); !gone)
        return broken(gone.error());
    Effects out;
    out.price = letter->money; // nobody has it any more
    out.record = letter->id;
    return out;
}

template <class T>
Action about(T const& wanted, Outcome (*work)(store::Database&, Acting const&, T const&))
{
    Action out;
    out.by = wanted.receiver;
    out.mail = to_db(wanted.mail);
    out.work = [&wanted, work](store::Database& db, Acting const& by) { return work(db, by, wanted); };
    return out;
}

std::uint32_t seconds(std::int64_t left)
{
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(left, 0, std::numeric_limits<std::uint32_t>::max()));
}

} // namespace

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailSend const& wanted, std::int64_t now)
{
    Action action;
    action.by = wanted.sender;
    action.items = wanted.items;
    action.work = [&wanted](store::Database& on, Acting const& by) { return send(on, by, wanted); };
    return act(db, map, action, now);
}

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailTakeItem const& wanted, std::int64_t now)
{
    auto action = about(wanted, &take_item);
    action.items = {wanted.item};
    if (wanted.onto != 0)
        action.items.push_back({wanted.onto, wanted.to, wanted.onto_count});
    return act(db, map, action, now);
}

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailTakeMoney const& wanted, std::int64_t now)
{
    return act(db, map, about(wanted, &take_money), now);
}

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailRead const& wanted, std::int64_t now)
{
    return act(db, map, about(wanted, &mark_read), now);
}

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailReturn const& wanted, std::int64_t now)
{
    return act(db, map, about(wanted, &give_back), now);
}

cm::expected<Acted, Error> mail(store::Database& db, MapOf const& map, msg::MailDelete const& wanted, std::int64_t now)
{
    return act(db, map, about(wanted, &throw_away), now);
}

cm::expected<std::int64_t, Refused> put_letter(store::Database& db, HouseLetter const& wanted)
{
    constexpr std::int64_t stationery_of_the_house = 62;
    Letter letter;
    letter.realm = wanted.realm;
    letter.receiver = wanted.receiver;
    letter.sender_kind = MailSenderKind::auction_house;
    letter.sender_entry = static_cast<std::int64_t>(wanted.house);
    letter.stationery = stationery_of_the_house;
    letter.subject = wanted.subject;
    letter.money = wanted.money;
    letter.deliver_at = wanted.deliver_at;
    letter.expire_at = wanted.expire_at;
    return add(db, std::move(letter));
}

cm::expected<msg::MailListReply, Error> mailbox(store::Database& db, MapOf const& map, msg::MailList const& wanted, std::int64_t now)
{
    msg::MailListReply out;
    auto const may = may_read(db, map, wanted.character, wanted.epoch);
    if (!may)
        return cm::unexpected(may.error());
    switch (*may)
    {
    case Reads::yes: break;
    case Reads::not_found: out.result = msg::MailListResult::not_found; return out;
    case Reads::not_holder: out.result = msg::MailListResult::not_holder; return out;
    case Reads::stale_epoch: out.result = msg::MailListResult::stale_epoch; return out;
    }

    auto const arrived = db.scalar_int64("SELECT count(*) FROM mail WHERE receiver_id = ? AND deliver_at <= ?", wanted.character, now);
    if (!arrived)
        return cm::unexpected(arrived.error());
    out.total = static_cast<std::uint32_t>(arrived->value_or(0));
    auto const read = store::each_row(
        db.query("SELECT mail_id, sender_kind, sender_character_id, sender_entry, subject, text_id, stationery, mail_template_id, money, cod, "
                 "is_read, is_returned, is_copied, is_cod_payment, expire_at FROM mail WHERE receiver_id = ? AND deliver_at <= ? ORDER BY "
                 "deliver_at DESC, mail_id DESC LIMIT ?",
            wanted.character, now, wanted.limit),
        [&](store::Statement const& row) {
            auto& one = out.mails.emplace_back();
            one.mail = from_db(row.int64(0));
            one.sender_kind = static_cast<MailSenderKind>(row.int64(1));
            one.sender = static_cast<std::uint32_t>(row.optional_int64(2).value_or(0));
            one.sender_entry = static_cast<std::int32_t>(row.optional_int64(3).value_or(0));
            one.subject = row.text(4);
            one.text = from_db(row.optional_int64(5).value_or(0));
            one.stationery = static_cast<std::uint16_t>(row.int64(6));
            one.mail_template = static_cast<std::int32_t>(row.optional_int64(7).value_or(0));
            one.money = static_cast<std::uint32_t>(row.int64(8));
            one.cod = static_cast<std::uint32_t>(row.int64(9));
            one.read = row.int64(10) != 0;
            one.returned = row.int64(11) != 0;
            one.copied = row.int64(12) != 0;
            one.cod_payment = row.int64(13) != 0;
            one.expire_in = seconds(row.int64(14) - now);
        });
    if (!read)
        return cm::unexpected(read.error());
    std::size_t texts = 0;
    for (auto at = out.mails.begin(); wanted.with_text && at != out.mails.end(); ++at)
    {
        if (at->text == 0)
            continue;
        auto body = item_text(db, map.realm, to_db(at->text));
        if (!body)
            return cm::unexpected(body.error());
        if (texts += body->text.size(); texts > msg::max_list_text)
        {
            out.mails.erase(at, out.mails.end());
            break;
        }
        at->body = std::move(body->text);
    }
    for (auto& one : out.mails)
    {
        auto items = read_items(db, {HolderKind::mail, to_db(one.mail), map.realm});
        if (!items)
            return cm::unexpected(items.error());
        one.items = std::move(*items);
    }
    auto const later = store::each_row(
        db.query("SELECT count(*), min(deliver_at) FROM mail WHERE receiver_id = ? AND deliver_at > ?", wanted.character, now),
        [&](store::Statement const& row) {
            out.later = static_cast<std::uint32_t>(row.int64(0));
            out.next_in = row.is_null(1) ? 0 : seconds(row.int64(1) - now);
        });
    if (!later)
        return cm::unexpected(later.error());
    return out;
}

cm::expected<msg::MailSummary, Error> mail_summary(store::Database& db, std::int64_t character, std::int64_t now)
{
    msg::MailSummary out;
    auto const unread = db.scalar_int64("SELECT count(*) FROM mail WHERE receiver_id = ? AND deliver_at <= ? AND is_read = 0", character, now);
    if (!unread)
        return cm::unexpected(unread.error());
    auto const later = db.scalar_int64("SELECT min(deliver_at) FROM mail WHERE receiver_id = ? AND deliver_at > ?", character, now);
    if (!later)
        return cm::unexpected(later.error());
    auto const& next = *later;
    out.unread = static_cast<std::uint32_t>(unread->value_or(0));
    out.next_pending = next.has_value();
    out.next_in = next ? seconds(*next - now) : 0;
    return out;
}

cm::expected<msg::MailSummary, Error> mail_pending(store::Database& db, MapOf const& map, msg::MailPending const& wanted, std::int64_t now)
{
    auto const may = may_read(db, map, wanted.character, wanted.epoch);
    if (!may)
        return cm::unexpected(may.error());
    if (*may != Reads::yes)
        return msg::MailSummary{};
    auto out = mail_summary(db, wanted.character, now);
    if (!out)
        return out;
    auto const read = store::each_row(
        db.query("SELECT sender_kind, sender_character_id, sender_entry, stationery, deliver_at FROM mail WHERE receiver_id = ? AND is_read = 0 "
                 "ORDER BY deliver_at DESC, mail_id DESC",
            wanted.character),
        [&](store::Statement const& row) {
            msg::MailWaiting one{.kind = static_cast<MailSenderKind>(row.int64(0)), .sender = static_cast<std::uint32_t>(row.optional_int64(1).value_or(0)),
                .sender_entry = static_cast<std::int32_t>(row.optional_int64(2).value_or(0)), .stationery = static_cast<std::uint16_t>(row.int64(3)),
                .arrives_in = seconds(row.int64(4) - now), .since = seconds(now - row.int64(4))};
            bool const known = std::ranges::any_of(out->waiting, [&](msg::MailWaiting const& other) {
                return other.kind == one.kind && other.sender == one.sender && other.sender_entry == one.sender_entry;
            });
            if (!known && out->waiting.size() < msg::max_mail_waiting)
                out->waiting.push_back(one);
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<msg::ItemTextReply, Error> item_text(store::Database& db, std::int64_t realm, std::int64_t text)
{
    msg::ItemTextReply out;
    auto const read = store::each_row(
        db.query("SELECT body_text FROM item_text WHERE text_id = ? AND realm_id = ?", text, realm), [&](store::Statement const& row) {
            out.found = true;
            out.text = row.text(0);
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<bool, Error> some_are_too_old(store::Database& db, std::int64_t realm, std::int64_t now)
{
    auto const one = db.scalar_int64("SELECT 1 FROM mail WHERE realm_id = ? AND expire_at <= ? LIMIT 1", realm, now);
    if (!one)
        return cm::unexpected(one.error());
    return one->has_value();
}

cm::expected<TooOld, Error> clear_too_old(store::Database& db, std::int64_t realm, std::int64_t now, LookedAt const& after, std::int64_t limit)
{
    auto const old = letters(db, "realm_id = ? AND expire_at <= ? AND (expire_at > ? OR (expire_at = ? AND mail_id > ?)) ORDER BY expire_at, mail_id LIMIT ?",
        realm, now, after.expire_at, after.expire_at, after.id, limit);
    if (!old)
        return cm::unexpected(old.error());
    TooOld out;
    out.last = old->empty() ? after : LookedAt{old->back().expire_at, old->back().id};
    out.more = std::ssize(*old) == limit;
    for (auto const& letter : *old)
    {
        std::optional<Told> told; // it went back
        auto const wrong = done_or_damaged(db, [&]() -> cm::expected<void, Error> {
            auto const items = items_in(db, letter);
            if (!items)
                return cm::unexpected(items.error());
            auto const sender = sender_is_there(db, letter);
            if (!sender)
                return cm::unexpected(sender.error());
            if (letter.can_go_back() && *sender && (*items != 0 || letter.money != 0))
            {
                auto const sent = send_back(db, letter, now, stays_there(letter));
                if (!sent)
                    return cm::unexpected(sent.error());
                told = *sent;
                return {};
            }
            if (auto const gone = destroy_items(db, letter.holder()); !gone)
                return gone;
            return remove(db, letter);
        });
        if (!wrong)
            return cm::unexpected(wrong.error());
        if (auto const& why = *wrong)
            out.damaged.push_back({letter.id, *why});
        else if (told)
        {
            out.told.push_back(*told);
            ++out.returned;
        }
        else
            ++out.gone;
    }
    return out;
}

cm::expected<std::vector<Told>, Error> erase_mail(store::Database& db, std::int64_t character, std::int64_t now)
{
    std::vector<Told> told;
    auto const received = letters(db, "receiver_id = ? ORDER BY mail_id", character);
    if (!received)
        return cm::unexpected(received.error());
    for (auto const& letter : *received)
    {
        auto const items = items_in(db, letter);
        if (!items)
            return cm::unexpected(items.error());
        auto const sender = sender_is_there(db, letter);
        if (!sender)
            return cm::unexpected(sender.error());
        bool const not_his_yet = letter.price != 0 || letter.deliver_at > now;
        if (not_his_yet && letter.can_go_back() && *sender && (*items != 0 || letter.money != 0))
        {
            auto const back = send_back(db, letter, now, stays_there(letter));
            if (!back)
                return cm::unexpected(back.error());
            told.push_back(*back);
            continue;
        }
        if (auto const gone = destroy_items(db, letter.holder()).and_then([&] { return remove(db, letter); }); !gone)
            return cm::unexpected(gone.error());
    }
    // What is in them is still the sender's until it is paid for. The letter is of who received it.
    auto const unpaid = letters(db, "sender_character_id = ? AND cod <> 0 ORDER BY mail_id", character);
    if (!unpaid)
        return cm::unexpected(unpaid.error());
    for (auto const& letter : *unpaid)
    {
        if (letter.sender_kind != MailSenderKind::player)
            continue;
        if (auto const gone = destroy_items(db, letter.holder()); !gone)
            return cm::unexpected(gone.error());
        if (auto const free = db.exec("UPDATE mail SET cod = 0 WHERE mail_id = ?", letter.id); !free)
            return cm::unexpected(free.error());
    }
    return told;
}

} // namespace cm::vault
