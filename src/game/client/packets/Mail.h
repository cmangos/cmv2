// SPDX-License-Identifier: MIT
// The mail, between a client and the world. A client sends one request at a time, and no other before it is answered: each one has its
// answer, refused or not, or its mailbox is dead until it enters the world again. But those marked * ask for none.
//
//   CMSG_SEND_MAIL              u64 mailbox, text to, text subject, text body, u32 stationery, u32 package, the items, u32 money, u32 price,
//                               u64 0, u8 0. The items: 1.12.1 has one, u64 (0: none); then u8 how many, each: u8 slot, u64 item
//   CMSG_GET_MAIL_LIST          u64 mailbox. Answered by the list, never by a result
//   CMSG_MAIL_TAKE_MONEY        u64 mailbox, u32 letter
//   CMSG_MAIL_TAKE_ITEM         u64 mailbox, u32 letter, since 2.x u32 item, as the list names it
//   CMSG_MAIL_MARK_AS_READ *    u64 mailbox, u32 letter
//   CMSG_MAIL_RETURN_TO_SENDER  u64 mailbox, u32 letter, since 2.x u64 who sent it
//   CMSG_MAIL_DELETE            u64 mailbox, u32 letter, since 2.x u32 why: 0 its player, 1 it ignores who wrote, 2 and 3 it is empty now
//   CMSG_MAIL_CREATE_TEXT_ITEM  u64 mailbox, u32 letter, before 3.x u32 template
//   MSG_QUERY_NEXT_MAIL_TIME *  empty
//   CMSG_ITEM_TEXT_QUERY        u32 text, u64 letter or item; 3.3.5a: u64 item, for its letters come with their text
//
//   SMSG_MAIL_LIST_RESULT       since 3.x u32 how many there are; u8 how many follow, each:
//        1.12.1   u32 letter, u8 from what, who, text subject, u32 text, u32 package, u32 stationery, its item (u32 entry, u32 enchantment,
//                 u32 random property, u32 suffix, u8 count, u32 charges, u32 max durability, u32 durability), u32 money, u32 price, u32
//                 flags, f32 days left, u32 template
//        2.4.3    u16 its size, u32 letter, u8 from what, who, u32 price, u32 text, u32 package, u32 stationery, u32 money, u32 flags, f32
//                 days left, u32 template, text subject, u8 items, each: u8 slot, u32 item, u32 entry, 6 times (u32 enchantment, u32
//                 duration, u32 charges), u32 random property, u32 suffix, u8 count, u32 charges, u32 max durability, u32 durability
//        3.3.5a   the same without the number of its text, which is after the subject; 7 enchantments, u32 count, u8 unlocked
//        who: u64 a player, u32 anything else; a kind the client does not know has none
//   SMSG_SEND_MAIL_RESULT       u32 letter (0 when one is sent), u32 what was asked, u32 why not; then u32 InventoryError for a bag_error; since
//                               2.x, for an item taken: u32 item, u32 how many of it its player carries now
//   SMSG_RECEIVED_MAIL          f32 in how many seconds it can be read; 0: now
//   MSG_QUERY_NEXT_MAIL_TIME    f32 the same, below 0 when none is waited for; since 2.x u32 how many follow, 3 at most, each: u64 player, u32
//                               anything else, u32 from what, u32 stationery, f32 seconds, below 0 once it is there
//   SMSG_ITEM_TEXT_QUERY_RESPONSE  u32 text, text; 3.3.5a: u8 0, u64 item, text; or u8 1 when there is none
//   SMSG_SHOW_MAILBOX           3.3.5a: u64 mailbox. Before, only an object of the world opens the window
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// The places for items in a letter that one writes: its client has no more.
[[nodiscard]] std::size_t max_mail_items() noexcept; // 1 in 1.12.1, 12 then
// What its client keeps of a text, in bytes: a longer subject writes past it, a longer body loses all that follows in the packet.
inline constexpr std::size_t max_mail_subject_bytes = 255;
inline constexpr std::size_t max_mail_body_bytes = 7999;
inline constexpr std::uint32_t plain_stationery = 41; // the only one that the clients have without an item
// A game master's: the clients say that it comes from the company, whoever wrote it; it is not answered, and no copy is made of its text.
inline constexpr std::uint32_t masters_stationery = 61;

struct MailWritten
{
    std::uint64_t mailbox = 0;
    std::string to{};
    std::string subject{};
    std::string body{};
    std::uint32_t stationery = plain_stationery;
    std::uint32_t package = 0;
    std::vector<std::uint64_t> items{};
    std::uint32_t money = 0;
    std::uint32_t price = 0; // to be paid by who takes the items
    bool too_many = false;   // items: none was read, nor what follows

    friend bool operator==(MailWritten const&, MailWritten const&) = default;
};
[[nodiscard]] cm::expected<MailWritten, std::string> read_send_mail(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_send_mail(MailWritten const& mail); // a test's client

// Every other request.
struct MailAsked
{
    std::uint64_t mailbox = 0;
    std::uint32_t mail = 0;
    std::uint32_t item = 0;
};
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_get_mail_list(std::span<const std::uint8_t> body);
// What follows in its version is not read.
[[nodiscard]] cm::expected<MailAsked, std::string> read_mail_asked(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<MailAsked, std::string> read_mail_take_item(std::span<const std::uint8_t> body);
// Tests' clients: with what the version says after.
[[nodiscard]] std::vector<std::uint8_t> write_mail_asked(MailAsked const& asked, std::size_t zeros = 0);
[[nodiscard]] std::vector<std::uint8_t> write_mail_take_item(MailAsked const& asked);

enum class MailFrom : std::uint8_t
{
    player = 0,
    auction = 2,
    creature = 3,
    object = 4,
    nobody = 5, // before 3.x; the calendar then
};

namespace mail_flag
{
inline constexpr std::uint32_t read = 0x01;
inline constexpr std::uint32_t returned = 0x02;
inline constexpr std::uint32_t copied = 0x04;  // its text makes no more item
inline constexpr std::uint32_t payment = 0x08;
inline constexpr std::uint32_t has_text = 0x10;
} // namespace mail_flag

struct MailItem
{
    std::uint8_t slot = 0;
    std::uint32_t item = 0; // how its client asks for it
    std::uint32_t entry = 0;
    struct Enchantment
    {
        std::uint32_t id = 0;
        std::uint32_t duration = 0;
        std::uint32_t charges = 0;
        friend bool operator==(Enchantment const&, Enchantment const&) = default;
    };
    std::array<Enchantment, 7> enchantments{}; // the last one since 3.x
    std::int32_t random_property = 0;
    std::uint32_t suffix = 0;
    std::uint32_t count = 1;
    std::int32_t charges = 0;
    std::uint32_t max_durability = 0;
    std::uint32_t durability = 0;

    friend bool operator==(MailItem const&, MailItem const&) = default;
};

struct MailShown
{
    std::uint32_t mail = 0;
    MailFrom from = MailFrom::player;
    std::uint64_t sender = 0; // the GUID of a player, or the number of what it is
    std::string subject{};
    std::uint32_t text = 0;   // before 3.x: asked for with CMSG_ITEM_TEXT_QUERY
    std::string body{};         // since 3.x
    std::uint32_t stationery = plain_stationery;
    std::uint32_t money = 0;
    std::uint32_t price = 0;
    std::uint32_t flags = 0;
    float days = 0;
    std::uint32_t template_id = 0;
    std::vector<MailItem> items{}; // 1.12.1: the first

    friend bool operator==(MailShown const&, MailShown const&) = default;
};
// The first of them that one packet holds, 255 at most. `total`: how many there are.
[[nodiscard]] std::vector<std::uint8_t> write_mail_list(std::span<const MailShown> mails, std::uint32_t total);
struct MailList
{
    std::uint32_t total = 0; // before 3.x, those that follow
    std::vector<MailShown> mails{};
};
[[nodiscard]] cm::expected<MailList, std::string> read_mail_list(std::span<const std::uint8_t> body); // the tests

enum class MailAction : std::uint8_t
{
    send = 0,
    take_money = 1,
    take_item = 2,
    give_back = 3,
    erase = 4,
    copy_text = 5,
};
enum class MailError : std::uint8_t
{
    none = 0,
    bag_error = 1,
    to_oneself = 2,
    no_money = 3,
    nobody = 4,
    wrong_side = 5,
    internal = 6,
    box_full = 15,
    wrapped_with_a_price = 16, // since 2.x, as the next ones: in 1.12.1, the same words as internal
    too_many_items = 18,
    bad_item = 19,
};
struct MailResult
{
    std::uint32_t mail = 0;
    MailAction action = MailAction::send;
    MailError error = MailError::none;
    std::uint32_t bag_error = 0;
    std::uint32_t item = 0;
    std::uint32_t carried = 0;

    friend bool operator==(MailResult const&, MailResult const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_mail_result(MailResult const& result);
[[nodiscard]] cm::expected<MailResult, std::string> read_mail_result(std::span<const std::uint8_t> body); // the tests

inline constexpr float no_mail = -86400; // what the official servers say when none is waited for
struct MailSender
{
    MailFrom from = MailFrom::player;
    std::uint64_t sender = 0;
    std::uint32_t stationery = plain_stationery;
    float seconds = 0;

    friend bool operator==(MailSender const&, MailSender const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_next_mail_time(float seconds, std::span<const MailSender> senders = {});
struct NextMail
{
    float seconds = no_mail;
    std::vector<MailSender> senders{};
};
[[nodiscard]] cm::expected<NextMail, std::string> read_next_mail_time(std::span<const std::uint8_t> body); // the tests
[[nodiscard]] std::vector<std::uint8_t> write_received_mail(float seconds);

struct TextAsked
{
    std::uint32_t text = 0; // before 3.x
    std::uint64_t item = 0; // a letter too, before 3.x
};
[[nodiscard]] cm::expected<TextAsked, std::string> read_item_text_query(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_item_text_query(TextAsked const& asked); // a test's client
// Nothing is there: 3.3.5a is told so; before, an empty text.
[[nodiscard]] std::vector<std::uint8_t> write_item_text(TextAsked const& asked, bool found, std::string_view text);

} // namespace cm::client
