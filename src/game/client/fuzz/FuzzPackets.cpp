// SPDX-License-Identifier: MIT
// Every reader of a packet, on any bytes, in the three versions: nothing past the body is read. What a reader takes, its
// writer writes, and the reader takes again, the same.
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Addons.h"
#include "game/client/packets/Auth.h"
#include "game/client/packets/Channel.h"
#include "game/client/packets/CharCreate.h"
#include "game/client/packets/CharEnum.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Combat.h"
#include "game/client/packets/Compress.h"
#include "game/client/packets/Gossip.h"
#include "game/client/packets/Group.h"
#include "game/client/packets/Inspect.h"
#include "game/client/packets/Inventory.h"
#include "game/client/packets/Items.h"
#include "game/client/packets/Lfg.h"
#include "game/client/packets/Looks.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Movement.h"
#include "game/client/packets/Objects.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/People.h"
#include "game/client/packets/Ping.h"
#include "game/client/packets/Queries.h"
#include "game/client/packets/Speeds.h"
#include "game/client/packets/Talents.h"
#include "game/client/packets/Taxi.h"
#include "game/client/packets/Spells.h"
#include "game/client/packets/Units.h"
#include "game/client/packets/Trade.h"
#include "game/client/packets/Update.h"
#include "game/client/packets/Vendor.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "game/client/testing/ScopedVersion.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace cm::client;

namespace
{

using Body = std::span<const std::uint8_t>;
using Reader = std::size_t (*)(Body);

// Read, and nothing else.
template <auto Read>
std::size_t only(Body body)
{
    return Read(body).has_value() ? 1 : 0;
}

// Written, then read again: what is written the second time is the same.
template <class ReadIt, class WriteIt>
std::size_t again(Body body, ReadIt read, WriteIt write)
{
    auto const value = read(body);
    if (!value)
        return 0;
    std::vector<std::uint8_t> const once = write(*value);
    auto const back = read(Body{once});
    if (!back || write(*back) != once)
        __builtin_trap();
    return 1;
}

constexpr auto readers = std::to_array<Reader>({
    &only<read_cast_spell>,
    &only<read_use_item>,
    &only<read_cancel_cast>,
    &only<read_cancel_spell>,
    &only<read_spell_start>,
    &only<read_spell_go>,
    [](Body b) { return again(b, [](Body one) { return read_unit_move(one); }, write_unit_move); },
    [](Body b) { return again(b, [](Body one) { return read_unit_move(one, true); }, write_unit_move); },
    &only<read_path_done>,
    [](Body b) { return again(b, read_taxi_map, write_taxi_map); },
    [](Body b) { return again(b, read_activate_taxi, write_activate_taxi); },
    [](Body b) { return again(b, read_activate_taxi_express, write_activate_taxi_express); },
    [](Body b) { return again(b, read_attack_swing, write_attack_swing); },
    [](Body b) { return again(b, read_attack_start, write_attack_start); },
    [](Body b) { return again(b, read_attack_stop, write_attack_stop); },
    [](Body b) { return again(b, read_strike, [](Strike const& s) { return write_strike(s).value(); }); },
    [](Body b) { return again(b, read_spell_damage, write_spell_damage); },
    [](Body b) { return again(b, read_spell_log_miss, write_spell_log_miss); },
    &only<read_group_list>,
    &only<read_group_name>,
    &only<read_group_guid>,
    &only<read_loot_rules>,
    &only<read_subgroup_change>,
    &only<read_subgroup_swap>,
    &only<read_assistant_change>,
    &only<read_party_assignment>,
    &only<read_raid_icon>,
    &only<read_ready_check>,
    &only<read_roll>,
    &only<read_auth_challenge>,
    [](Body b) { return again(b, read_auth_session, [](AuthSession const& s) { return write(s); }); },
    &only<read_auth_response>,
    &only<read_addon_block>,
    &only<read_addon_info>,
    [](Body b) { return again(b, read_char_enum, [](auto const& list) { return write_char_enum(list).value(); }); },
    [](Body b) { return again(b, read_char_create, [](CharCreate const& c) { return write(c); }); },
    &only<read_char_delete>,
    [](Body b) { return again(b, read_char_rename, [](CharRename const& r) { return write(r); }); },
    &only<read_char_renamed>,
    &only<read_char_result>,
    &only<read_account_data_times>,
    &only<read_account_data_slot_times>,
    [](Body b) { return again(b, read_account_data, [](auto const& d) { return write_account_data_sent(d).value(); }); },
    [](Body b) { return again(b, read_account_data_given, [](auto const& d) { return write_account_data(d).value(); }); },
    [](Body b) -> std::size_t {
        auto const data = read_account_data(b);
        return data && digest_of(*data) ? 1 : 0;
    },
    &only<read_request_account_data>,
    &only<read_tutorial_flag>,
    &only<read_player_login>,
    &only<read_login_verify_world>,
    [](Body b) { return again(b, read_set_action_button, write_set_action_button); },
    &only<read_set_action_bar_toggles>,
    &only<read_name_query>,
    &only<read_name_query_response>,
    [](Body b) { return again(b, read_faction_choice, write_faction_choice); },
    &only<read_set_watched_faction>,
    &only<read_set_title>,
    &only<read_showing>,
    &only<read_inspect>,
    &only<read_inspect_achievements>,
    &only<read_inspect_results>,
    &only<read_inspect_worn>,
    [](Body b) { return again(b, read_time_sync_response, write_time_sync_response); },
    &only<read_played_time>,
    &only<read_zone_update>,
    &only<read_set_selection>,
    &only<read_set_active_mover>,
    &only<read_realm_split>,
    &only<read_ping>,
    &only<read_pong>,
    [](Body b) -> std::size_t { return read_compressed_update(b, 1U << 16) ? 1 : 0; },
    [](Body b) {
        return again(b, read_client_movement, [](Moved const& m) { return write_movement(m.movement, m.guid); });
    },
    &only<read_moved>,
    [](Body b) { return again(b, read_time_skipped, write_time_skipped); },
    &only<read_time_skipped_told>,
    [](Body b) { return again(b, read_move_order, write_move_order); },
    &only<read_move_order_ack>,
    &only<read_pace_ack>,
    &only<read_learn_talent>,
    &only<read_learn_talents>,
    &only<read_remove_glyph>,
    &only<read_talent_wipe_confirm>,
    [](Body b) { return again(b, read_teleport, [](Teleport const& t) { return write_teleport(t.order, t.to); }); },
    &only<read_teleport_ack>,
    &only<read_values_update>,
    &only<read_update_blocks>,
    &only<read_create_active_player>,
    &only<read_create_unit_block>,
    &only<read_create_object_block>,
    [](Body b) { return again(b, read_creature_query, write_creature_query); },
    [](Body b) {
        return again(b, read_creature_query_response,
                     [](CreatureAnswer const& a) { return write_creature_query_response(a).value(); });
    },
    [](Body b) { return again(b, read_object_query, write_object_query); },
    [](Body b) {
        return again(b, read_object_query_response,
                     [](ObjectAnswer const& a) { return write_object_query_response(a).value(); });
    },
    &only<read_object_use>,
    [](Body b) { return again(b, read_page_query, write_page_query); },
    &only<read_page>,
    &only<read_item_query>,
    &only<read_item_name_query>,
    &only<read_swap_item>,
    &only<read_swap_inv_item>,
    &only<read_item_place>,
    &only<read_autoequip_item_slot>,
    &only<read_autostore_bag_item>,
    &only<read_split_item>,
    &only<read_destroy_item>,
    &only<read_set_ammo>,
    &only<read_trade_offer>,
    &only<read_set_trade_item>,
    &only<read_clear_trade_item>,
    &only<read_set_trade_gold>,
    &only<read_accept_trade>,
    &only<read_npc_guid>,
    [](Body b) { return again(b, read_gossip_menu, [](GossipMenu const& m) { return write_gossip_menu(m).value(); }); },
    [](Body b) { return again(b, read_gossip_choice, write_gossip_choice); },
    [](Body b) { return again(b, read_npc_text_query, write_npc_text_query); },
    &only<read_area_trigger>,
    &only<read_vendor_list>,
    [](Body b) -> std::size_t { return read_buy(b) || read_buy_in_slot(b) ? 1 : 0; },
    [](Body b) { return again(b, read_sell, write_sell); },
    [](Body b) -> std::size_t { return read_buyback(b) || read_repair(b) ? 1 : 0; },
    [](Body b) {
        return again(b, read_chat_request, [](ChatRequest const& c) { return write_chat_request(c).value(); });
    },
    [](Body b) -> std::size_t { return read_chat_line(Opcode::SMSG_MESSAGECHAT, b) ? 1 : 0; },
    [](Body b) -> std::size_t { return read_chat_line(Opcode::SMSG_GM_MESSAGECHAT, b) ? 1 : 0; },
    [](Body b) -> std::size_t { return read_chat_player_not_found(b) || read_chat_restricted(b) || read_chat_not_in_party(b) ? 1 : 0; },
    [](Body b) { return again(b, read_text_emote, write_text_emote_request); },
    &only<read_text_emote_line>,
    [](Body b) -> std::size_t { return read_emote(b) || read_emote_played(b) || read_stand_state(b) ? 1 : 0; },
    [](Body b) { return again(b, read_channel_join, write_channel_join); },
    [](Body b) { return again(b, read_channel_leave, write_channel_leave); },
    [](Body b) -> std::size_t { return read_channel_request(b, true) || read_channel_request(b, false) ? 1 : 0; },
    [](Body b) {
        return again(b, read_channel_notify, [](ChannelNotify const& n) { return write_channel_notify(n).value(); });
    },
    [](Body b) { return again(b, read_channel_list, write_channel_list); },
    [](Body b) -> std::size_t { return read_channel_member_count(b) || read_notification(b) ? 1 : 0; },
    [](Body b) { return again(b, read_who_request, write_who_request); },
    [](Body b) -> std::size_t { return read_who(b) || read_whois_request(b) || read_whois(b) ? 1 : 0; },
    [](Body b) -> std::size_t {
        return read_contact_list(b) || read_contact_list_request(b) || read_add_friend(b) || read_add_ignore(b) ||
                       read_contact_change(b, true) || read_contact_change(b, false) || read_friend_status(b)
                   ? 1
                   : 0;
    },
    [](Body b) -> std::size_t { return read_motd(b) || read_server_text(b) ? 1 : 0; },
    [](Body b) { return again(b, lfg::read_join, lfg::write_join); },
    [](Body b) { return again(b, lfg::read_join_answer, lfg::write_join_answer); },
    [](Body b) { return again(b, [](Body c) { return lfg::read_update(c, false); }, [](lfg::Update const& u) { return lfg::write_update(u, false); }); },
    [](Body b) { return again(b, [](Body c) { return lfg::read_update(c, true); }, [](lfg::Update const& u) { return lfg::write_update(u, true); }); },
    [](Body b) { return again(b, lfg::read_queue_times, lfg::write_queue_times); },
    [](Body b) -> std::size_t { // one without members is never written
        auto const read = lfg::read_role_check(b);
        return !read || read->members.empty() ? 0 : again(b, lfg::read_role_check, [](lfg::RoleCheck const& c) { return lfg::write_role_check(c).value(); });
    },
    [](Body b) { return again(b, lfg::read_proposal, lfg::write_proposal); },
    [](Body b) { return again(b, lfg::read_boot_vote, lfg::write_boot_vote); },
    [](Body b) { return again(b, lfg::read_player_info, lfg::write_player_info); },
    [](Body b) { return again(b, lfg::read_party_info, lfg::write_party_info); },
    [](Body b) -> std::size_t {
        return lfg::read_answer(b) || lfg::read_byte(b) || lfg::read_dungeon(b) || lfg::read_role_chosen(b) || !read_uninvite_reason(b).empty() ? 1 : 0;
    },
});

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if (size < 2)
        return 0;
    testing::ScopedVersion const version{testing::all_versions[data[0] % testing::all_versions.size()]};
    static_cast<void>(readers[data[1] % readers.size()](Body{data + 2, size - 2}));
    return 0;
}
