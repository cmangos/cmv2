// SPDX-License-Identifier: MIT
#include "vault/db/Database.h"

#include "vault/db/Guilds.h"

#include <cm/link/Expansion.h>
#include <cm/link/Limits.h>
#include <cm/link/msg/Realm.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialPeople.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/link/msg/StoreClient.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/store/Tables.h>

#include <filesystem>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cm::vault
{

namespace
{

namespace limits = cm::link::limits;
using namespace cm::store;

constexpr std::uint32_t name_length = link::msg::max_name_characters;
constexpr std::uint32_t name_key_length = 2 * name_length; // a letter may become two in lower case

Column byte(std::string name)
{
    auto column = integer(std::move(name));
    column.between(0, 255);
    return column;
}

Column realm_ref()
{
    auto column = integer("realm_id");
    column.references("realm", "realm_id");
    return column;
}

// The key of a table that holds one row per character.
Column character_ref()
{
    auto column = integer("character_id");
    column.primary_key().references("character_identity", "character_id", OnDelete::cascade);
    return column;
}

// What belongs to an item goes with it.
Column item_ref()
{
    auto column = integer("item_id");
    column.references("item", "item_id", OnDelete::cascade);
    return column;
}

std::vector<Operation> items()
{
    std::vector<Operation> out;
    out.push_back(create_table(table("high_mark", {integer("kind").primary_key(), integer("next_value").at_least(1)})));
    auto reserve = table("id_reserve",
        {integer("process_id"), integer("kind"), integer("first_id").at_least(1), integer("last_id").at_least(1), integer("given_at")});
    reserve.primary_key({"process_id", "kind", "first_id"}).check("last_id >= first_id");
    out.push_back(create_table(std::move(reserve)));

    auto holder = table("item_holder", {integer("holder_kind").between(1, 4), integer("holder_id"), realm_ref()});
    holder.primary_key({"holder_kind", "holder_id"});
    out.push_back(create_table(std::move(holder)));
    out.push_back(create_index(unique_index("uq_item_holder_realm", "item_holder", {"holder_kind", "holder_id", "realm_id"})));
    out.push_back(sql("INSERT INTO item_holder (holder_kind, holder_id, realm_id) SELECT 1, character_id, realm_id FROM character_identity"));

    auto number = integer("item_id");
    number.unique().between(1, static_cast<std::int64_t>(link::msg::max_item_id));
    auto item = table("item",
        {integer("holder_kind"), integer("holder_id"), integer("realm_id"), integer("container"), integer("slot"), number, integer("entry"),
            integer("stack_count").at_least(1), integer("flags").default_value(0), integer("durability").default_value(0),
            integer("random_property").default_value(0), integer("suffix_factor").default_value(0), integer("creator_id").nullable(),
            integer("gift_creator_id").nullable(), integer("text_id").nullable(), integer("duration_s").nullable(),
            integer("played_time_s").nullable()});
    item.primary_key({"holder_kind", "holder_id", "realm_id", "container", "slot"})
        .references({"holder_kind", "holder_id", "realm_id"}, "item_holder", {"holder_kind", "holder_id", "realm_id"});
    out.push_back(create_table(std::move(item)));

    auto enchantment = table("item_enchantment", {item_ref(), integer("enchant_slot").at_least(0), integer("enchantment_id"),
                                                     integer("duration_ms").default_value(0), integer("charges").default_value(0)});
    enchantment.primary_key({"item_id", "enchant_slot"});
    out.push_back(create_table(std::move(enchantment)));
    auto charge = table("item_spell_charge", {item_ref(), integer("spell_index").at_least(0), integer("charges")});
    charge.primary_key({"item_id", "spell_index"});
    out.push_back(create_table(std::move(charge)));
    out.push_back(create_table(
        table("item_gift", {item_ref().primary_key(), integer("original_entry"), integer("original_flags")})));
    auto loot = table("item_loot", {item_ref(), integer("loot_index"), integer("entry"), integer("stack_count"),
                                       integer("random_property").default_value(0), integer("suffix_factor").default_value(0)});
    loot.primary_key({"item_id", "loot_index"});
    out.push_back(create_table(std::move(loot)));
    return out;
}

Column yes_or_no(std::string name)
{
    auto column = integer(std::move(name));
    column.between(0, 1).default_value(0);
    return column;
}

std::vector<Operation> mail()
{
    std::vector<Operation> out;
    out.push_back(create_index(index("ix_item_text", "item", {"text_id"})));
    out.push_back(create_table(table("item_text",
        {integer("text_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(), realm_ref(), text("body_text"),
            integer("created_at")})));
    auto letter = table("mail",
        {integer("mail_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(),
            integer("holder_kind").between(2, 2).default_value(2), integer("realm_id"),
            integer("receiver_id").references("character_identity", "character_id"),
            integer("sender_kind").between(0, static_cast<std::int64_t>(link::msg::MailSenderKind::system)),
            integer("sender_character_id").nullable(), integer("sender_entry").nullable(), integer("stationery").default_value(41),
            integer("mail_template_id").nullable(), text("subject", link::msg::max_mail_subject).default_value(""),
            integer("text_id").nullable().references("item_text", "text_id"), integer("money").at_least(0).default_value(0),
            integer("cod").at_least(0).default_value(0), yes_or_no("is_read"), yes_or_no("is_returned"), yes_or_no("is_copied"),
            yes_or_no("is_cod_payment"), integer("deliver_at"), integer("expire_at")});
    // It goes only with its row of item_holder, which stays as long as an item is in it.
    letter.references({"holder_kind", "mail_id", "realm_id"}, "item_holder", {"holder_kind", "holder_id", "realm_id"});
    out.push_back(create_table(std::move(letter)));
    out.push_back(create_index(index("ix_mail_receiver", "mail", {"receiver_id", "deliver_at"})));
    out.push_back(create_index(index("ix_mail_expire", "mail", {"realm_id", "expire_at"})));
    return out;
}

std::vector<Operation> contacts()
{
    auto other = integer("contact_id");
    other.references("character_identity", "character_id", OnDelete::cascade);
    auto owner = integer("character_id");
    owner.references("character_identity", "character_id", OnDelete::cascade);
    auto contact = table("character_contact",
        {owner, other, yes_or_no("is_friend"), yes_or_no("is_ignored"), text("note", link::msg::max_contact_note).default_value("")});
    contact.primary_key({"character_id", "contact_id"});
    std::vector<Operation> out;
    out.push_back(create_table(std::move(contact)));
    out.push_back(create_index(index("ix_character_contact_of", "character_contact", {"contact_id"})));
    return out;
}

std::vector<Operation> groups()
{
    auto leader = integer("leader_id");
    leader.references("character_identity", "character_id");
    // Not "group": the word is taken everywhere.
    auto party = table("party",
        {integer("party_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(), realm_ref(), leader, yes_or_no("is_raid"),
            integer("loot_method").between(0, static_cast<std::int64_t>(link::msg::LootMethod::need_before_greed)),
            integer("loot_threshold").between(link::msg::min_loot_threshold, link::msg::max_loot_threshold), integer("looter_id").nullable(),
            integer("dungeon_difficulty").between(0, link::msg::max_dungeon_difficulty).default_value(0),
            integer("raid_difficulty").between(0, link::msg::max_raid_difficulty).default_value(0), integer("row_version").at_least(1)});
    auto in = integer("party_id");
    in.references("party", "party_id", OnDelete::cascade);
    std::vector<Operation> out;
    out.push_back(create_table(std::move(party)));
    out.push_back(create_table(table("party_member",
        {character_ref(), in, integer("join_order").at_least(1), integer("subgroup").between(0, link::msg::subgroup_count - 1).default_value(0),
            yes_or_no("is_assistant"), yes_or_no("is_main_tank"), yes_or_no("is_main_assist")})));
    out.push_back(create_index(index("ix_party_member_of", "party_member", {"party_id"})));
    out.push_back(create_index(index("ix_party_leader", "party", {"leader_id"})));
    return out;
}

std::vector<Operation> guilds()
{
    auto const guild_ref = [] {
        auto column = integer("guild_id");
        column.references("guild", "guild_id");
        return column;
    };
    auto leader = integer("leader_id");
    leader.references("character_identity", "character_id");
    std::vector<Operation> out;
    out.push_back(create_table(table("guild",
        {integer("guild_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(), realm_ref(), text("name", guild_text::name).not_empty(),
            text("name_key", 2 * guild_text::name).not_empty(), leader, text("motd", guild_text::motd).default_value(""),
            text("info", guild_text::info).default_value(""), integer("created_at"), integer("row_version").at_least(1)})));
    out.push_back(create_index(unique_index("uq_guild_name", "guild", {"realm_id", "name_key"})));
    out.push_back(create_index(index("ix_guild_leader", "guild", {"leader_id"})));
    auto rank = table("guild_rank", {guild_ref(), integer("rank_index").between(0, link::msg::max_guild_rank_count - 1),
                                        text("rank_name", guild_text::rank).not_empty(), integer("rights").between(0, link::msg::guild_right::all)});
    rank.primary_key({"guild_id", "rank_index"});
    out.push_back(create_table(std::move(rank)));
    auto member = table("guild_member", {character_ref(), integer("guild_id"), integer("rank_index"),
                                            text("public_note", guild_text::note).default_value(""),
                                            text("officer_note", guild_text::note).default_value(""), integer("joined_at")});
    member.references({"guild_id", "rank_index"}, "guild_rank", {"guild_id", "rank_index"});
    out.push_back(create_table(std::move(member)));
    out.push_back(create_index(index("ix_guild_member_of", "guild_member", {"guild_id", "rank_index"})));
    auto event = table("guild_event", {guild_ref(), integer("event_id").at_least(1),
                                          integer("event_kind").between(0, static_cast<std::int64_t>(link::msg::GuildLogKind::left)),
                                          integer("actor_id").nullable(), integer("target_id").nullable(), integer("new_rank"), integer("happened_at")});
    event.primary_key({"guild_id", "event_id"});
    out.push_back(create_table(std::move(event)));
    return out;
}

std::vector<Operation> auctions()
{
    auto const player = [](std::string name) {
        auto column = integer(std::move(name));
        column.references("character_identity", "character_id");
        return column;
    };
    auto bidder = player("bidder_id");
    bidder.nullable();
    auto lot = table("auction",
        {integer("auction_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(), integer("holder_kind").between(3, 3).default_value(3),
            integer("realm_id"), integer("house").between(0, static_cast<std::int64_t>(link::msg::AuctionHouse::neutral)), player("seller_id"),
            integer("start_bid").at_least(1), integer("buyout").at_least(0).default_value(0), integer("current_bid").at_least(0).default_value(0), bidder,
            integer("deposit").at_least(0).default_value(0), integer("cut_permille").between(0, link::msg::max_cut_permille), integer("expire_at"),
            integer("money_delay").at_least(0).default_value(0), integer("mail_stays").at_least(0), integer("row_version").at_least(0).default_value(0)});
    lot.check("(bidder_id IS NULL) = (current_bid = 0)");
    // As for a mail: it goes only with its row of item_holder, which stays as long as an item is in it.
    lot.references({"holder_kind", "auction_id", "realm_id"}, "item_holder", {"holder_kind", "holder_id", "realm_id"});
    std::vector<Operation> out;
    out.push_back(create_table(std::move(lot)));
    out.push_back(create_index(index("ix_auction_expire", "auction", {"realm_id", "expire_at"})));
    out.push_back(create_index(index("ix_auction_seller", "auction", {"seller_id"})));
    out.push_back(create_index(index("ix_auction_bidder", "auction", {"bidder_id"})));
    return out;
}

// What erasing a character looks for.
std::vector<Operation> erasing()
{
    std::vector<Operation> out;
    out.push_back(create_index(index("ix_mail_sender", "mail", {"sender_character_id"})));
    out.push_back(create_index(index("ix_mail_text", "mail", {"text_id"}))); // whether a text still serves
    out.push_back(create_index(index("ix_character_deleted", "character_identity", {"realm_id", "deleted_at"})));
    return out;
}

// What its map writes of a character: the same columns and the same bounds as in schema/character/.
std::vector<Operation> sheet()
{
    auto const some = [](std::string name) { return integer(std::move(name)).nullable().at_least(0); };
    auto const count = [](std::string name) { return integer(std::move(name)).at_least(0).default_value(0); };
    auto table_of_it = table("character_sheet",
        {character_ref(), some("mana"), some("rage"), some("energy"), some("runic_power"), some("home_map_id"), some("home_zone_id"),
            real("home_x").nullable(), real("home_y").nullable(), real("home_z").nullable(), real("rest_bonus").default_value(0.0),
            yes_or_no("is_resting"), count("chosen_title"), integer("watched_faction").nullable(), integer("ammo_entry").nullable(),
            count("bank_bag_slots"), byte("action_bars_shown").default_value(0), yes_or_no("helm_hidden"), yes_or_no("cloak_hidden"),
            integer("spec_count").at_least(1).default_value(1), count("active_spec"), count("talent_reset_cost"),
            integer("talent_reset_at").nullable(), count("dungeon_difficulty"), count("raid_difficulty"), yes_or_no("outfit_given"),
            yes_or_no("spells_given")});
    table_of_it.check("(home_map_id IS NULL) = (home_zone_id IS NULL)")
        .check("(home_map_id IS NULL) = (home_x IS NULL)")
        .check("(home_map_id IS NULL) = (home_y IS NULL)")
        .check("(home_map_id IS NULL) = (home_z IS NULL)");
    std::vector<Operation> out;
    out.push_back(create_table(std::move(table_of_it)));
    return out;
}

std::vector<Operation> own_rows()
{
    constexpr std::uint32_t most_bits = 8192; // bytes
    auto const owner = [] {
        auto column = integer("character_id");
        column.references("character_identity", "character_id", OnDelete::cascade);
        return column;
    };
    auto const from_0 = [](std::string name) { return integer(std::move(name)).at_least(0); };
    auto const zero = [](std::string name) { return integer(std::move(name)).default_value(0); };
    std::vector<Operation> out;
    auto const add = [&out](std::string name, std::vector<Column> columns, std::initializer_list<std::string_view> key) {
        auto one = table(std::move(name), std::move(columns));
        one.primary_key(key);
        out.push_back(create_table(std::move(one)));
    };
    auto const add_child = [&out](std::string name, std::vector<Column> columns, std::initializer_list<std::string_view> key, std::string parent,
                               std::initializer_list<std::string_view> parent_key) {
        auto one = table(std::move(name), std::move(columns));
        one.primary_key(key).references(parent_key, std::move(parent), parent_key, OnDelete::cascade);
        out.push_back(create_table(std::move(one)));
    };

    add("character_outfit", {owner(), from_0("equip_slot"), integer("display_id"), integer("inventory_type"), zero("enchant_visual")},
        {"character_id", "equip_slot"});
    out.push_back(create_table(table("character_bits",
        {character_ref(), blob("explored_areas", most_bits), blob("known_titles", most_bits)})));

    add("character_spell", {owner(), integer("spell_id"), yes_or_no("active").default_value(1), yes_or_no("disabled")}, {"character_id", "spell_id"});
    add("character_talent", {owner(), from_0("spec").default_value(0), integer("talent_id"), from_0("talent_rank")},
        {"character_id", "spec", "talent_id"});
    add("character_glyph", {owner(), from_0("spec"), from_0("glyph_slot"), integer("glyph_id")}, {"character_id", "spec", "glyph_slot"});
    add("character_spell_cooldown",
        {owner(), integer("spell_id"), zero("item_entry"), zero("category_id"), integer("remaining_ms"), zero("category_remaining_ms"),
            integer("saved_at")},
        {"character_id", "spell_id"});
    // The caster is a GUID, bit for bit: a number below 0 may be one.
    add("character_aura",
        {owner(), integer("aura_index"), integer("spell_id"), integer("caster_guid"), integer("item_id").nullable(),
            integer("stack_count").default_value(1), zero("charges"), integer("max_duration_ms"), integer("remaining_ms")},
        {"character_id", "aura_index"});
    add_child("character_aura_effect",
        {integer("character_id"), integer("aura_index"), from_0("effect_index"), zero("base_points"), zero("periodic_time_ms")},
        {"character_id", "aura_index", "effect_index"}, "character_aura", {"character_id", "aura_index"});

    add("character_skill", {owner(), integer("skill_id"), integer("skill_value"), integer("skill_max")}, {"character_id", "skill_id"});
    add("character_skill_forgotten", {owner(), integer("skill_id"), integer("skill_value")}, {"character_id", "skill_id"});
    add("character_reputation", {owner(), integer("faction_id"), integer("standing"), zero("flags")}, {"character_id", "faction_id"});
    add("character_action", {owner(), from_0("spec").default_value(0), from_0("button"), integer("action_id"), integer("action_type")},
        {"character_id", "spec", "button"});

    add("character_equipment_set",
        {owner(), from_0("set_index"), integer("set_id").unique(), text("name", 31), text("icon_name", 100), zero("ignore_mask")},
        {"character_id", "set_index"});
    add_child("character_equipment_set_item", {integer("character_id"), integer("set_index"), from_0("equip_slot"), integer("item_id")},
        {"character_id", "set_index", "equip_slot"}, "character_equipment_set", {"character_id", "set_index"});

    out.push_back(create_table(table("character_corpse",
        {character_ref(), integer("corpse_id").unique(), integer("map_id"), integer("instance_id").nullable(), real("pos_x"), real("pos_y"),
            real("pos_z"), real("orientation"), integer("corpse_type"),
            integer("phase_mask").between(0, std::numeric_limits<std::uint32_t>::max()).default_value(1), integer("created_at")})));
    return out;
}

// What its client asks to be kept (ClientData.h).
std::vector<Operation> client_data()
{
    using namespace link::msg;
    auto const slot = [](std::string name, std::vector<Column> whose, std::initializer_list<std::string_view> key) {
        whose.push_back(integer("slot").between(0, max_client_data_slot));
        whose.push_back(integer("changed_at"));
        whose.push_back(integer("text_size").between(1, max_client_data_size));
        whose.push_back(blob("digest", max_client_data_digest));
        whose.push_back(blob("content"));
        auto one = table(std::move(name), std::move(whose));
        one.primary_key(key);
        return create_table(std::move(one));
    };
    auto const account = [] { return integer("account_id").at_least(1); };
    auto const family = [] { return text("client_family", limits::name).not_empty(); };
    auto owner = integer("character_id");
    owner.references("character_identity", "character_id", OnDelete::cascade);
    std::vector<Operation> out;
    out.push_back(slot("account_client_data", {account(), family()}, {"account_id", "client_family", "slot"}));
    out.push_back(slot("character_client_data", {owner}, {"character_id", "slot"}));
    auto seen = table("account_tutorial", {account(), family(), blob("seen", max_tutorial_bytes)});
    seen.primary_key({"account_id", "client_family"});
    out.push_back(create_table(std::move(seen)));
    return out;
}

// The tickets to the game masters (Tickets.h). The account of a game master is the login service's: not here.
std::vector<Operation> tickets()
{
    auto author = integer("character_id");
    author.references("character_identity", "character_id", OnDelete::cascade);
    std::vector<Operation> out;
    out.push_back(create_table(table("gm_ticket",
        {integer("ticket_id").between(1, std::numeric_limits<std::uint32_t>::max()).primary_key(), realm_ref(), author, byte("category"),
            integer("state").between(0, static_cast<std::int64_t>(link::msg::TicketState::answered)), integer("map_id").at_least(0), real("pos_x"), real("pos_y"),
            real("pos_z"), text("body_text"), integer("created_at"), integer("updated_at"), integer("seen_at").nullable(), integer("closed_at").nullable(),
            integer("assignee_account_id").nullable().at_least(1), text("answer"), text("notes")})));
    out.push_back(create_index(index("ix_gm_ticket_author", "gm_ticket", {"character_id", "state"})));
    out.push_back(create_index(index("ix_gm_ticket_wait", "gm_ticket", {"realm_id", "state", "created_at"})));
    return out;
}

// The calendar (Calendar.h). Its dates are numbers of the client, not seconds.
std::vector<Operation> calendar()
{
    using namespace link::msg;
    auto const most = std::int64_t{std::numeric_limits<std::uint32_t>::max()};
    auto const player = [](std::string name) {
        auto column = integer(std::move(name));
        column.references("character_identity", "character_id", OnDelete::cascade);
        return column;
    };
    auto guild = integer("guild_id");
    guild.nullable().references("guild", "guild_id", OnDelete::cascade);
    std::vector<Operation> out;
    out.push_back(create_table(table("calendar_event",
        {integer("event_id").between(1, most).primary_key(), realm_ref(), player("creator_id"), guild, text("title", max_calendar_title).not_empty(), text("body_text"),
            integer("event_type").between(0, 4), integer("repeat_option").between(0, 3), integer("dungeon_id").between(0, most), integer("starts_at").between(0, most),
            integer("locks_at").between(0, most), integer("flags").between(0, most)})));
    out.push_back(create_index(index("ix_calendar_event_creator", "calendar_event", {"creator_id"})));
    out.push_back(create_index(index("ix_calendar_event_guild", "calendar_event", {"guild_id", "starts_at"})));
    out.push_back(create_index(index("ix_calendar_event_time", "calendar_event", {"realm_id", "starts_at"})));
    auto to = integer("event_id");
    to.references("calendar_event", "event_id", OnDelete::cascade);
    out.push_back(create_table(table("calendar_invite",
        {integer("invite_id").between(1, most).primary_key(), to, player("character_id"), integer("status").between(0, static_cast<std::int64_t>(GuestStatus::tentative)),
            integer("moderation").between(0, static_cast<std::int64_t>(GuestRank::creator)), integer("answered_at").between(0, most)})));
    out.push_back(create_index(unique_index("uq_calendar_invite", "calendar_invite", {"event_id", "character_id"})));
    out.push_back(create_index(index("ix_calendar_invite_of", "calendar_invite", {"character_id"})));
    return out;
}

// Its flights, and the transport it is aboard: the same columns as in schema/character/.
std::vector<Operation> travels()
{
    auto const owner = [] {
        auto column = integer("character_id");
        column.references("character_identity", "character_id", OnDelete::cascade);
        return column;
    };
    std::vector<Operation> out;
    auto known = table("character_taxi_node", {owner(), integer("node_id")});
    known.primary_key({"character_id", "node_id"});
    out.push_back(create_table(std::move(known)));
    auto flight = table("character_taxi_path", {owner(), integer("step"), integer("node_id")});
    flight.primary_key({"character_id", "step"});
    out.push_back(create_table(std::move(flight)));
    out.push_back(add_column("character_place", integer("transport_guid").nullable())); // a GUID, bit for bit
    for (auto const* const name : {"transport_x", "transport_y", "transport_z", "transport_o"})
        out.push_back(add_column("character_place", real(name).nullable()));
    return out;
}

std::vector<Migration> migrations()
{
    std::vector<Operation> first;
    first.push_back(create_table(
        table("setting", {text("setting_key", limits::setting_key).primary_key(), text("value"), integer("updated_at")})));
    first.push_back(create_table(table("realm",
        {integer("realm_id").between(limits::min_realm_id, limits::max_realm_id).primary_key(),
            integer("expansion").between(0, static_cast<std::int64_t>(link::expansion_count) - 1),
            text("place", limits::text).default_value("")})));

    // Not "character": the word is taken in MySQL.
    first.push_back(create_table(table("character_identity",
        {integer("character_id").auto_increment(), realm_ref(), integer("account_id").at_least(1),
            text("name", name_length).not_empty(), text("name_key", name_key_length).not_empty(), byte("race"), byte("class"), integer("gender").between(0, 1), byte("skin"),
            byte("face"), byte("hair_style"), byte("hair_color"), byte("facial_style"), integer("created_at"),
            integer("deleted_at").nullable()})));
    first.push_back(create_index(index("ix_character_account", "character_identity", {"account_id", "realm_id"})));
    first.push_back(create_index(index("ix_character_search", "character_identity", {"realm_id", "name_key"})));

    auto in_use = integer("character_id");
    in_use.unique().references("character_identity", "character_id", OnDelete::cascade);
    auto name = table("character_name", {realm_ref(), text("name_key", name_key_length).not_empty(), in_use});
    name.primary_key({"realm_id", "name_key"});
    first.push_back(create_table(std::move(name)));
    auto reserved = table("reserved_name", {realm_ref(), text("name_key", name_key_length).not_empty(), integer("added_at")});
    reserved.primary_key({"realm_id", "name_key"});
    first.push_back(create_table(std::move(reserved)));

    auto place = table("character_place",
        {character_ref(), integer("map_id").at_least(0), integer("zone_id").at_least(0), real("pos_x"), real("pos_y"), real("pos_z"),
            real("orientation"), integer("instance_id").nullable(), integer("return_map_id").nullable(), real("return_x").nullable(),
            real("return_y").nullable(), real("return_z").nullable(), real("return_o").nullable()});
    place.check("(return_map_id IS NULL) = (return_x IS NULL)");
    first.push_back(create_table(std::move(place)));
    first.push_back(create_table(table("character_progress",
        {character_ref(), integer("level").between(1, 255), integer("xp").at_least(0).default_value(0),
            integer("money").at_least(0).default_value(0), integer("health").at_least(0),
            integer("played_total").at_least(0).default_value(0), integer("played_level").at_least(0).default_value(0),
            integer("logout_at").nullable()})));

    std::vector<Operation> second;
    second.push_back(create_table(table("character_lease",
        {character_ref(), integer("epoch").at_least(0).default_value(0), integer("last_seq").at_least(0).default_value(0),
            integer("needs_full").between(0, 1).default_value(0), integer("process_id").nullable(), integer("granted_at").nullable(),
            integer("set_aside_at").nullable(), text("set_aside_why", limits::text).nullable()})));
    second.push_back(add_column("character_identity", integer("must_rename").between(0, 1).default_value(0)));
    return {{1, "realms, characters, names", std::move(first)}, {2, "who holds a character", std::move(second)}, {3, "items", items()}, {4, "mail", mail()},
        {5, "friends and ignored", contacts()}, {6, "groups", groups()}, {7, "guilds", guilds()}, {8, "auctions", auctions()}, {9, "to erase characters", erasing()},
        {10, "the sheet of a character", sheet()}, {11, "spells, talents, skills, what a character is", own_rows()},
        {12, "what the clients keep here", client_data()}, {13, "tickets to the game masters", tickets()},
        {14, "the calendar", calendar()}, {15, "flights, and who is aboard a transport", travels()}};
}

} // namespace

Schema schema()
{
    return Schema{application_id, migrations()};
}

cm::expected<MigrationReport, Error> migrate(Database& db, std::string_view software, std::int64_t now)
{
    return store::migrate(db, schema(), {.binary_version = software, .now = now, .backup = true});
}

cm::expected<Opened, Error> open_database(Place const& place, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? Database::open(*file) : Database::connect(std::get<ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    auto report = migrate(*db, software, now);
    if (!report)
        return cm::unexpected(std::move(report).error());
    return Opened{std::move(*db), std::move(*report)};
}

} // namespace cm::vault
