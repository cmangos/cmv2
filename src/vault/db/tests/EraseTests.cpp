// SPDX-License-Identifier: MIT
// A character is erased: nothing of it is left anywhere, nothing of the others is lost or made, and what still names it does no harm.
#include "Bags.h"
#include "Own.h"

#include "vault/db/Auctions.h"
#include "vault/db/Contacts.h"
#include "vault/db/Erase.h"
#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"
#include "vault/db/Mail.h"

#include <cm/store/Migrations.h>
#include <cm/store/Tables.h>

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;

namespace
{

// Every column of a number, table by table. A new one belongs in one of these two lists: does it hold the number of a character?
// One of the first list has to be emptied by erase_character, or to be in `stays`; and Everything below has to write it.
std::map<std::string, std::string> const names_a_character{
    {"auction", "seller_id bidder_id"},
    {"character_action", "character_id"},
    {"character_aura", "character_id"},
    {"character_aura_effect", "character_id"},
    {"character_bits", "character_id"},
    {"character_client_data", "character_id"},
    {"character_contact", "character_id contact_id"},
    {"character_corpse", "character_id"},
    {"character_equipment_set", "character_id"},
    {"character_equipment_set_item", "character_id"},
    {"character_glyph", "character_id"},
    {"character_identity", "character_id"},
    {"character_lease", "character_id"},
    {"character_name", "character_id"},
    {"character_outfit", "character_id"},
    {"character_place", "character_id"},
    {"character_progress", "character_id"},
    {"character_reputation", "character_id"},
    {"character_sheet", "character_id"},
    {"character_skill", "character_id"},
    {"character_skill_forgotten", "character_id"},
    {"character_spell", "character_id"},
    {"character_spell_cooldown", "character_id"},
    {"character_talent", "character_id"},
    {"character_taxi_node", "character_id"},
    {"character_taxi_path", "character_id"},
    {"calendar_event", "creator_id"},
    {"calendar_invite", "character_id"},
    {"gm_ticket", "character_id"},
    {"guild", "leader_id"},
    {"guild_event", "actor_id target_id"},
    {"guild_member", "character_id"},
    {"item", "holder_id creator_id gift_creator_id"},
    {"item_holder", "holder_id"},
    {"mail", "receiver_id sender_character_id"},
    {"party", "leader_id looter_id"},
    {"party_member", "character_id"},
};
std::map<std::string, std::string> const names_none{
    {"account_client_data", "account_id slot changed_at text_size"},
    {"account_tutorial", "account_id"},
    {"auction", "auction_id holder_kind realm_id house start_bid buyout current_bid deposit cut_permille expire_at money_delay mail_stays row_version"},
    {"character_action", "spec button action_id action_type"},
    {"character_aura", "aura_index spell_id caster_guid item_id stack_count charges max_duration_ms remaining_ms"},
    {"character_aura_effect", "aura_index effect_index base_points periodic_time_ms"},
    {"character_client_data", "slot changed_at text_size"},
    {"character_contact", "is_friend is_ignored"},
    {"character_corpse", "corpse_id map_id instance_id corpse_type phase_mask created_at"},
    {"character_equipment_set", "set_index set_id ignore_mask"},
    {"character_equipment_set_item", "set_index equip_slot item_id"},
    {"character_glyph", "spec glyph_slot glyph_id"},
    {"character_identity", "realm_id account_id race class gender skin face hair_style hair_color facial_style created_at deleted_at must_rename"},
    {"character_lease", "epoch last_seq needs_full process_id granted_at set_aside_at"},
    {"character_name", "realm_id"},
    {"character_outfit", "equip_slot display_id inventory_type enchant_visual"},
    {"character_place", "map_id zone_id instance_id return_map_id transport_guid"},
    {"character_progress", "level xp money health played_total played_level logout_at"},
    {"character_reputation", "faction_id standing flags"},
    {"character_sheet", "mana rage energy runic_power home_map_id home_zone_id is_resting chosen_title watched_faction ammo_entry bank_bag_slots action_bars_shown "
                        "helm_hidden cloak_hidden spec_count active_spec talent_reset_cost talent_reset_at dungeon_difficulty raid_difficulty "
                        "outfit_given spells_given"},
    {"character_skill", "skill_id skill_value skill_max"},
    {"character_skill_forgotten", "skill_id skill_value"},
    {"character_spell", "spell_id active disabled"},
    {"character_spell_cooldown", "spell_id item_entry category_id remaining_ms category_remaining_ms saved_at"},
    {"character_talent", "spec talent_id talent_rank"},
    {"character_taxi_node", "node_id"},
    {"character_taxi_path", "step node_id"},
    {"calendar_event", "event_id realm_id guild_id event_type repeat_option dungeon_id starts_at locks_at flags"},
    {"calendar_invite", "invite_id event_id status moderation answered_at"},
    {"gm_ticket", "ticket_id realm_id category state map_id created_at updated_at seen_at closed_at assignee_account_id"},
    {"guild", "guild_id realm_id created_at row_version"},
    {"guild_event", "guild_id event_id event_kind new_rank happened_at"},
    {"guild_member", "guild_id rank_index joined_at"},
    {"guild_rank", "guild_id rank_index rights"},
    {"high_mark", "kind next_value"},
    {"id_reserve", "process_id kind first_id last_id given_at"},
    {"item", "holder_kind realm_id container slot item_id entry stack_count flags durability random_property suffix_factor text_id duration_s played_time_s"},
    {"item_enchantment", "item_id enchant_slot enchantment_id duration_ms charges"},
    {"item_gift", "item_id original_entry original_flags"},
    {"item_holder", "holder_kind realm_id"},
    {"item_loot", "item_id loot_index entry stack_count random_property suffix_factor"},
    {"item_spell_charge", "item_id spell_index charges"},
    {"item_text", "text_id realm_id created_at"},
    {"mail", "mail_id holder_kind realm_id sender_kind sender_entry stationery mail_template_id text_id money cod is_read is_returned is_copied "
             "is_cod_payment deliver_at expire_at"},
    {"party", "party_id realm_id is_raid loot_method loot_threshold dungeon_difficulty raid_difficulty row_version"},
    {"party_member", "party_id join_order subgroup is_assistant is_main_tank is_main_assist"},
    {"realm", "realm_id expansion"},
    {"reserved_name", "realm_id added_at"},
    {"setting", "updated_at"},
};
// Of others: a letter, a thing that was made, the log of a guild.
std::set<std::string> const stays{"mail.sender_character_id", "item.creator_id", "item.gift_creator_id", "guild_event.actor_id", "guild_event.target_id"};

std::set<std::string> columns_in(std::map<std::string, std::string> const& lists)
{
    std::set<std::string> out;
    for (auto const& [table, columns] : lists)
    {
        std::istringstream words{columns};
        for (std::string word; words >> word;)
            out.insert(table + "." + word);
    }
    return out;
}

constexpr std::int64_t day = 86'400;
constexpr std::int64_t month = 30 * day;

// Vera has something everywhere. Her number looks like nothing else in the database.
struct Everything : Bags
{
    std::uint32_t vera = 0;
    std::uint32_t cid = guid(make("Cid", 3, 9));
    std::uint32_t party = 0;
    std::uint32_t guild = 0;
    std::uint32_t other_guild = 0;
    std::int64_t next_id = 1000; // of letters, auctions, texts: away from those the database gives

    Everything()
    {
        must("INSERT INTO character_identity (character_id, realm_id, account_id, name, name_key, race, class, gender, skin, face, hair_style, hair_color, "
             "facial_style, created_at) VALUES (777777777, 3, 1, 'x', 'x', 1, 1, 0, 0, 0, 0, 0, 0, 0)");
        BOOST_REQUIRE(db->continue_ids("character_identity", "character_id").has_value());
        must("DELETE FROM character_identity WHERE character_id = 777777777");
        vera = guid(make("Vera", 3, 70));
        BOOST_REQUIRE(vera == 777'777'778);
    }

    template <class... Args>
    void must(std::string_view sql, Args const&... args)
    {
        auto const done = db->exec(sql, args...);
        BOOST_REQUIRE_MESSAGE(done, sql << ": " << (done ? std::string{} : store::describe(done.error())));
    }
    std::int64_t number(std::string_view sql) { return db->scalar_int64(sql).value().value_or(-1); }

    std::int64_t thing(Holder const& holder, std::int64_t slot = 0, std::int64_t bag = 0, std::optional<std::int64_t> maker = {}, std::optional<std::int64_t> text = {})
    {
        auto const id = ++next_id;
        must("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count, creator_id, gift_creator_id, text_id) VALUES "
             "(?, ?, 3, ?, ?, ?, 25, 2, ?, ?, ?)",
            holder.kind, holder.id, bag, slot, id, maker, maker, text);
        return id;
    }
    std::int64_t words()
    {
        must("INSERT INTO item_text (text_id, realm_id, body_text, created_at) VALUES (?, 3, 'dear', ?)", ++next_id, now);
        return next_id;
    }
    struct Post
    {
        std::int64_t from = 0;
        std::int64_t to = 0;
        std::int64_t money = 0;
        std::int64_t cod = 0;
        bool has_item = false;
        std::int64_t arrives = now - 10;
        std::int64_t expires = now + month;
        std::optional<std::int64_t> text{};
        bool returned = false;
    };
    struct Sent
    {
        std::int64_t mail = 0;
        std::int64_t item = 0;
    };
    Sent letter(Post const& post)
    {
        Sent out{.mail = ++next_id};
        Holder const holder{HolderKind::mail, out.mail, 3};
        BOOST_REQUIRE(add_holder(*db, holder).has_value());
        must("INSERT INTO mail (mail_id, realm_id, receiver_id, sender_kind, sender_character_id, subject, text_id, money, cod, is_returned, deliver_at, expire_at) "
             "VALUES (?, 3, ?, 0, ?, 'hello', ?, ?, ?, ?, ?, ?)",
            out.mail, post.to, post.from, post.text, post.money, post.cod, post.returned, post.arrives, post.expires);
        if (post.has_item)
            out.item = thing(holder);
        return out;
    }
    Sent auction_of(std::int64_t seller, std::optional<std::int64_t> bidder, std::int64_t bid, std::int64_t expires = now + day, bool has_item = true)
    {
        Sent out{.mail = ++next_id};
        Holder const holder{HolderKind::auction, out.mail, 3};
        BOOST_REQUIRE(add_holder(*db, holder).has_value());
        must("INSERT INTO auction (auction_id, realm_id, house, seller_id, start_bid, buyout, current_bid, bidder_id, deposit, cut_permille, expire_at, mail_stays) "
             "VALUES (?, 3, 0, ?, 10, 0, ?, ?, 100, 50, ?, ?)",
            out.mail, seller, bid, bidder, expires, month);
        if (has_item)
            out.item = thing(holder);
        return out;
    }
    // What every table can hold of her.
    void fill()
    {
        // She played once, and has something in every table that her map writes: in 1.12.1 for the one that no other version has.
        msg::WriteEntry played{vera, taken(vera), 1, {}};
        grow(played.difference.state, vera, 100, link::Expansion::wotlk);
        played.difference.changes = msg::rows::difference({}, played.difference.state);
        played.difference.state = {};
        BOOST_REQUIRE((one(played).verdict == Verdict::applied));
        must("INSERT INTO character_skill_forgotten (character_id, skill_id, skill_value) VALUES (?, 1, 2)", vera);
        must("INSERT INTO character_client_data (character_id, slot, changed_at, text_size, digest, content) VALUES (?, 5, 1, 1, ?, ?)", vera,
            std::vector<std::uint8_t>{1}, std::vector<std::uint8_t>{2});
        must("UPDATE character_lease SET process_id = NULL WHERE character_id = ?", vera);
        for (auto const& [who, whom] : {std::pair{vera, bob}, {bob, vera}, {cid, vera}})
            must("INSERT INTO character_contact (character_id, contact_id, is_friend) VALUES (?, ?, 1)", who, whom);
        Holder const own{HolderKind::character, vera, 3};
        auto const bag = thing(own, 19);
        thing(own, 3, bag, vera, words());
        thing({HolderKind::character, bob, 3}, 40, 0, vera);
        auto const grouped = edit_group(*db, news, {.key = 1, .realm = 3, .op = msg::GroupOp::create, .actor = vera, .target = bob}).value();
        BOOST_REQUIRE((grouped.result == msg::GroupResult::ok));
        party = grouped.group;
        BOOST_REQUIRE((edit_group(*db, news, {.key = 2, .realm = 3, .group = party, .op = msg::GroupOp::join, .actor = vera, .target = cid}).value().result ==
            msg::GroupResult::ok));
        must("UPDATE party SET looter_id = ? WHERE party_id = ?", vera, party);
        guild = create_guild(*db, news, 3, "Hers", vera, now).value().guild;
        must("INSERT INTO guild_member (character_id, guild_id, rank_index, joined_at) VALUES (?, ?, 1, ?)", bob, guild, now);
        other_guild = create_guild(*db, news, 3, "Another", cid, now).value().guild;
        must("INSERT INTO guild_event (guild_id, event_id, event_kind, actor_id, target_id, new_rank, happened_at) VALUES (?, 900, 0, ?, ?, 0, ?)", other_guild,
            vera, vera, now);
        auto const raid = ++next_id;
        must("INSERT INTO calendar_event (event_id, realm_id, creator_id, title, body_text, event_type, repeat_option, dungeon_id, starts_at, locks_at, flags) VALUES "
             "(?, 3, ?, 'raid', '', 0, 0, 0, 1, 0, 1)",
            raid, vera);
        for (auto const who : {vera, bob})
            must("INSERT INTO calendar_invite (invite_id, event_id, character_id, status, moderation, answered_at) VALUES (?, ?, ?, 0, 0, 0)", ++next_id, raid, who);
        must("INSERT INTO gm_ticket (ticket_id, realm_id, character_id, category, state, map_id, pos_x, pos_y, pos_z, body_text, created_at, updated_at, answer, "
             "notes) VALUES (?, 3, ?, 0, 1, 0, 0, 0, 0, 'help', ?, ?, '', '')",
            ++next_id, vera, now, now);
        auction_of(vera, {}, 0);
        auction_of(cid, vera, 300);
        letter({.from = bob, .to = vera});
        letter({.from = vera, .to = bob});
        news = {};
    }
    std::int64_t rows_with(std::string const& column, std::int64_t who)
    {
        auto const dot = column.find('.');
        return number(std::format("SELECT count(*) FROM {} WHERE {} = {}", column.substr(0, dot), column.substr(dot + 1), who));
    }
    void nothing_left_of(std::int64_t who)
    {
        for (auto const& column : columns_in(names_a_character))
            if (!stays.contains(column))
                BOOST_TEST(rows_with(column, who) == 0, column);
    }

    Echo erase(std::int64_t who, std::int64_t at = now)
    {
        Echo echo;
        auto const done = db->transaction([&]() -> cm::expected<void, store::Error> {
            auto const gone = erase_character(*db, echo, 3, who, at, false);
            BOOST_REQUIRE_MESSAGE(gone, (gone ? std::string{} : store::describe(gone.error().error)));
            return {};
        });
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        nothing_left_of(who);
        return echo;
    }
    std::int64_t by_mail(std::int64_t who) { return number(std::format("SELECT COALESCE(SUM(money), 0) FROM mail WHERE receiver_id = {}", who)); }
    // Who has the letter this thing is in; 0: it is in none.
    std::int64_t mailed_to(std::int64_t item)
    {
        auto const it = place(item);
        if (!it || it->holder.kind != HolderKind::mail)
            return 0;
        return number(std::format("SELECT receiver_id FROM mail WHERE mail_id = {}", it->holder.id));
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(erasing)

// A table or a column that comes with something new cannot be forgotten.
BOOST_AUTO_TEST_CASE(every_column_that_may_name_a_character_is_known)
{
    auto const model = store::model_of(schema());
    BOOST_REQUIRE(model.has_value());
    auto const with = columns_in(names_a_character);
    auto const without = columns_in(names_none);
    std::set<std::string> found;
    for (auto const& table : model->tables)
        for (auto const& column : table.columns)
        {
            if (column.type != store::ColumnType::integer)
                continue;
            auto const name = table.name + "." + column.name;
            found.insert(name);
            BOOST_TEST((with.contains(name) != without.contains(name)), name << ": does it name a character? See the lists above");
            if (column.reference && column.reference->table == "character_identity")
                BOOST_TEST(with.contains(name), name);
        }
    for (auto const* list : {&with, &without})
        for (auto const& name : *list)
            BOOST_TEST(found.contains(name), name << " is gone: take it out of the lists");
}

BOOST_FIXTURE_TEST_CASE(nothing_is_left_in_any_table, Everything)
{
    fill();
    for (auto const& column : columns_in(names_a_character))
        BOOST_TEST(rows_with(column, vera) != 0, column << " was not filled: this test would not see it forgotten");
    auto const texts = count("item_text");
    auto const echo = erase(vera);
    for (auto const& column : stays)
        BOOST_TEST(rows_with(column, vera) != 0, column);
    BOOST_TEST(count("item_text") == texts - 1);
    BOOST_TEST(number("SELECT count(*) FROM item WHERE container <> 0") == 0);
    BOOST_TEST(number("SELECT count(*) FROM item_holder h WHERE holder_kind = 2 AND NOT EXISTS (SELECT 1 FROM mail m WHERE m.mail_id = h.holder_id)") == 0);
    BOOST_TEST(number("SELECT count(*) FROM item_holder h WHERE holder_kind = 3 AND NOT EXISTS (SELECT 1 FROM auction a WHERE a.auction_id = h.holder_id)") == 0);

    // The others go on without her, and hear of it.
    BOOST_TEST(number(std::format("SELECT leader_id FROM guild WHERE guild_id = {}", guild)) == bob);
    BOOST_TEST(number(std::format("SELECT leader_id FROM party WHERE party_id = {}", party)) == bob);
    BOOST_TEST(number(std::format("SELECT count(*) FROM party_member WHERE party_id = {}", party)) == 2);
    BOOST_TEST(number(std::format("SELECT COALESCE(looter_id, 0) FROM party WHERE party_id = {}", party)) != vera);
    BOOST_REQUIRE(echo.news.contacts.size() == 1);
    BOOST_TEST(echo.news.contacts.front().holders == (std::vector<std::uint32_t>{bob, cid}), boost::test_tools::per_element());
    BOOST_TEST(!echo.news.groups.empty());
    BOOST_TEST(!echo.news.guilds.empty());

    // Her name is free, her number is nobody's, after the database was closed too.
    BOOST_TEST(make("Vera").id > vera);
    erase(vera + 1);
    open();
    BOOST_TEST(make("Vera").id > vera + 1);
}

BOOST_FIXTURE_TEST_CASE(what_is_anothers_goes_back_to_him, Everything)
{
    auto const unpaid = letter({.from = bob, .to = vera, .cod = 50, .has_item = true, .arrives = now - day});
    auto const under_way = letter({.from = bob, .to = vera, .money = 500, .has_item = true, .arrives = now + 3600});
    auto const hers = letter({.from = bob, .to = vera, .money = 7, .has_item = true, .text = words()});
    auto const came_back = letter({.from = bob, .to = vera, .money = 3, .has_item = true, .arrives = now + 5, .returned = true}); // it was hers
    auto const given = letter({.from = vera, .to = cid, .money = 40, .has_item = true});
    auto const never_paid = letter({.from = vera, .to = cid, .cod = 90, .has_item = true, .text = words()});
    auto const echo = erase(vera);

    for (auto const& back : {unpaid, under_way})
    {
        BOOST_TEST(mailed_to(back.item) == bob);
        BOOST_TEST(number(std::format("SELECT cod + 10 * is_returned FROM mail WHERE mail_id = {}", back.mail)) == 10);
        BOOST_TEST(number(std::format("SELECT deliver_at FROM mail WHERE mail_id = {}", back.mail)) == now);
    }
    BOOST_TEST(by_mail(bob) == 500);
    for (auto const& gone : {hers, came_back})
    {
        BOOST_TEST(!place(gone.item).has_value());
        BOOST_TEST(number(std::format("SELECT count(*) FROM mail WHERE mail_id = {}", gone.mail)) == 0);
    }
    BOOST_TEST(mailed_to(given.item) == cid);
    BOOST_TEST(by_mail(cid) == 40);
    BOOST_TEST(!place(never_paid.item).has_value()); // it was still hers
    BOOST_TEST(number(std::format("SELECT cod FROM mail WHERE mail_id = {}", never_paid.mail)) == 0);
    BOOST_TEST(count("item_text") == 1); // that of the letter Cid still has
    BOOST_TEST(echo.told.size() == 2);
    for (auto const& one : echo.told)
        BOOST_TEST(one.character == bob);
}

BOOST_FIXTURE_TEST_CASE(auctions_end_without_loss_for_the_others, Everything)
{
    auto const offered = auction_of(vera, bob, 700);
    auto const alone = auction_of(vera, {}, 0);
    auto const won_from_her = auction_of(vera, bob, 200, now - 1);
    auto const unsold = auction_of(vera, {}, 0, now - 1);
    auto const her_offer = auction_of(cid, vera, 300);
    auto const she_won = auction_of(cid, vera, 1000, now - 1);
    auto const of_others = auction_of(cid, bob, 60);
    auto const broken = auction_of(vera, bob, 11, now - 1, false); // its item was lost once: his money is not
    auto const echo = erase(vera);

    BOOST_TEST(by_mail(bob) == 700 + 11);
    BOOST_TEST(mailed_to(won_from_her.item) == bob); // he had won it: no money back
    BOOST_TEST(by_mail(cid) == 1000 + 100 - 50);     // the price, the deposit, less the cut
    for (auto const& gone : {offered, alone, unsold, she_won})
        BOOST_TEST(!place(gone.item).has_value());
    for (auto const& over : {offered, alone, won_from_her, unsold, she_won, broken})
        BOOST_TEST(number(std::format("SELECT count(*) FROM auction WHERE auction_id = {}", over.mail)) == 0);
    BOOST_TEST(number(std::format("SELECT current_bid * 10 + row_version FROM auction WHERE auction_id = {} AND bidder_id IS NULL", her_offer.mail)) == 1);
    BOOST_TEST(number(std::format("SELECT current_bid FROM auction WHERE auction_id = {}", of_others.mail)) == 60);
    BOOST_TEST(place(of_others.item).has_value());
    BOOST_TEST(std::ranges::none_of(echo.told, [this](Told const& one) { return one.character == vera; }));
    BOOST_TEST(std::ranges::count(echo.told, bob, &Told::character) == 4); // two offers back, one won: a letter, and the news of it
}

// What still names her reads as somebody unknown, and ends as it should.
BOOST_FIXTURE_TEST_CASE(what_still_names_an_erased_character_does_no_harm, Everything)
{
    fill();
    auto const old = letter({.from = vera, .to = bob, .money = 40, .has_item = true, .arrives = now - month, .expires = now - 1});
    auto const read_later = letter({.from = vera, .to = bob, .money = 5, .has_item = true});
    erase(vera);

    std::array const asked{vera, bob};
    auto const names = names_of(*db, 3, asked).value();
    BOOST_TEST((names.names.at(0).state != msg::NameState::known));
    BOOST_TEST((names.names.at(1).state == msg::NameState::known));
    BOOST_TEST(!name_of(*db, 3, vera).value().has_value());
    auto const box = mailbox(*db, here, {.character = bob, .epoch = b, .limit = 50}, now).value();
    BOOST_TEST((box.result == msg::MailListResult::ok));
    BOOST_TEST(std::ranges::count(box.mails, vera, &msg::MailEntry::sender) == 3);
    BOOST_TEST(guild_log(*db, {.realm = 3, .guild = other_guild}).value().found);
    BOOST_TEST(guild_log(*db, {.realm = 3, .guild = guild}).value().found);

    auto const back = db->transaction([&] { return mail(*db, here, msg::MailReturn{.key = 9, .receiver = {bob, b, 1}, .mail = from_db(read_later.mail), .expire_in = 100}, now); });
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST((back->reply.result == msg::EconomyResult::recipient_not_found));
    auto const cleared = db->transaction([&] { return clear_too_old(*db, 3, now); });
    BOOST_REQUIRE(cleared.has_value());
    BOOST_TEST(cleared->gone == 1U); // nobody is left to take it back
    BOOST_TEST(cleared->damaged.empty());
    BOOST_TEST(!place(old.item).has_value());
}

BOOST_FIXTURE_TEST_CASE(not_while_a_map_holds_it_and_only_a_deleted_one_when_asked_so, Everything)
{
    Echo echo;
    fill();
    auto const epoch = taken(vera);
    auto const held = erase_character(*db, echo, 3, vera, now, false);
    BOOST_REQUIRE(!held);
    BOOST_TEST((held.error().why == Why::in_play));
    auto const account = erase_account(*db, echo, 3, 70, now);
    BOOST_REQUIRE(!account);
    BOOST_TEST((account.error().why == Why::in_play));
    BOOST_REQUIRE(free_leases(*db, std::array{HeldBy{vera, here.process, epoch}}, Left::where_it_is).has_value());
    BOOST_TEST((erase_character(*db, echo, 3, vera, now, true).error().why == Why::not_deleted));
    BOOST_TEST((erase_character(*db, echo, 2, vera, now, false).error().why == Why::not_found));
    BOOST_TEST(echo.told.empty());
    BOOST_TEST(echo.news.contacts.empty());
    BOOST_TEST(read(vera).name == "Vera");
    BOOST_REQUIRE(delete_character(*db, news, 3, vera, now).has_value());
    auto const gone = erase_character(*db, echo, 3, vera, now, true);
    BOOST_REQUIRE(gone.has_value());
    BOOST_TEST(gone->name == "Vera");
    BOOST_TEST(gone->account == 70);
    nothing_left_of(vera);
    BOOST_TEST((erase_character(*db, echo, 3, vera, now, true).error().why == Why::not_found));
}

// Two characters of one account that wrote to each other, one of them deleted before; and those of the others stay.
BOOST_FIXTURE_TEST_CASE(all_those_of_an_account_a_few_at_a_time, Everything)
{
    fill();
    auto const alt = guid(make("Alt", 3, 70));
    auto const elsewhere = make("Far", 2, 70);
    letter({.from = vera, .to = alt, .cod = 10, .has_item = true});
    letter({.from = alt, .to = vera, .cod = 10, .has_item = true});
    letter({.from = alt, .to = vera, .money = 10, .arrives = now + 60});
    auction_of(vera, alt, 25);
    auction_of(alt, vera, 25, now - 1);
    BOOST_REQUIRE(delete_character(*db, news, 3, alt, now).has_value());
    for (auto const* name : {"Aa", "Bb", "Cc"})
        make(name, 3, 70);
    auto const others = number("SELECT count(*) FROM character_identity WHERE account_id <> 70");
    std::size_t erased = 0;
    for (int again = 0; again < 4; ++again)
    {
        Echo echo;
        auto const some = erase_account(*db, echo, 3, 70, now, 2);
        BOOST_REQUIRE_MESSAGE(some, (some ? std::string{} : store::describe(some.error().error)));
        erased += some->characters;
        BOOST_TEST(some->more == (again < 2));
    }
    BOOST_TEST(erased == 5U);
    nothing_left_of(vera);
    nothing_left_of(alt);
    BOOST_TEST(number("SELECT count(*) FROM character_identity WHERE account_id <> 70") == others);
    BOOST_TEST(find_character(*db, 2, elsewhere.id).has_value()); // of another realm: asked for there
}

BOOST_FIXTURE_TEST_CASE(the_deleted_ones_go_once_they_are_old_enough, Everything)
{
    std::vector<std::int64_t> ids;
    for (std::string const name : {"Aa", "Bb", "Cc", "Dd", "Ee"})
        ids.push_back(make(name).id);
    for (std::size_t i = 0; i < ids.size(); ++i)
        BOOST_REQUIRE(delete_character(*db, news, 3, ids[i], now - month - 2 + static_cast<std::int64_t>(i)).has_value());
    BOOST_TEST(deleted_before(*db, 3, now - month).value() == 3); // "Cc" was exactly then
    BOOST_TEST(deleted_before(*db, 2, now - month).value() == 0);
    // One the database refuses to let go: the others do not wait for it.
    must("INSERT INTO guild (guild_id, realm_id, name, name_key, leader_id, created_at, row_version) VALUES (5000, 3, 'Odd', 'odd', ?, 0, 1)", ids[0]);
    Echo echo;
    auto const some = db->transaction([&] { return erase_deleted(*db, echo, 3, now - month, now, {}, 2); });
    BOOST_REQUIRE(some.has_value());
    BOOST_TEST(some->characters == 1U);
    BOOST_TEST(some->more);
    BOOST_REQUIRE(some->damaged.size() == 1);
    BOOST_TEST(some->damaged.front().id == ids[0]);
    auto const rest = db->transaction([&] { return erase_deleted(*db, echo, 3, now - month, now, some->last, 2); });
    BOOST_REQUIRE(rest.has_value());
    BOOST_TEST(rest->characters == 1U);
    BOOST_TEST(!rest->more);
    BOOST_TEST(rest->damaged.empty());
    BOOST_TEST(deleted_before(*db, 3, now).value() == 3); // the odd one, and the two that are not old enough
    BOOST_TEST(restore_character(*db, 3, ids[3], rules).has_value());
}

// A base of before the flights were kept, with something in every table that it had: it becomes the one of today, and not a value of it changes.
BOOST_FIXTURE_TEST_CASE(a_base_of_the_fourteenth_version_loses_nothing, Everything)
{
    fill();
    auto before = schema();
    before.migrations.resize(14);
    auto const model = store::model_of(before).value();
    using Cell = std::variant<std::monostate, std::int64_t, double, std::string, std::vector<std::uint8_t>>;
    using Rows = std::multiset<std::vector<Cell>>;
    auto const columns_of = [](store::Table const& table) {
        std::string out;
        for (auto const& column : table.columns)
            out += (out.empty() ? "" : ", ") + column.name;
        return out;
    };
    auto const all_of = [&](store::Database& from, store::Table const& table) {
        Rows out;
        auto const done = store::each_row(from.query(std::format("SELECT {} FROM {}", columns_of(table), table.name)), [&](store::Statement const& row) {
            std::vector<Cell> cells;
            for (int i = 0; auto const& column : table.columns)
            {
                if (row.is_null(i))
                    cells.emplace_back(std::monostate{});
                else if (column.type == store::ColumnType::integer)
                    cells.emplace_back(row.int64(i));
                else if (column.type == store::ColumnType::real)
                    cells.emplace_back(row.real(i));
                else if (column.type == store::ColumnType::text)
                    cells.emplace_back(row.text(i));
                else
                    cells.emplace_back(std::vector<std::uint8_t>{row.blob(i).begin(), row.blob(i).end()});
                ++i;
            }
            out.insert(std::move(cells));
        });
        BOOST_REQUIRE_MESSAGE(done, table.name << ": " << (done ? std::string{} : store::describe(done.error())));
        return out;
    };

    cm::test::TempDir older{"cm_vault_db"};
    std::unique_ptr<cm::test::ServerDatabase> other;
    store::Place where = older / "store.db";
    if (engine() != store::Engine::sqlite)
    {
        other = std::make_unique<cm::test::ServerDatabase>(engine());
        where = other->options();
    }
    std::map<std::string, Rows> written;
    {
        auto on = other ? store::Database::connect(other->options()) : store::Database::open(older / "store.db");
        BOOST_REQUIRE(on.has_value());
        BOOST_REQUIRE(store::migrate(*on, before, {.binary_version = "older", .now = now, .backup = false}).has_value());
        std::size_t filled = 0;
        for (auto const& table : model.tables) // parents first
        {
            auto const& rows = written[table.name] = all_of(*db, table);
            std::string marks;
            for (std::size_t i = 0; i < table.columns.size(); ++i)
                marks += i == 0 ? "?" : ", ?";
            for (auto const& row : rows)
            {
                auto statement = on->prepare(std::format("INSERT INTO {} ({}) VALUES ({})", table.name, columns_of(table), marks));
                BOOST_REQUIRE(statement.has_value());
                for (int i = 1; auto const& cell : row)
                    std::visit(
                        [&]<class T>(T const& value) {
                            if constexpr (std::is_same_v<T, std::monostate>)
                                BOOST_REQUIRE(statement->bind_null(i++).has_value());
                            else
                                BOOST_REQUIRE(statement->bind_value(i++, value).has_value());
                        },
                        cell);
                auto const done = statement->run();
                BOOST_REQUIRE_MESSAGE(done, table.name << ": " << (done ? std::string{} : store::describe(done.error())));
            }
            filled += rows.empty() ? 0U : 1U;
        }
        BOOST_TEST(filled >= 35U);
        BOOST_TEST(!written.contains("character_taxi_node"));
    }

    auto opened = open_database(where, "test", now);
    BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
    BOOST_TEST(opened->migration.from == 14U);
    for (auto const& table : model.tables)
        BOOST_TEST((all_of(opened->db, table) == written.at(table.name)), table.name);
    db = std::make_unique<store::Database>(std::move(opened->db));
    // She plays on, and what is new is kept with the rest.
    auto const epoch = taken(vera);
    auto const old = loaded(vera, epoch).image.rows;
    BOOST_TEST(old.character_taxi_node.empty());
    BOOST_TEST(!old.character_place->transport_guid.has_value());
    BOOST_TEST(!old.character_spell.empty());
    auto next = old;
    next.character_taxi_node = {{.node_id = 2}, {.node_id = 45}};
    next.character_taxi_path = {{.step = 1, .node_id = 2}, {.step = 2, .node_id = 45}};
    auto& place = *next.character_place;
    place.transport_guid = 0xFFFF'0000'0000'0001;
    place.transport_x = place.transport_y = place.transport_z = place.transport_o = 0.5;
    msg::WriteEntry write{vera, epoch, 1, {}};
    write.difference.changes = msg::rows::difference(old, next);
    auto const answer = one(write);
    BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
    BOOST_TEST((loaded(vera, epoch).image.rows == next));
}

BOOST_AUTO_TEST_SUITE_END()
