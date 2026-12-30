// SPDX-License-Identifier: MIT
// The trade between two players (world/Trade.h), without a store: what each client is told, what changes hands, what does not.
#define BOOST_TEST_MODULE map_trade
#include <boost/test/included/unit_test.hpp>

#include "map/tests/ItemsPlay.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Trade.h"
#include "map/world/Trade.h"
#include "map/world/Travel.h"

#include <format>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using gamedata::Places;

namespace
{

constexpr std::uint8_t first_slot = 23;

Character second(Guid guid = 2)
{
    auto out = character(guid);
    out.identity.name = "Other";
    return out;
}
gen::ItemRow& give(Character& who, std::uint8_t slot, std::int32_t entry, std::int32_t count = 1, std::int64_t container = 0)
{
    auto& row = put(who.rows, slot, entry, count, container);
    row.item_id += 100 * static_cast<std::int64_t>(who.identity.guid);
    return row;
}

struct Words
{
    std::vector<std::string> all;
    Words() = default;
    Words(std::initializer_list<std::string> given) : all(given) {}
    friend bool operator==(Words const&, Words const&) = default;
    friend std::ostream& operator<<(std::ostream& to, Words const& words)
    {
        for (auto const& one : words.all)
            to << one << "; ";
        return to;
    }
};

// The characters 1 and 2, side by side; what each client is told of their trade, in words.
struct Two : Play
{
    explicit Two(Expansion e, Character one = character(1), Character two = second(), bool keeps = false) : Play{e, std::move(one)}
    {
        if (keeps)
        {
            shared().handlers.together = [this](Guid a, Guid b, std::function<bool()> const& change) {
                ++asked_together;
                if (!store_is_there)
                    return false;
                kept_of = {a, b};
                return change();
            };
        }
        enter(std::move(two));
        look();
        told.clear();
    }
    void look()
    {
        tick();
        listen(sent);
        tick();
        listen(sent);
    }
    void listen(std::vector<Sent> const& all)
    {
        for (auto const& one : all)
            for (auto const session : one.to)
                note(static_cast<Guid>(session - 100), one);
    }
    void note(Guid who, Sent const& s)
    {
        bytes::Reader r{s.body};
        if (s.opcode == Opcode::SMSG_TRADE_STATUS)
        {
            auto const status = r.u32();
            auto word = std::to_string(status);
            if (status == 1)
                word += std::format(" {}", r.u64());
            if (status == 2 && expansion != Expansion::classic)
            {
                number[who] = r.u32();
                BOOST_TEST(number[who] != 0U);
            }
            if (status == 12)
            {
                word += std::format(" {}", r.u32());
                word += std::format(" {}", r.u8());
                r.u32();
            }
            BOOST_TEST(r.at_end());
            told[who].all.push_back(word);
        }
        else if (s.opcode == Opcode::SMSG_TRADE_STATUS_EXTENDED)
        {
            auto const offer = client::read_trade_offer(s.body).value();
            BOOST_TEST(offer.trade == number[who]);
            (offer.others ? theirs : its)[who] = offer;
            told[who].all.push_back(offer.others ? "theirs" : "its");
        }
        else if (s.opcode == Opcode::SMSG_ITEM_PUSH_RESULT)
            told[who].all.push_back(std::format("item {}", (r.u64(), r.u32(), r.u32(), r.u32(), r.u8(), r.u32(), r.u32())));
    }
    // What it is told at once.
    void say(Guid who, Opcode opcode, Bytes const& body = {})
    {
        auto const before = held.size();
        post(opcode, body, who);
        listen({held.begin() + static_cast<std::ptrdiff_t>(before), held.end()});
    }
    void turn()
    {
        auto const before = held.size();
        now += 100ms;
        world->turn(now);
        listen({held.begin() + static_cast<std::ptrdiff_t>(before), held.end()});
        sent = std::exchange(held, {});
        client.read(sent, 101);
    }
    void ask(Guid who, std::uint64_t whom) { say(who, Opcode::CMSG_INITIATE_TRADE, client::write_npc_guid(whom)); }
    void open()
    {
        ask(1, 2);
        say(2, Opcode::CMSG_BEGIN_TRADE);
        told.clear();
    }
    void show(Guid who, std::uint8_t place, std::uint8_t slot, std::uint8_t bag = own) { say(who, Opcode::CMSG_SET_TRADE_ITEM, {place, bag, slot}); }
    void clear(Guid who, std::uint8_t place) { say(who, Opcode::CMSG_CLEAR_TRADE_ITEM, {place}); }
    static Bytes word(std::uint32_t n)
    {
        return {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8U), static_cast<std::uint8_t>(n >> 16U), static_cast<std::uint8_t>(n >> 24U)};
    }
    void gold(Guid who, std::uint32_t money) { say(who, Opcode::CMSG_SET_TRADE_GOLD, word(money)); }
    void accept(Guid who) { say(who, Opcode::CMSG_ACCEPT_TRADE, word(theirs.contains(who) ? theirs[who].version : 1)); }
    Words take(Guid who) { return std::exchange(told[who], {}); }
    [[nodiscard]] gen::CharacterRows const& rows_of(Guid who) const { return m(who).registry().get<Character>(e(who)).rows; }
    [[nodiscard]] std::int64_t money(Guid who) const { return m(who).registry().get<Character>(e(who)).progress.money; }
    void set(Guid who, Field name, std::uint32_t value) const { m(who).set(e(who), name, value, m(who).by(e(who))); }
    void put_at(Guid who, float x, float z = 10) const { m(who).put(e(who), {x, 0, z, 0}); }
    // What the two have, whoever has it.
    [[nodiscard]] Totals all() const
    {
        auto out = totals_of(rows_of(1), money(1));
        for (auto const& [entry, count] : totals_of(rows_of(2), money(2)))
            out[entry] += count;
        return out;
    }

    std::map<Guid, Words> told;
    std::map<Guid, client::TradeOffer> theirs;
    std::map<Guid, client::TradeOffer> its;
    std::map<Guid, std::uint32_t> number;
    int asked_together = 0;
    bool store_is_there = true;
    std::pair<Guid, Guid> kept_of;
};
gen::ItemRow const* item_of(gen::CharacterRows const& rows, std::int64_t id)
{
    auto const at = std::ranges::find(rows.item, id, &gen::ItemRow::item_id);
    return at == rows.item.end() ? nullptr : &*at;
}

} // namespace

BOOST_AUTO_TEST_CASE(from_the_request_to_the_end)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        auto const blade_id = give(one, 23, blade).item_id;
        one.rows.item.back().durability = 7;
        one.rows.item.back().creator_id = 77;
        one.rows.item_enchantment.push_back({.item_id = blade_id, .enchant_slot = 0, .enchantment_id = 1900, .duration_ms = 0, .charges = 0});
        auto const herbs = give(one, 24, herb, 15).item_id;
        give(one, 19, bag6);
        auto const jerky = give(one, 2, 117, 4, one.rows.item.back().item_id).item_id;
        one.rows.item_spell_charge.push_back({.item_id = jerky, .spell_index = 0, .charges = -3});
        auto two = second();
        auto const its_herbs = give(two, 23, herb, 12).item_id;
        auto const its_shirt = give(two, 24, shirt).item_id;
        Two t{e, std::move(one), std::move(two)};
        auto const before = t.all();

        t.ask(1, 2);
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"1 1"});
        t.say(2, Opcode::CMSG_BEGIN_TRADE);
        BOOST_TEST(t.take(1) == (Words{"1 2", "2"}));
        BOOST_TEST(t.take(2) == Words{"2"});
        BOOST_TEST(t.number[1] == t.number[2]);
        t.say(1, Opcode::CMSG_BUSY_TRADE); // the client of who asked says so in 3.3.5a: nothing
        t.say(2, Opcode::CMSG_BEGIN_TRADE);
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{});

        t.gold(1, 0); // as the clients do when the window opens
        BOOST_TEST(t.take(2) == Words{});
        t.show(1, 0, 23);
        BOOST_TEST(t.take(1) == Words{"its"});
        BOOST_TEST(t.take(2) == Words{"theirs"});
        BOOST_TEST(t.its[1].changes == 3U); // 1, and two requests
        auto const& seen = t.theirs[2].items.at(0);
        BOOST_TEST(seen.entry == static_cast<std::uint32_t>(blade));
        BOOST_TEST(seen.display == 17U);
        BOOST_TEST(seen.count == 1U);
        BOOST_TEST(seen.enchantment == 1900U);
        BOOST_TEST(seen.durability == 7U);
        BOOST_TEST(seen.max_durability == 30U);
        BOOST_TEST(seen.made_by == 77U);
        t.show(1, 1, 24);
        t.show(1, 5, 2, 19);
        t.gold(1, 30);
        BOOST_TEST(t.theirs[2].money == 30U);
        BOOST_TEST(t.theirs[2].items.size() == 3U);
        t.show(2, 0, 24);
        t.gold(2, 10);
        BOOST_TEST(t.theirs[1].items.size() == 1U);
        t.told.clear();

        t.accept(1);
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"4"});
        BOOST_TEST(t.money(1) == 100);
        t.accept(2);
        BOOST_TEST(t.take(1) == (Words{"4", "item 38", "8"}));
        BOOST_TEST(t.take(2) == (Words{"item 61007", "item 61004", "item 117", "8"}));
        for (int i = 0; i < 3; ++i) // each client closes its window
            t.say(1, Opcode::CMSG_CANCEL_TRADE);
        t.clear(1, 0); // and says that what it showed is gone
        t.gold(1, 0);
        t.turn();
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{});

        BOOST_TEST(t.money(1) == 80);
        BOOST_TEST(t.money(2) == 120);
        BOOST_TEST(t.field(Field::PLAYER_FIELD_COINAGE) == 80U);
        BOOST_TEST((t.all() == before));
        t.check(); // the rows, the fields and the client of the first say the same
        BOOST_TEST((item_of(t.rows_of(1), its_shirt) != nullptr)); // the same item, with its number
        auto const& hers = t.rows_of(2);
        BOOST_TEST_REQUIRE((item_of(hers, blade_id) != nullptr));
        BOOST_TEST(item_of(hers, blade_id)->durability == 7);
        BOOST_TEST(item_of(hers, blade_id)->creator_id.value() == 77);
        BOOST_TEST_REQUIRE(hers.item_enchantment.size() == 1U);
        BOOST_TEST(hers.item_enchantment.front().item_id == blade_id);
        BOOST_TEST_REQUIRE(hers.item_spell_charge.size() == 1U);
        BOOST_TEST(hers.item_spell_charge.front().charges == -3);
        BOOST_TEST(t.rows().item_enchantment.empty());
        BOOST_TEST(t.rows().item_spell_charge.empty());
        BOOST_TEST(item_of(hers, its_herbs)->stack_count == 20); // on the stack there was, the rest beside
        BOOST_TEST(item_of(hers, herbs)->stack_count == 7);
        // Another one may follow.
        t.ask(2, 1);
        BOOST_TEST(t.take(1) == Words{"1 2"});
    });
}

BOOST_AUTO_TEST_CASE(each_request_has_an_answer)
{
    in_every_version([](Expansion e) {
        constexpr std::uint32_t stunned = 0x00040000;
        Two t{e};
        auto const answer = [&](std::uint64_t whom = 2) {
            t.told.clear();
            t.ask(1, whom);
            BOOST_TEST(t.take(2) == Words{});
            return t.take(1);
        };
        BOOST_TEST(answer(1) == Words{"6"});
        BOOST_TEST(answer(3) == Words{"6"});
        t.set(1, Field::UNIT_FIELD_HEALTH, 0);
        BOOST_TEST(answer() == Words{"17"});
        t.set(1, Field::UNIT_FIELD_HEALTH, 60);
        t.set(2, Field::UNIT_FIELD_HEALTH, 0);
        BOOST_TEST(answer() == Words{"18"});
        t.set(2, Field::UNIT_FIELD_HEALTH, 60);
        t.set(1, Field::UNIT_FIELD_FLAGS, stunned);
        BOOST_TEST(answer() == Words{"15"});
        t.set(1, Field::UNIT_FIELD_FLAGS, 0);
        t.set(2, Field::UNIT_FIELD_FLAGS, stunned);
        BOOST_TEST(answer() == Words{"16"});
        t.set(2, Field::UNIT_FIELD_FLAGS, 0);
        auto const too_far = e == Expansion::wotlk ? 11.2F : 14.1F;
        t.put_at(2, too_far);
        BOOST_TEST(answer() == Words{"10"});
        t.put_at(2, 0, 10 + too_far); // above
        BOOST_TEST(answer() == Words{"10"});
        t.put_at(2, too_far - 0.2F);
        t.ask(1, 2);
        BOOST_TEST(t.take(2) == Words{"1 1"});
        // Its client has something else to do, or does not want to hear of it. It forgets who asked, without a word: a 0 says something to
        // who asked alone.
        t.say(2, Opcode::CMSG_BUSY_TRADE);
        BOOST_TEST(t.take(1) == Words{"0"});
        BOOST_TEST(t.take(2) == Words{"0"});
        t.ask(1, 2);
        t.told.clear();
        t.say(2, Opcode::CMSG_IGNORE_TRADE);
        BOOST_TEST(t.take(1) == Words{"14"});
        BOOST_TEST(t.take(2) == Words{"0"});
        // It says nothing.
        t.ask(1, 2);
        t.told.clear();
        t.ask(1, 2);
        BOOST_TEST(t.take(2) == Words{"1 1"}); // asked again
        for (int i = 0; i < 99; ++i)
            t.turn();
        BOOST_TEST(t.take(1) == Words{});
        t.turn();
        t.turn();
        BOOST_TEST(t.take(1) == Words{"0"});
        BOOST_TEST(t.take(2) == Words{"0"});
        t.say(2, Opcode::CMSG_BEGIN_TRADE); // too late
        BOOST_TEST(t.take(1) == Words{});
        // Who asked gives it up; a window that closed before it was asked does not.
        t.ask(1, 2);
        t.told.clear();
        t.say(2, Opcode::CMSG_CANCEL_TRADE);
        BOOST_TEST(t.take(1) == Words{});
        t.say(1, Opcode::CMSG_CANCEL_TRADE);
        BOOST_TEST(t.take(1) == Words{"3"});
        BOOST_TEST(t.take(2) == Words{"0"});
        // It is far when its answer comes.
        t.ask(1, 2);
        t.put_at(2, 50);
        t.told.clear();
        t.say(2, Opcode::CMSG_BEGIN_TRADE);
        BOOST_TEST(t.take(1) == Words{"10"});
        BOOST_TEST(t.take(2) == Words{"0"});
    });
}

BOOST_AUTO_TEST_CASE(of_the_other_side_or_leaving)
{
    in_every_version([](Expansion e) {
        auto orc = second();
        orc.identity.race = 2;
        Two t{e, character(1), std::move(orc)};
        t.ask(1, 2);
        BOOST_TEST(t.take(1) == Words{"11"});
        Two u{e};
        u.world->set_account(1, {.security = 0}, u.now);
        u.world->set_account(2, {.security = 0}, u.now);
        u.say(2, Opcode::CMSG_LOGOUT_REQUEST);
        u.ask(1, 2);
        BOOST_TEST(u.take(1) == Words{"20"});
        u.ask(2, 1);
        BOOST_TEST(u.take(2) == Words{"19"});
    });
}

// Two who ask each other at the same moment: the clients do not hear a request while they wait for the answer to theirs.
BOOST_AUTO_TEST_CASE(both_ask_at_once)
{
    in_every_version([](Expansion e) {
        Two t{e};
        t.ask(1, 2);
        t.ask(2, 1);
        BOOST_TEST(t.take(1) == Words{"2"});
        BOOST_TEST(t.take(2) == (Words{"1 1", "2"}));
        t.say(2, Opcode::CMSG_BUSY_TRADE); // 3.3.5a, to the request that crossed its own
        t.gold(1, 5);
        BOOST_TEST(t.take(2) == Words{"theirs"});
    });
}

BOOST_AUTO_TEST_CASE(a_third_one)
{
    in_every_version([](Expansion e) {
        Two t{e};
        t.enter(second(3));
        t.look();
        t.told.clear();
        // Who waits for an answer asks another: the first is free, and hears nothing.
        t.ask(1, 2);
        t.told.clear();
        t.ask(1, 3);
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"0"});
        BOOST_TEST(t.take(3) == Words{"1 1"});
        t.ask(2, 3);
        BOOST_TEST(t.take(2) == Words{"0"});
        // Who is asked asks another: its client does not hear the request.
        t.ask(3, 2);
        BOOST_TEST(t.take(1) == Words{"0"});
        BOOST_TEST(t.take(3) == Words{});
        BOOST_TEST(t.take(2) == Words{"1 3"});
        t.say(2, Opcode::CMSG_BEGIN_TRADE);
        t.told.clear();
        // One that is in a trade.
        t.ask(1, 3);
        BOOST_TEST(t.take(1) == Words{"0"});
        t.ask(3, 1);
        BOOST_TEST(t.take(3) == Words{"0"});
        t.gold(3, 5);
        BOOST_TEST(t.take(2) == Words{"theirs"}); // it goes on
    });
}

BOOST_AUTO_TEST_CASE(an_offer_that_changes_takes_the_accords_back)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, herb, 5);
        give(one, 24, blade);
        Two t{e, std::move(one)};
        t.open();
        t.show(1, 0, 23);
        t.accept(2);
        BOOST_TEST(t.take(1) == (Words{"its", "4"}));
        // What changes nothing is not told, and the accord stays.
        t.gold(1, 0);
        t.show(1, 0, 23);
        t.clear(1, 4);
        t.turn();
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"theirs"});
        // It changes: nobody has agreed any more.
        t.gold(1, 7);
        BOOST_TEST(t.its[1].changes == 6U);
        BOOST_TEST(t.theirs[2].version == 3U);
        t.told.clear();
        t.accept(1);
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"4"});
        BOOST_TEST(t.money(1) == 100);
        t.say(1, Opcode::CMSG_UNACCEPT_TRADE);
        BOOST_TEST(t.take(2) == Words{"9"});
        t.say(1, Opcode::CMSG_UNACCEPT_TRADE);
        BOOST_TEST(t.take(2) == Words{});
        // It accepts what it does not see any more.
        t.gold(1, 1);
        t.told.clear();
        t.say(2, Opcode::CMSG_ACCEPT_TRADE, Two::word(3));
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{"7"});
        // The item itself changes, whatever changed it.
        t.accept(2);
        t.told.clear();
        t.m().registry().get<Character>(t.e()).rows.item_enchantment.push_back({.item_id = t.at(own, 23)->item_id, .enchant_slot = 0, .enchantment_id = 5, .duration_ms = 0, .charges = 0});
        t.turn();
        BOOST_TEST(t.take(2) == Words{"theirs"});
        BOOST_TEST(t.theirs[2].items.at(0).enchantment == 5U);
        BOOST_TEST(t.take(1) == Words{"its"});
        t.accept(1);
        BOOST_TEST(t.take(1) == Words{}); // the second does not agree any more: nothing is done
        BOOST_TEST(t.money(1) == 100);
    });
}

BOOST_AUTO_TEST_CASE(what_may_not_be_offered)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, blade).flags = 1; // bound
        give(one, 24, 61013);           // binds when picked up
        give(one, 19, bag6);
        auto const bag = one.rows.item.back().item_id;
        give(one, 0, cloth, 2, bag);
        give(one, 25, bag4); // empty: it may
        give(one, 40, blade); // the bank
        give(one, 20, bag4);
        give(one, 26, shirt);
        give(one, 3, shirt); // worn, not bound: it may
        Two t{e, std::move(one)};
        t.open();
        auto const refused = [&](std::uint8_t place, std::uint8_t slot, std::uint8_t in = own) {
            t.told.clear();
            t.show(1, place, slot, in);
            bool const said = t.take(1) == Words{"its"}; // its client takes it out
            return said && std::ranges::none_of(t.its[1].items, [&](auto const& item) { return item.slot == place; });
        };
        BOOST_TEST(refused(0, 23));
        BOOST_TEST(refused(0, 24));
        BOOST_TEST(refused(0, 19));
        BOOST_TEST(refused(0, 20));
        BOOST_TEST(refused(0, 40));
        BOOST_TEST(refused(0, 30)); // nothing
        BOOST_TEST(refused(0, 200));
        BOOST_TEST(refused(0, 9, 19));
        BOOST_TEST(refused(0, 0, 77));
        BOOST_TEST(refused(7, 26));
        BOOST_TEST(refused(255, 26));
        BOOST_TEST(refused(6, 40));
        t.show(1, 0, 26);
        BOOST_TEST(refused(1, 26)); // twice
        t.show(1, 1, 3);
        t.show(1, 2, 25);
        t.show(1, 6, 23); // shown only: bound or not
        BOOST_TEST(t.its[1].items.size() == 4U);
        t.told.clear();
        t.gold(1, 101);
        BOOST_TEST(t.take(1) == Words{"its"});
        BOOST_TEST(t.its[1].money == 0U);
        // In a fight, what is worn stays.
        t.accept(2);
        t.set(1, Field::UNIT_FIELD_FLAGS, 0x00080000);
        t.told.clear();
        t.accept(1);
        BOOST_TEST(t.take(1) == Words{"3"});
        BOOST_TEST(t.take(2) == (Words{"4", "3"}));
        BOOST_TEST(t.entry(own, 3) == shirt);
        // Too short or too long.
        t.set(1, Field::UNIT_FIELD_FLAGS, 0);
        t.open();
        t.say(1, Opcode::CMSG_SET_TRADE_ITEM, {0, own});
        t.say(1, Opcode::CMSG_CLEAR_TRADE_ITEM);
        t.say(1, Opcode::CMSG_SET_TRADE_GOLD, {1});
        t.say(1, Opcode::CMSG_ACCEPT_TRADE, {1});
        t.say(1, Opcode::CMSG_INITIATE_TRADE, {1});
        BOOST_TEST(t.take(1) == Words{"6"});
    });
}

BOOST_AUTO_TEST_CASE(what_is_shown_stays)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, herb, 10);
        give(one, 24, herb, 4);
        give(one, 25, blade);
        give(one, 19, bag6);
        auto const bag = one.rows.item.back().item_id;
        give(one, 1, herb, 6, bag);
        Two t{e, std::move(one)};
        t.command(".bank");
        t.open();
        t.show(1, 0, 23);
        t.show(1, 1, 1, 19);
        t.show(1, 6, 25);
        auto const not_now = code(Refused::not_now);
        BOOST_TEST(t.swap(own, 30, own, 23) == not_now);
        BOOST_TEST(t.swap(own, 23, own, 25) == not_now); // against it
        BOOST_TEST(t.swap(own, 23, own, 24) == not_now); // on it
        BOOST_TEST(t.split(own, 23, own, 30, 2) == not_now);
        BOOST_TEST(t.split(own, 24, own, 23, 2) != 0);
        BOOST_TEST(t.destroy(own, 23) == not_now);
        BOOST_TEST(t.destroy(own, 23, 3) == not_now);
        BOOST_TEST(t.equip(own, 25) == not_now);
        BOOST_TEST(t.store(19, 1, own) == not_now);
        BOOST_TEST(t.Play::ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 23}) == not_now);
        BOOST_TEST(!t.settle({.losses = {{.item = static_cast<std::uint64_t>(t.at(own, 23)->item_id)}}}));
        t.told.clear();
        // What it finds goes elsewhere.
        BOOST_TEST(t.settle({.gains = {t.gain(herb, 5)}}).has_value());
        t.turn();
        BOOST_TEST(t.take(2) == Words{});
        BOOST_TEST(t.count(own, 23) == 10);
        BOOST_TEST(t.count(own, 24) == 9);
        t.check();
        // The trade is over: it is its own again.
        t.say(1, Opcode::CMSG_CANCEL_TRADE);
        BOOST_TEST(t.swap(own, 30, own, 23) == 0);
        BOOST_TEST(t.equip(own, 25) == 0);
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(the_last_place_only_shows)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, blade);
        Two t{e, std::move(one)};
        t.open();
        t.show(1, 6, 23);
        BOOST_TEST(t.theirs[2].items.at(0).slot == 6);
        t.gold(1, 1);
        t.accept(1);
        t.accept(2);
        BOOST_TEST(t.money(2) == 101);
        BOOST_TEST(t.entry(own, 23) == blade);
        t.turn();
        BOOST_TEST(t.swap(own, 30, own, 23) == 0);
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(it_cannot_be_and_nothing_changes)
{
    in_every_version([](Expansion e) {
        // No room; there is, for as many as it gives.
        auto one = character(1);
        give(one, 23, blade);
        give(one, 24, blade);
        auto two = second();
        for (std::uint8_t slot = 23; slot < 39; ++slot)
            give(two, slot, sword);
        Two t{e, std::move(one), std::move(two)};
        auto const before = t.all();
        t.open();
        t.show(1, 0, 23);
        t.show(1, 1, 24);
        t.show(2, 0, 30);
        t.gold(1, 5);
        t.told.clear();
        t.accept(1);
        t.accept(2);
        BOOST_TEST(t.take(2) == (Words{"4", "12 4 1"})); // its bags
        BOOST_TEST(t.take(1) == (Words{"4", "12 4 0"})); // those of the other
        BOOST_TEST((t.all() == before));
        BOOST_TEST(t.money(1) == 100);
        BOOST_TEST(t.entry(own, 24) == blade);
        t.open();
        t.show(1, 0, 23);
        t.show(1, 1, 24);
        t.show(2, 0, 30);
        t.show(2, 1, 31);
        t.accept(1);
        t.accept(2);
        BOOST_TEST(t.take(2).all.back() == "8");
        t.turn();
        BOOST_TEST((t.all() == before));
        t.check();
        BOOST_TEST(t.entry(own, 23) == sword);
        BOOST_TEST(t.entry(own, 24) == sword);
        // It spent meanwhile what it offers.
        t.open();
        t.gold(1, 60);
        BOOST_TEST(t.settle({.money = -50}).has_value());
        t.told.clear();
        t.accept(2);
        BOOST_TEST(t.take(1) == (Words{"12 29 0"}));
        BOOST_TEST(t.take(2) == Words{"3"});
        BOOST_TEST(t.money(1) == 50);
        BOOST_TEST(t.money(2) == 100);
        BOOST_TEST(t.rows().item.size() == 2U);
    });
}

BOOST_AUTO_TEST_CASE(too_many_of_one)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, 6948).flags = 0;
        auto two = second();
        give(two, 23, 61030);
        Two t{e, std::move(one), std::move(two)};
        // One of which only one may be had, and that does not bind.
        auto const tables = std::make_shared<Tables>();
        tables->set_item_cards(e, gamedata::ItemCards::parse("61030\tA charm\t\tstackable=1 max_count=1\n6948\tA charm\t\tstackable=1 max_count=1\n61004\tA herb\t\tstackable=20\n").value());
        t.world->set_tables(tables);
        BOOST_TEST(t.settle({.gains = {t.gain(61030, 1)}}).has_value());
        t.open();
        t.show(2, 0, 23);
        t.accept(1);
        t.told.clear();
        t.accept(2);
        BOOST_TEST(t.take(1) == (Words{"4", "12 17 0"})); // the clients read this 0 as "you"
        BOOST_TEST(t.take(2) == Words{"12 17 1"});
        BOOST_TEST(t.rows_of(2).item.size() == 1U);
    });
}

BOOST_AUTO_TEST_CASE(what_ends_it)
{
    in_every_version([](Expansion e) {
        auto const ends = [&](auto const& what, Words const& first, Words const& other) {
            auto one = character(1);
            give(one, 23, blade);
            Two t{e, std::move(one)};
            t.world->set_account(1, {.security = 0}, t.now);
            t.open();
            t.show(1, 0, 23);
            t.accept(2);
            t.told.clear();
            what(t);
            t.turn();
            BOOST_TEST(t.take(1) == first);
            BOOST_TEST(t.take(2) == other);
            t.told.clear();
            t.accept(2);
            BOOST_TEST(t.take(2) == Words{});
            if (t.shared().players.contains(1))
            {
                BOOST_TEST(t.rows_of(1).item.size() == 1U);
                BOOST_TEST(!world::is_shown(t.m(), t.e(), static_cast<std::uint64_t>(t.rows_of(1).item.front().item_id)));
            }
            BOOST_TEST(t.rows_of(2).item.empty());
        };
        Words const cancelled{"3"};
        ends([](Two& t) { t.say(1, Opcode::CMSG_CANCEL_TRADE); }, cancelled, cancelled);
        ends([](Two& t) { t.say(2, Opcode::CMSG_CANCEL_TRADE); }, cancelled, cancelled);
        ends([](Two& t) { t.put_at(1, 14.5F); }, cancelled, cancelled);
        ends([](Two& t) { t.put_at(2, 500); }, cancelled, cancelled);
        ends([](Two& t) { t.set(1, Field::UNIT_FIELD_HEALTH, 0); }, cancelled, cancelled);
        ends([](Two& t) { t.set(2, Field::PLAYER_FLAGS, 0x10); }, cancelled, cancelled);
        ends([](Two& t) { t.say(1, Opcode::CMSG_LOGOUT_REQUEST); }, cancelled, cancelled);
        ends([](Two& t) { t.world->remove(1); }, {}, cancelled);
        // To another map.
        ends(
            [&](Two& t) {
                auto tables = std::make_shared<Tables>();
                tables->set_item_cards(e, gamedata::ItemCards::parse(cards).value());
                tables->set_places(e, Places{{{0, {.kind = Places::Kind::world}}, {1, {.kind = Places::Kind::world}}}, {}});
                t.world->set_tables(tables);
                BOOST_TEST((world::send_to(t.m(), t.e(), {.map = 1, .place = {1, 1, 1, 0}}) == world::Sent::yes));
            },
            cancelled, cancelled);
        // One that was only asked: who asks goes.
        Two t{e};
        t.ask(1, 2);
        t.world->remove(1);
        t.told.clear();
        t.turn();
        BOOST_TEST(t.take(2) == Words{"0"});
    });
}

// What is exchanged is said to be so once it is kept.
BOOST_AUTO_TEST_CASE(it_is_complete_once_it_is_kept)
{
    in_every_version([](Expansion e) {
        auto one = character(1);
        give(one, 23, blade);
        Two t{e, std::move(one), second(), true};
        t.open();
        t.show(1, 0, 23);
        // The store is away: nothing is done, they may accept again.
        t.store_is_there = false;
        t.accept(1);
        t.told.clear();
        t.accept(2);
        BOOST_TEST(t.take(1) == (Words{"4", "7"}));
        BOOST_TEST(t.take(2) == Words{"7"});
        BOOST_TEST(t.entry(own, 23) == blade);
        BOOST_TEST(t.swap(own, 30, own, 23) != 0); // still shown
        t.store_is_there = true;
        t.accept(1);
        t.told.clear();
        BOOST_TEST(t.asked_together == 1);
        t.accept(2);
        BOOST_TEST(t.asked_together == 2);
        BOOST_TEST(t.take(1) == Words{"4"});
        BOOST_TEST(t.take(2) == Words{});
        BOOST_TEST(t.rows_of(2).item.size() == 1U);
        // Too late to change anything, or to ask for another.
        t.say(1, Opcode::CMSG_CANCEL_TRADE);
        t.gold(1, 5);
        t.accept(1);
        t.put_at(2, 60);
        t.turn();
        BOOST_TEST(t.take(1) == Words{});
        BOOST_TEST(t.take(2) == Words{});
        t.ask(1, 2);
        BOOST_TEST(t.take(1) == Words{"0"});
        t.held.clear();
        t.world->kept(1, 2);
        t.listen(t.held);
        BOOST_TEST(t.take(1) == Words{"8"});
        BOOST_TEST(t.take(2) == (Words{"item 61007", "8"}));
        t.world->kept(1, 2);
        BOOST_TEST(t.rows_of(2).item.size() == 1U);

        // One leaves meanwhile, with what it was given.
        t.put_at(2, 0);
        t.open();
        t.gold(1, 9);
        t.accept(1);
        t.accept(2);
        BOOST_TEST(t.world->state(2, t.now)->progress.money == 109);
        t.world->remove(2);
        t.turn();
        t.told.clear();
        t.held.clear();
        t.world->kept(1, 2);
        t.listen(t.held);
        BOOST_TEST(t.take(1) == Words{"8"});
        BOOST_TEST(t.money(1) == 91);
    });
}

// Thousands, honest and not: nothing is lost nor made, and an item is with one only.
BOOST_AUTO_TEST_CASE(at_random)
{
    in_every_version([](Expansion e) {
        std::mt19937 random{20261230U + static_cast<unsigned>(e)};
        auto const pick = [&](std::uint32_t below) { return static_cast<std::uint32_t>(random() % below); };
        auto one = character(1);
        auto two = second();
        for (auto* const who : {&one, &two})
        {
            give(*who, 19, bag6);
            std::uint8_t slot = first_slot;
            for (auto const entry : {herb, herb, cloth, blade, sword, claymore, shield, bag4, orb, trinket, arrow})
                give(*who, slot++, entry, entry == herb ? 13 : entry == cloth ? 4 : entry == arrow ? 700 : 1);
        }
        Two t{e, std::move(one), std::move(two)};
        auto const before = t.all();
        int done = 0;
        for (int i = 0; i < 6000; ++i)
        {
            auto const who = static_cast<Guid>(1 + pick(2));
            auto const& items = t.m(who).registry().get<world::Inventory>(t.e(who)).items;
            static world::OwnItem const none; // the other may have given all it had
            auto const& item = items.empty() ? none : items.at(pick(static_cast<std::uint32_t>(items.size())));
            auto const bag = item.bag == 0 ? own : item.bag;
            auto const what = pick(100);
            if (what < 8)
                t.ask(who, 3 - who);
            else if (what < 16)
                t.say(who, Opcode::CMSG_BEGIN_TRADE);
            else if (what < 45)
                t.show(who, static_cast<std::uint8_t>(pick(8)), item.slot, bag);
            else if (what < 50)
                t.clear(who, static_cast<std::uint8_t>(pick(8)));
            else if (what < 58)
                t.gold(who, pick(120));
            else if (what < 82)
                t.accept(who);
            else if (what < 83)
                t.say(who, Opcode::CMSG_CANCEL_TRADE);
            else if (what < 84)
                t.say(who, Opcode::CMSG_UNACCEPT_TRADE);
            else if (what < 95)
                t.post(Opcode::CMSG_SWAP_ITEM, {pick(4) == 0 ? std::uint8_t{19} : own, static_cast<std::uint8_t>(pick(39)), bag, item.slot}, who);
            else if (what < 97)
                t.post(Opcode::CMSG_AUTOEQUIP_ITEM, {bag, item.slot}, who);
            else
                t.turn();
            for (auto const guid : {Guid{1}, Guid{2}})
                done += static_cast<int>(std::ranges::count(t.take(guid).all, "8"));
            BOOST_TEST_REQUIRE((t.all() == before), "after request " << i);
            if (i % 50 != 0)
                continue;
            std::set<std::int64_t> once;
            for (auto const guid : {Guid{1}, Guid{2}})
                for (auto const& row : t.rows_of(guid).item)
                    BOOST_TEST_REQUIRE(once.insert(row.item_id).second);
        }
        BOOST_TEST(done > 60);
        BOOST_TEST_MESSAGE(done / 2 << " trades");
        t.log.flush();
        BOOST_TEST(std::ranges::none_of(t.notes, [](std::string const& line) { return line.contains("hold together") || line.contains("half"); }));
    });
}
