// SPDX-License-Identifier: MIT
// The mail as a client has it, with a store that is played here: what is refused without asking it, what it is asked, what becomes of what the player
// carries meanwhile and then.
#define BOOST_TEST_MODULE map_mail
#include <boost/test/included/unit_test.hpp>

#include "ItemsPlay.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Mail.h"
#include "game/client/packets/Vendor.h"
#include "map/world/Mail.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
namespace msg = link::msg;
using client::MailAction;
using client::MailError;
using client::MailResult;
using client::MailWritten;
using msg::EconomyResult;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::uint64_t mailbox = 0xF110ULL << 48U | std::uint64_t{142075} << 24U | 1U; // the first object of the map
constexpr std::int64_t letter_number = 77;

Character who()
{
    auto out = character();
    out.progress.money = 1000;
    put(out.rows, 15, sword);          // 1000, worn
    put(out.rows, 23, cloth, 3);       // 1001
    put(out.rows, 24, relic_one);      // 1002: binds when it is picked up
    put(out.rows, 25, shirt).flags = 1; // 1003: bound
    put(out.rows, 26, bag6);           // 1004
    put(out.rows, 19, bag4);           // 1005
    put(out.rows, 0, herb, 4, 1005);   // 1006, in that bag
    put(out.rows, 27, orb).duration_s = 60; // 1007: for a time
    put(out.rows, 28, blade).flags = 8; // 1008: wrapped
    return out;
}

struct Post : Play
{
    std::vector<PostAction> asked;
    std::vector<std::pair<std::uint64_t, PostQuestion>> questions;

    explicit Post(Expansion e, Character one = who()) : Play(e, std::move(one))
    {
        shared().handlers.post = [this](Guid, PostAction const& action) {
            asked.push_back(action);
            return true;
        };
        shared().handlers.look = [this](Guid, std::uint64_t number, PostQuestion const& question) { questions.emplace_back(number, question); };
        command(".mailbox");
    }
    std::uint64_t guid(std::int64_t id) const
    {
        for (auto const& item : m().registry().get<world::Inventory>(e()).items)
            if (item.id == static_cast<std::uint64_t>(id))
                return item.guid;
        return 1;
    }
    MailWritten letter(std::vector<std::uint64_t> items = {}) const
    {
        return {.mailbox = mailbox, .to = "Bob", .subject = "Hello", .body = "For you.", .items = std::move(items)};
    }
    // What is answered at once; nothing: the store is asked.
    std::optional<MailResult> said()
    {
        tick();
        for (auto const& one : sent)
            if (one.opcode == Opcode::SMSG_SEND_MAIL_RESULT)
                return client::read_mail_result(one.body).value();
        return std::nullopt;
    }
    std::optional<MailResult> write(MailWritten const& mail)
    {
        post(Opcode::CMSG_SEND_MAIL, client::write_send_mail(mail));
        return said();
    }
    std::optional<MailResult> request(Opcode opcode, std::uint32_t item = 0, std::uint64_t box = mailbox)
    {
        client::MailAsked const one{.mailbox = box, .mail = letter_number, .item = item};
        post(opcode, opcode == Opcode::CMSG_MAIL_TAKE_ITEM ? client::write_mail_take_item(one) : client::write_mail_asked(one));
        return said();
    }
    std::optional<MailResult> done(msg::EconomyReply const& reply = {.result = EconomyResult::ok})
    {
        BOOST_TEST(world->posted(1, &reply, now));
        return said();
    }
    std::optional<MailResult> refused(EconomyResult why) { return done({.result = why}); }
    // The letters that the store shows him.
    client::MailList shown(std::vector<msg::MailEntry> mails)
    {
        post(Opcode::CMSG_GET_MAIL_LIST, client::write_npc_guid(mailbox));
        BOOST_REQUIRE(!questions.empty());
        auto const total = static_cast<std::uint32_t>(mails.size());
        world->answered(1, questions.back().first, msg::MailListReply{.mails = std::move(mails), .total = total}, now);
        tick();
        for (auto const& one : sent)
            if (one.opcode == Opcode::SMSG_MAIL_LIST_RESULT)
                return client::read_mail_list(one.body).value();
        BOOST_FAIL("no list");
        return {};
    }
    static msg::MailEntry mail_of(std::vector<gen::ItemRow> items = {}, std::uint32_t money = 0)
    {
        msg::MailEntry out{.mail = letter_number, .sender = 2, .subject = "Hello", .text = 9, .money = money, .expire_in = 86'400};
        for (auto& row : items)
            row.slot = static_cast<std::int16_t>(out.items.item.size()), row.container = 0, out.items.item.push_back(row);
        return out;
    }
    static gen::ItemRow mailed(std::int64_t id, std::int32_t what, std::int32_t count = 1)
    {
        gen::ItemRow row;
        row.item_id = id;
        row.entry = what;
        row.stack_count = count;
        row.durability = 7;
        return row;
    }
    std::optional<client::ItemPush> push() const
    {
        for (auto const& one : sent)
            if (one.opcode == Opcode::SMSG_ITEM_PUSH_RESULT)
            {
                bytes::Reader r{one.body};
                client::ItemPush out;
                (void)r.u64();
                out.from_npc = r.u32() == 1;
                out.made = r.u32() == 1;
                (void)r.u32();
                out.place.bag = r.u8();
                out.place.slot = static_cast<std::uint8_t>(r.u32());
                out.item = r.u32();
                (void)r.u32();
                (void)r.u32();
                out.count = r.u32();
                return out;
            }
        return std::nullopt;
    }
    std::int64_t money() const { return m().registry().get<Character>(e()).progress.money; }
};

bool is(std::optional<MailResult> const& result, MailAction action, MailError error, std::uint32_t bag_error = 0)
{
    return result && result->action == action && result->error == error && result->bag_error == bag_error;
}

} // namespace

BOOST_AUTO_TEST_CASE(what_is_refused_without_the_store)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            bool const old = version == Expansion::classic;
            auto const refused = [&](MailWritten const& mail, MailError error, std::uint32_t bag_error = 0) {
                BOOST_TEST(is(play.write(mail), MailAction::send, error, bag_error));
            };
            auto const with = [&](auto const& change, std::vector<std::uint64_t> items = {}) {
                auto out = play.letter(std::move(items));
                change(out);
                return out;
            };
            refused(with([](auto& mail) { mail.to = ""; }), MailError::nobody);
            refused(with([](auto& mail) { mail.to = "pLAYER"; }), MailError::to_oneself);
            refused(with([](auto& mail) { mail.money = 971; }), MailError::no_money); // and 30 for the letter
            refused(with([](auto& mail) { mail.money = 0xFFFFFFFF; }), MailError::internal);
            refused(with([](auto& mail) { mail.price = 5; }), MailError::internal); // for nothing
            refused(with([](auto& mail) { mail.mailbox = 5; }), MailError::internal);
            auto const bound = old ? MailError::bad_item : MailError::bag_error;
            auto const why = old ? 0U : 72U;
            refused(play.letter({0x4000000000000999}), MailError::bad_item);
            refused(play.letter({play.guid(1002)}), bound, why);
            refused(play.letter({play.guid(1003)}), bound, why);
            refused(play.letter({play.guid(1007)}), bound, why);
            refused(play.letter({play.guid(1005)}), MailError::bad_item); // a bag in its place, and something in it
            refused(with([](auto& mail) { mail.price = 5; }, {play.guid(1008)}), MailError::wrapped_with_a_price);
            if (!old)
            {
                refused(play.letter({play.guid(1001), play.guid(1001)}), MailError::bad_item);
                refused(play.letter(std::vector<std::uint64_t>(13, play.guid(1001))), MailError::too_many_items);
            }
            play.set(Field::UNIT_FIELD_FLAGS, 0x00080000); // it fights
            refused(play.letter({play.guid(1000)}), MailError::bad_item);
            play.set(Field::UNIT_FIELD_HEALTH, 0);
            refused(play.letter(), MailError::internal);
            BOOST_TEST(play.asked.empty());
            BOOST_TEST(play.money() == 1000);
        }
}

BOOST_AUTO_TEST_CASE(a_letter_is_sent_and_nothing_else_moves_meanwhile)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            bool const old = version == Expansion::classic;
            auto mail = play.letter({play.guid(1006)});
            mail.money = 200;
            BOOST_TEST(!play.write(mail));
            BOOST_REQUIRE(play.asked.size() == 1U);
            auto const& out = std::get<msg::MailSend>(play.asked.front());
            BOOST_TEST(out.recipient == "Bob");
            BOOST_TEST(out.postage == 30U);
            BOOST_TEST(out.money == 200U);
            BOOST_TEST((out.items == std::vector{msg::ItemExpected{1006, {msg::OwnerKind::character, 1, 1005, 0}, 4}}));
            BOOST_TEST(out.item_limit == (old ? 1 : 12));
            BOOST_TEST(out.deliver_in == 3600U);
            BOOST_TEST(out.own_deliver_in == (old ? 3600U : 0U));
            BOOST_TEST(out.expire_in == (version == Expansion::wotlk ? 31U : 30U) * 86'400U);

            // Its request is not answered: what he has stays.
            BOOST_TEST(play.swap_own(23, 30) == static_cast<int>(Refused::not_now));
            BOOST_TEST(!play.settle({.money = 5}).has_value());
            BOOST_TEST(!play.settle({.gains = {play.gain(shirt, 1)}}).has_value());
            BOOST_TEST(play.money() == 1000);
            BOOST_TEST(!play.write(mail)); // a second click waits
            BOOST_TEST(play.asked.size() == 1U);

            auto const first = play.done();
            BOOST_TEST(is(first, MailAction::send, MailError::none));
            BOOST_TEST(play.money() == 770);
            BOOST_TEST(play.entry(19, 0) == 0);
            BOOST_TEST(play.asked.size() == 1U); // the second one found it gone
            BOOST_TEST(std::ranges::count(play.sent, Opcode::SMSG_SEND_MAIL_RESULT, &Sent::opcode) == 2);
            BOOST_TEST(play.swap_own(23, 30) == 0);
        }
}

BOOST_AUTO_TEST_CASE(what_the_store_refuses)
{
    Post play{Expansion::tbc};
    auto const asks = [&](EconomyResult why, MailError error, std::uint32_t bag_error = 0) {
        BOOST_TEST(!play.write(play.letter({play.guid(1001)})));
        BOOST_TEST(is(play.refused(why), MailAction::send, error, bag_error));
    };
    asks(EconomyResult::recipient_not_found, MailError::nobody);
    asks(EconomyResult::mailbox_full, MailError::box_full);
    asks(EconomyResult::wrong_side, MailError::wrong_side);
    asks(EconomyResult::other_account, MailError::bag_error, 82);
    asks(EconomyResult::item_not_found, MailError::bad_item);
    asks(EconomyResult::not_enough_money, MailError::no_money);
    BOOST_TEST(!play.write(play.letter()));
    BOOST_TEST(play.world->posted(1, nullptr, play.now)); // it was never done
    BOOST_TEST(is(play.said(), MailAction::send, MailError::internal));
    BOOST_TEST(play.money() == 1000);
    BOOST_TEST(play.count(own, 23) == 3);
    play.shared().handlers.post = [](Guid, PostAction const&) { return false; };
    BOOST_TEST(is(play.write(play.letter()), MailAction::send, MailError::internal));
    BOOST_TEST(play.swap_own(23, 30) == 0);
}

BOOST_AUTO_TEST_CASE(whom_one_may_write_to)
{
    Post play{Expansion::tbc};
    auto const races = [&] {
        play.asked.clear();
        (void)play.write(play.letter());
        auto const out = std::get<msg::MailSend>(play.asked.at(0)).races;
        (void)play.done();
        return out;
    };
    BOOST_TEST(races() == 0U); // a game master
    play.world->set_account(1, {.security = 0}, play.now);
    BOOST_TEST(races() == ((1U << 0U) | (1U << 2U) | (1U << 3U) | (1U << 6U) | (1U << 10U))); // human, dwarf, night elf, gnome, draenei
    rules::Rules both;
    BOOST_REQUIRE(both.set(rules::Rule::mail_both_sides, 1));
    play.world->set_rules(both);
    BOOST_TEST(races() == 0U);
}

// As one while he shows himself as one, as himself else.
BOOST_AUTO_TEST_CASE(a_game_master_writes)
{
    constexpr std::uint32_t day = 86'400;
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            auto const written = [&](MailWritten const& mail) {
                play.asked.clear();
                (void)play.write(mail);
                auto const out = std::get<msg::MailSend>(play.asked.at(0));
                (void)play.refused(EconomyResult::recipient_not_found);
                return std::pair{out.stationery, out.expire_in / day};
            };
            auto const plain = std::pair<std::uint16_t, std::uint32_t>{41, version == Expansion::wotlk ? 31 : 30};
            BOOST_TEST((written(play.letter()) == plain));
            play.command(".gm on");
            play.command(".gm on");
            BOOST_TEST((play.m().get(play.e(), client::Field::PLAYER_FLAGS) & 8U) != 0U);
            BOOST_TEST((written(play.letter()) == std::pair<std::uint16_t, std::uint32_t>{61, 90}));
            auto sold = play.letter({play.guid(1001)});
            sold.price = 5;
            BOOST_TEST((written(sold) == std::pair<std::uint16_t, std::uint32_t>{61, 3}));
            play.command(".gm");
            BOOST_TEST((play.m().get(play.e(), client::Field::PLAYER_FLAGS) & 8U) == 0U);
            BOOST_TEST((written(play.letter()) == plain));
            // No copy is made of the text of one.
            auto letter = Post::mail_of();
            letter.stationery = 61;
            BOOST_TEST(play.shown({letter}).mails.at(0).stationery == 61U);
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_CREATE_TEXT_ITEM), MailAction::copy_text, MailError::internal));
        }
}

BOOST_AUTO_TEST_CASE(what_is_in_a_letter_is_taken_once)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            bool const old = version == Expansion::classic;
            auto letter = Post::mail_of({Post::mailed(500, cloth, 2)}, 40);
            letter.cod = 0;
            auto const list = play.shown({letter});
            BOOST_REQUIRE(list.mails.size() == 1U);
            auto const& seen = list.mails.front();
            BOOST_TEST(seen.sender == 2U);
            BOOST_TEST(seen.money == 40U);
            BOOST_TEST(seen.days == 1.0F);
            BOOST_TEST(seen.flags == client::mail_flag::has_text);
            BOOST_REQUIRE(seen.items.size() == 1U);
            BOOST_TEST(seen.items.front().count == 2U);
            auto const number = seen.items.front().item;

            // 3 and 2 make a stack of 5: on it, all of it.
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_ITEM, number));
            auto const& out = std::get<msg::MailTakeItem>(play.asked.at(0));
            BOOST_TEST(out.onto == 1001U);
            BOOST_TEST(out.onto_count == 3U);
            BOOST_TEST((out.to == msg::ItemLocation{msg::OwnerKind::character, 1, 0, 23}));
            auto const taken = play.done();
            BOOST_TEST(is(taken, MailAction::take_item, MailError::none));
            if (!old)
                BOOST_TEST(taken->carried == 5U);
            BOOST_TEST(play.count(own, 23) == 5);
            auto const line = play.push();
            BOOST_REQUIRE(line.has_value());
            BOOST_TEST(line->from_npc);
            BOOST_TEST(!line->made);
            BOOST_TEST(line->count == 2U);
            BOOST_TEST(line->place.slot == 23);
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_TAKE_ITEM, number), MailAction::take_item, static_cast<MailError>(13)));

            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_MONEY));
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_MONEY));
            BOOST_TEST(is(play.done(), MailAction::take_money, MailError::none));
            BOOST_TEST(play.money() == 1040);
            BOOST_TEST(play.asked.size() == 2U); // the second click was answered alone
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_DELETE));
            BOOST_TEST(!std::get<msg::MailDelete>(play.asked.back()).with_all);
            BOOST_TEST(is(play.done(), MailAction::erase, MailError::none));
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_DELETE), MailAction::erase, MailError::internal));
        }
}

// A stack is never shared out; the item keeps its number, and all that hangs on it.
BOOST_AUTO_TEST_CASE(what_does_not_fit_on_a_stack_goes_apart)
{
    Post play{Expansion::wotlk};
    auto letter = Post::mail_of({Post::mailed(500, cloth, 4), Post::mailed(501, sword)});
    letter.items.item_enchantment.push_back({.item_id = 501, .enchant_slot = 0, .enchantment_id = 1900});
    auto const list = play.shown({letter});
    BOOST_TEST(list.mails.at(0).items.at(1).enchantments.at(0).id == 1900U);
    BOOST_TEST(list.mails.at(0).items.at(1).durability == 7U);
    BOOST_TEST(list.mails.at(0).items.at(1).max_durability == 20U);
    BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_ITEM, list.mails.at(0).items.at(0).item));
    BOOST_TEST(std::get<msg::MailTakeItem>(play.asked.back()).onto == 0U);
    BOOST_TEST(play.done()->carried == 7U);
    BOOST_TEST(play.count(own, 23) == 3);
    BOOST_TEST(play.count(own, 29) == 4);
    BOOST_TEST(play.at(own, 29)->item_id == 500);
    BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_ITEM, list.mails.at(0).items.at(1).item));
    BOOST_TEST(is(play.done(), MailAction::take_item, MailError::none));
    BOOST_TEST(play.at(own, 30)->item_id == 501);
    BOOST_TEST(std::ranges::contains(play.rows().item_enchantment, 501, &gen::ItemEnchantmentRow::item_id));
}

BOOST_AUTO_TEST_CASE(what_cannot_be_taken_or_done)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            auto dear = Post::mail_of({Post::mailed(500, sword)});
            dear.cod = 1001;
            (void)play.shown({dear});
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_TAKE_ITEM, 1), MailAction::take_item, MailError::no_money));
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_DELETE), MailAction::erase, MailError::internal));
            dear.cod = 1000;
            (void)play.shown({dear});
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_TAKE_ITEM, 1));
            BOOST_TEST(is(play.done(), MailAction::take_item, MailError::none));
            BOOST_TEST(play.money() == 0);

            auto unique = Post::mail_of({Post::mailed(501, relic_one)}); // it has one
            unique.returned = true;
            (void)play.shown({unique});
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_TAKE_ITEM, 1), MailAction::take_item, MailError::bag_error, static_cast<std::uint32_t>(Refused::too_many)));
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_RETURN_TO_SENDER), MailAction::give_back, MailError::internal)); // it did already
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_DELETE));
            BOOST_TEST(std::get<msg::MailDelete>(play.asked.back()).with_all);
            BOOST_TEST(is(play.done(), MailAction::erase, MailError::none));

            (void)play.shown({Post::mail_of({Post::mailed(502, sword)})});
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_DELETE), MailAction::erase, MailError::internal)); // it is to be sent back
            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_RETURN_TO_SENDER));
            BOOST_TEST(is(play.done(), MailAction::give_back, MailError::none));
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_TAKE_ITEM, 1), MailAction::take_item, MailError::internal));

            auto const rich = static_cast<std::uint32_t>(0x7FFFFFFF);
            (void)play.shown({Post::mail_of({}, rich)});
            BOOST_TEST(play.settle({.money = 1}).has_value());
            auto const full = play.request(Opcode::CMSG_MAIL_TAKE_MONEY);
            BOOST_TEST((version == Expansion::classic ? is(full, MailAction::take_money, MailError::internal) : is(full, MailAction::take_money, MailError::bag_error, 77)));
        }
}

BOOST_AUTO_TEST_CASE(every_request_is_answered_far_from_a_mailbox)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            (void)play.shown({Post::mail_of({}, 40)});
            for (auto const& [opcode, action] : {std::pair{Opcode::CMSG_MAIL_TAKE_MONEY, MailAction::take_money}, {Opcode::CMSG_MAIL_TAKE_ITEM, MailAction::take_item},
                     {Opcode::CMSG_MAIL_DELETE, MailAction::erase}, {Opcode::CMSG_MAIL_RETURN_TO_SENDER, MailAction::give_back}, {Opcode::CMSG_MAIL_CREATE_TEXT_ITEM, MailAction::copy_text}})
            {
                BOOST_TEST(is(play.request(opcode, 1, 1), action, MailError::internal));
                play.post(opcode, {1, 2}); // not even a letter
                BOOST_TEST(is(play.said(), action, MailError::internal));
            }
            play.questions.clear();
            play.post(Opcode::CMSG_GET_MAIL_LIST, client::write_npc_guid(1));
            play.tick();
            auto const list = std::ranges::find(play.sent, Opcode::SMSG_MAIL_LIST_RESULT, &Sent::opcode);
            BOOST_REQUIRE((list != play.sent.end()));
            BOOST_TEST(client::read_mail_list(list->body)->mails.empty());
            BOOST_TEST(play.questions.empty());
            BOOST_TEST(play.asked.empty());
            // The box goes with who put it down.
            play.m().put(play.e(), {.x = 50});
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_TAKE_MONEY), MailAction::take_money, MailError::internal));
        }
}

BOOST_AUTO_TEST_CASE(the_text_of_a_letter)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            auto const old = version != Expansion::wotlk;
            Post play{version};
            auto const more = std::make_shared<Tables>();
            more->set_item_cards(version, gamedata::ItemCards::parse(std::string{cards} + "8383\tPlain Letter\t\tdisplay_id=1 stackable=1\n").value());
            play.world->set_tables(more);
            auto entry = Post::mail_of();
            entry.body = "See you.";
            auto const list = play.shown({entry});
            BOOST_TEST(std::get<msg::MailList>(play.questions.back().second).with_text == !old);
            BOOST_TEST(list.mails.at(0).body == (old ? "" : "See you."));
            BOOST_TEST(list.mails.at(0).text == (old ? 9U : 0U));

            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_MARK_AS_READ));
            auto const& read = std::get<msg::MailRead>(play.asked.back());
            BOOST_TEST(read.keep == (version == Expansion::classic ? 3U * 86'400U : 0U));
            BOOST_TEST(!play.done()); // no client waits for that

            BOOST_TEST(!play.request(Opcode::CMSG_MAIL_CREATE_TEXT_ITEM));
            BOOST_TEST(std::get<msg::MailRead>(play.asked.back()).copied);
            BOOST_TEST(is(play.done(), MailAction::copy_text, MailError::none));
            auto const* const paper = play.at(own, 29);
            BOOST_REQUIRE(paper != nullptr);
            BOOST_TEST(paper->entry == 8383);
            BOOST_TEST(paper->text_id.value_or(0) == 9);
            BOOST_TEST(paper->creator_id.value_or(0) == 2);
            BOOST_TEST(is(play.request(Opcode::CMSG_MAIL_CREATE_TEXT_ITEM), MailAction::copy_text, MailError::internal));

            // One reads what one has, and nothing else.
            auto const asks = [&](client::TextAsked const& asked) {
                play.questions.clear();
                play.post(Opcode::CMSG_ITEM_TEXT_QUERY, client::write_item_text_query(asked));
                play.tick();
                return !play.questions.empty();
            };
            BOOST_TEST(asks({.text = 9, .item = play.guid(paper->item_id)}));
            play.world->answered(1, play.questions.back().first, msg::ItemTextReply{true, "See you."}, play.now);
            play.tick();
            BOOST_TEST(std::ranges::count(play.sent, Opcode::SMSG_ITEM_TEXT_QUERY_RESPONSE, &Sent::opcode) == 1);
            BOOST_TEST(!asks({.text = 10, .item = play.guid(1001)}));
            BOOST_TEST(std::ranges::count(play.sent, Opcode::SMSG_ITEM_TEXT_QUERY_RESPONSE, &Sent::opcode) == 1);
        }
}

BOOST_AUTO_TEST_CASE(what_waits_for_him)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            Post play{version};
            auto const told = [&](PostAnswer const& answer) {
                play.post(Opcode::MSG_QUERY_NEXT_MAIL_TIME, {});
                play.world->answered(1, play.questions.back().first, answer, play.now);
                play.tick();
                auto const at = std::ranges::find(play.sent, Opcode::MSG_QUERY_NEXT_MAIL_TIME, &Sent::opcode);
                BOOST_REQUIRE((at != play.sent.end()));
                return client::read_next_mail_time(at->body).value();
            };
            BOOST_TEST(told({}).seconds == -86400.0F);
            BOOST_TEST(told(msg::MailSummary{}).seconds == -86400.0F);
            msg::MailSummary some{.unread = 1, .next_pending = true, .next_in = 60};
            some.waiting = {{.sender = 3, .arrives_in = 60}, {.kind = msg::MailSenderKind::auction_house, .sender_entry = 2, .stationery = 62, .since = 5}};
            auto const now = told(some);
            BOOST_TEST(now.seconds == 0.0F);
            if (version != Expansion::classic)
            {
                BOOST_REQUIRE(now.senders.size() == 2U);
                BOOST_TEST((now.senders.at(0) == client::MailSender{client::MailFrom::player, 3, 41, 60}));
                BOOST_TEST((now.senders.at(1) == client::MailSender{client::MailFrom::auction, 2, 62, -5}));
            }
            some.unread = 0;
            BOOST_TEST(told(some).seconds == 60.0F);

            play.world->noticed(1, {.kind = msg::NoticeKind::mail_pending, .delay = 3600});
            play.tick();
            auto const at = std::ranges::find(play.sent, Opcode::SMSG_RECEIVED_MAIL, &Sent::opcode);
            BOOST_REQUIRE((at != play.sent.end()));
            BOOST_TEST((at->body == client::write_received_mail(3600)));
        }
}

// He goes to another map meanwhile, or the answer finds him in the middle of something: it is done all the same.
BOOST_AUTO_TEST_CASE(what_he_does_meanwhile_changes_nothing)
{
    Post play{Expansion::tbc};
    BOOST_TEST(!play.write(play.letter({play.guid(1001)})));
    play.world->packet(1, client::wire(Opcode::CMSG_MESSAGECHAT).value(), {}, play.now);
    play.command(".additem 38"); // refused
    BOOST_TEST(play.entry(own, 29) == 0);
    BOOST_TEST(play.destroy(own, 23) == static_cast<int>(Refused::not_now));
    BOOST_TEST(is(play.done(), MailAction::send, MailError::none));
    BOOST_TEST(play.entry(own, 23) == 0);
    BOOST_TEST(play.notes.empty());
}
