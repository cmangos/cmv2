// SPDX-License-Identifier: MIT
#include "game/client/packets/Mail.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace cm::client
{

using link::Expansion;

namespace
{

// A client of 3.3.5a takes no packet longer than this; the others are spared the same.
constexpr std::size_t longest_packet = 32'000;
constexpr std::size_t most_mails = 255; // a u8

std::size_t enchantments() noexcept
{
    return since(Expansion::wotlk) ? 7 : 6;
}

// What a mail is from, when a number follows that says who.
bool has_number(MailFrom from) noexcept
{
    return from != MailFrom::player && (since(Expansion::wotlk) ? from <= MailFrom::nobody : from < MailFrom::nobody);
}

void write_sender(bytes::Writer& w, MailShown const& mail)
{
    if (mail.from == MailFrom::player)
        w.u64(mail.sender);
    else if (has_number(mail.from))
        w.u32(static_cast<std::uint32_t>(mail.sender));
}

std::vector<std::uint8_t> write_old(MailShown const& mail)
{
    bytes::Writer w{128};
    w.u32(mail.mail);
    w.u8(static_cast<std::uint8_t>(mail.from));
    write_sender(w, mail);
    w.cstring(fit(mail.subject, max_mail_subject_bytes));
    w.u32(mail.text);
    w.u32(0); // its package
    w.u32(mail.stationery);
    auto const item = mail.items.empty() ? MailItem{.count = 0} : mail.items.front();
    w.u32(item.entry);
    w.u32(item.enchantments.front().id);
    w.i32(item.random_property);
    w.u32(item.suffix);
    w.u8(static_cast<std::uint8_t>(std::min<std::uint32_t>(item.count, 0xFF)));
    w.i32(item.charges);
    w.u32(item.max_durability);
    w.u32(item.durability);
    w.u32(mail.money);
    w.u32(mail.price);
    w.u32(mail.flags);
    w.f32(mail.days);
    w.u32(mail.template_id);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_new(MailShown const& mail)
{
    bool const has_body = since(Expansion::wotlk);
    bytes::Writer w{256};
    w.u32(mail.mail);
    w.u8(static_cast<std::uint8_t>(mail.from));
    write_sender(w, mail);
    w.u32(mail.price);
    if (!has_body)
        w.u32(mail.text);
    w.u32(0); // its package
    w.u32(mail.stationery);
    w.u32(mail.money);
    w.u32(mail.flags);
    w.f32(mail.days);
    w.u32(mail.template_id);
    w.cstring(fit(mail.subject, max_mail_subject_bytes));
    if (has_body)
        w.cstring(fit(mail.body, max_mail_body_bytes));
    auto const count = std::min(mail.items.size(), max_mail_items());
    w.u8(static_cast<std::uint8_t>(count));
    for (auto const& item : std::span{mail.items}.first(count))
    {
        w.u8(item.slot);
        w.u32(item.item);
        w.u32(item.entry);
        for (std::size_t i = 0; i < enchantments(); ++i)
        {
            auto const& one = item.enchantments.at(i);
            w.u32(one.id);
            w.u32(one.duration);
            w.u32(one.charges);
        }
        w.i32(item.random_property);
        w.u32(item.suffix);
        if (has_body)
            w.u32(item.count);
        else
            w.u8(static_cast<std::uint8_t>(std::min<std::uint32_t>(item.count, 0xFF)));
        w.i32(item.charges);
        w.u32(item.max_durability);
        w.u32(item.durability);
        if (has_body)
            w.u8(0); // 1: its lock is open
    }
    auto const all = std::move(w).take();
    bytes::Writer out{all.size() + 2};
    out.u16(static_cast<std::uint16_t>(all.size() + 2)); // no client reads it; the official servers count these two bytes
    out.bytes(all);
    return std::move(out).take();
}

template <class T>
cm::expected<T, std::string> read_whole(bytes::Reader const& r, std::string_view name, T out)
{
    if (!r.ok())
        return cm::unexpected(std::string{name} + ": too short");
    return out;
}

} // namespace

std::size_t max_mail_items() noexcept
{
    return since(Expansion::tbc) ? 12 : 1;
}

cm::expected<MailWritten, std::string> read_send_mail(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MailWritten out;
    out.mailbox = r.u64();
    out.to = r.cstring(longest_packet);
    out.subject = r.cstring(longest_packet);
    out.body = r.cstring(longest_packet);
    out.stationery = r.u32();
    out.package = r.u32();
    if (before(Expansion::tbc))
    {
        if (auto const item = r.u64(); item != 0)
            out.items.push_back(item);
    }
    else
    {
        auto const count = r.u8();
        out.too_many = count > max_mail_items();
        if (out.too_many)
            return read_whole(r, "CMSG_SEND_MAIL", std::move(out));
        for (unsigned i = 0; i < count; ++i)
        {
            (void)r.u8(); // where it was in the window: they are shown one after the other
            out.items.push_back(r.u64());
        }
    }
    out.money = r.u32();
    out.price = r.u32();
    return read_whole(r, "CMSG_SEND_MAIL", std::move(out));
}

std::vector<std::uint8_t> write_send_mail(MailWritten const& mail)
{
    bytes::Writer w{128};
    w.u64(mail.mailbox);
    w.cstring(mail.to);
    w.cstring(mail.subject);
    w.cstring(mail.body);
    w.u32(mail.stationery);
    w.u32(mail.package);
    if (before(Expansion::tbc))
        w.u64(mail.items.empty() ? 0 : mail.items.front());
    else
    {
        w.u8(static_cast<std::uint8_t>(mail.items.size()));
        for (std::size_t i = 0; i < mail.items.size(); ++i)
        {
            w.u8(static_cast<std::uint8_t>(i));
            w.u64(mail.items[i]);
        }
    }
    w.u32(mail.money);
    w.u32(mail.price);
    w.u64(0);
    w.u8(0);
    return std::move(w).take();
}

cm::expected<std::uint64_t, std::string> read_get_mail_list(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const mailbox = r.u64();
    return read_whole(r, "CMSG_GET_MAIL_LIST", mailbox);
}

cm::expected<MailAsked, std::string> read_mail_asked(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MailAsked out;
    out.mailbox = r.u64();
    out.mail = r.u32();
    return read_whole(r, "a request about a letter", out);
}

cm::expected<MailAsked, std::string> read_mail_take_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MailAsked out;
    out.mailbox = r.u64();
    out.mail = r.u32();
    if (since(Expansion::tbc))
        out.item = r.u32();
    return read_whole(r, "CMSG_MAIL_TAKE_ITEM", out);
}

std::vector<std::uint8_t> write_mail_asked(MailAsked const& asked, std::size_t zeros)
{
    bytes::Writer w{20};
    w.u64(asked.mailbox);
    w.u32(asked.mail);
    for (std::size_t i = 0; i < zeros; ++i)
        w.u8(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_mail_take_item(MailAsked const& asked)
{
    bytes::Writer w{16};
    w.u64(asked.mailbox);
    w.u32(asked.mail);
    if (since(Expansion::tbc))
        w.u32(asked.item);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_mail_list(std::span<const MailShown> mails, std::uint32_t total)
{
    bytes::Writer all{1024};
    std::uint8_t count = 0;
    for (auto const& mail : mails.first(std::min(mails.size(), most_mails)))
    {
        auto const one = before(Expansion::tbc) ? write_old(mail) : write_new(mail);
        if (all.size() + one.size() > longest_packet)
            break;
        all.bytes(one);
        ++count;
    }
    auto const shown = std::move(all).take();
    bytes::Writer w{shown.size() + 5};
    if (since(Expansion::wotlk))
        w.u32(std::max<std::uint32_t>(total, count));
    w.u8(count);
    w.bytes(shown);
    return std::move(w).take();
}

cm::expected<MailList, std::string> read_mail_list(std::span<const std::uint8_t> body)
{
    bool const old = before(Expansion::tbc);
    bool const has_body = since(Expansion::wotlk);
    bytes::Reader r{body};
    MailList out;
    std::optional<std::uint32_t> const total = has_body ? std::optional{r.u32()} : std::nullopt;
    auto const count = r.u8();
    for (unsigned n = 0; n < count && r.ok(); ++n)
    {
        MailShown mail;
        if (!old)
            (void)r.u16();
        mail.mail = r.u32();
        mail.from = static_cast<MailFrom>(r.u8());
        if (mail.from == MailFrom::player)
            mail.sender = r.u64();
        else if (has_number(mail.from))
            mail.sender = r.u32();
        if (old)
        {
            mail.subject = r.cstring(longest_packet);
            mail.text = r.u32();
            (void)r.u32();
            mail.stationery = r.u32();
            MailItem item;
            item.entry = r.u32();
            item.enchantments.front().id = r.u32();
            item.random_property = r.i32();
            item.suffix = r.u32();
            item.count = r.u8();
            item.charges = r.i32();
            item.max_durability = r.u32();
            item.durability = r.u32();
            if (item.entry != 0)
                mail.items.push_back(item);
            mail.money = r.u32();
            mail.price = r.u32();
            mail.flags = r.u32();
            mail.days = r.f32();
            mail.template_id = r.u32();
            out.mails.push_back(std::move(mail));
            continue;
        }
        mail.price = r.u32();
        if (!has_body)
            mail.text = r.u32();
        (void)r.u32();
        mail.stationery = r.u32();
        mail.money = r.u32();
        mail.flags = r.u32();
        mail.days = r.f32();
        mail.template_id = r.u32();
        mail.subject = r.cstring(longest_packet);
        if (has_body)
            mail.body = r.cstring(longest_packet);
        auto const items = r.u8();
        for (unsigned i = 0; i < items && r.ok(); ++i)
        {
            MailItem item;
            item.slot = r.u8();
            item.item = r.u32();
            item.entry = r.u32();
            for (std::size_t k = 0; k < enchantments(); ++k)
            {
                auto& one = item.enchantments.at(k);
                one.id = r.u32();
                one.duration = r.u32();
                one.charges = r.u32();
            }
            item.random_property = r.i32();
            item.suffix = r.u32();
            item.count = has_body ? r.u32() : r.u8();
            item.charges = r.i32();
            item.max_durability = r.u32();
            item.durability = r.u32();
            if (has_body)
                (void)r.u8();
            mail.items.push_back(item);
        }
        out.mails.push_back(std::move(mail));
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_MAIL_LIST_RESULT: not what its version reads"});
    out.total = total.value_or(static_cast<std::uint32_t>(out.mails.size()));
    return out;
}

std::vector<std::uint8_t> write_mail_result(MailResult const& result)
{
    bytes::Writer w{20};
    w.u32(result.mail);
    w.u32(static_cast<std::uint32_t>(result.action));
    w.u32(static_cast<std::uint32_t>(result.error));
    if (result.error == MailError::bag_error)
        w.u32(result.bag_error);
    else if (since(Expansion::tbc) && result.action == MailAction::take_item && result.error == MailError::none)
    {
        w.u32(result.item);
        w.u32(result.carried);
    }
    return std::move(w).take();
}

cm::expected<MailResult, std::string> read_mail_result(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MailResult out;
    out.mail = r.u32();
    out.action = static_cast<MailAction>(r.u32());
    out.error = static_cast<MailError>(r.u32());
    if (out.error == MailError::bag_error)
        out.bag_error = r.u32();
    else if (since(Expansion::tbc) && out.action == MailAction::take_item && out.error == MailError::none)
    {
        out.item = r.u32();
        out.carried = r.u32();
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_SEND_MAIL_RESULT: not what its version reads"});
    return out;
}

std::vector<std::uint8_t> write_next_mail_time(float seconds, std::span<const MailSender> senders)
{
    constexpr std::size_t most = 3;
    bytes::Writer w{80};
    w.f32(seconds);
    if (before(Expansion::tbc))
        return std::move(w).take();
    auto const shown = senders.first(std::min(senders.size(), most));
    w.u32(static_cast<std::uint32_t>(shown.size()));
    for (auto const& one : shown)
    {
        bool const player = one.from == MailFrom::player;
        w.u64(player ? one.sender : 0);
        w.u32(player ? 0 : static_cast<std::uint32_t>(one.sender));
        w.u32(static_cast<std::uint32_t>(one.from));
        w.u32(one.stationery);
        w.f32(one.seconds);
    }
    return std::move(w).take();
}

cm::expected<NextMail, std::string> read_next_mail_time(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    NextMail out;
    out.seconds = r.f32();
    auto const count = since(Expansion::tbc) ? r.u32() : 0;
    for (std::uint32_t i = 0; i < count && r.ok(); ++i)
    {
        MailSender one;
        auto const player = r.u64();
        auto const other = r.u32();
        one.from = static_cast<MailFrom>(r.u32());
        one.sender = one.from == MailFrom::player ? player : other;
        one.stationery = r.u32();
        one.seconds = r.f32();
        out.senders.push_back(one);
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"MSG_QUERY_NEXT_MAIL_TIME: not what its version reads"});
    return out;
}

std::vector<std::uint8_t> write_received_mail(float seconds)
{
    bytes::Writer w{4};
    w.f32(seconds);
    return std::move(w).take();
}

cm::expected<TextAsked, std::string> read_item_text_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TextAsked out;
    if (before(Expansion::wotlk))
        out.text = r.u32();
    out.item = r.u64();
    return read_whole(r, "CMSG_ITEM_TEXT_QUERY", out);
}

std::vector<std::uint8_t> write_item_text_query(TextAsked const& asked)
{
    bytes::Writer w{12};
    if (before(Expansion::wotlk))
        w.u32(asked.text);
    w.u64(asked.item);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_item_text(TextAsked const& asked, bool found, std::string_view text)
{
    bytes::Writer w{text.size() + 10};
    if (before(Expansion::wotlk))
        w.u32(asked.text);
    else
    {
        w.u8(found ? 0 : 1);
        if (!found)
            return std::move(w).take();
        w.u64(asked.item);
    }
    w.cstring(fit(text, max_mail_body_bytes));
    return std::move(w).take();
}

} // namespace cm::client
