// SPDX-License-Identifier: MIT
// Talking to a creature:
//
//   CMSG_GOSSIP_HELLO           u64 npc; and so CMSG_LIST_INVENTORY, CMSG_TRAINER_LIST, CMSG_BANKER_ACTIVATE,
//                               CMSG_BINDER_ACTIVATE
//   SMSG_GOSSIP_MESSAGE         u64 npc, u32 menu (since 2.4.3), u32 text, u32 options, each: u32 number, u8 icon, u8
//                               asks a code, since 2.4.3 u32 money, the text, since 2.4.3 the question asked first;
//                               u32 quests (none here yet)
//   SMSG_GOSSIP_COMPLETE        nothing: the window closes
//   CMSG_GOSSIP_SELECT_OPTION   u64 npc, u32 menu (since 2.4.3), u32 number, the code when the option asks one
//   SMSG_GOSSIP_POI             u32 flags, f32 x, y, u32 icon, u32 importance, the name
//   CMSG_NPC_TEXT_QUERY         u32 text, u64 npc
//   SMSG_NPC_TEXT_UPDATE        u32 text, 8 × (f32 probability, the text a man says, a woman's, u32 language, 3 × (u32
//                               delay, u32 emote)): the client draws one, puts its player's name and the like in it, and
//                               keeps them on its disk
//   SMSG_BINDER_CONFIRM         u64 npc
//   SMSG_PLAYERBOUND            u64 npc, u32 area
//   SMSG_TRAINER_BUY_SUCCEEDED  u64 npc, u32 spell (no client reads it: the spell learned is the answer)
//   SMSG_LIST_INVENTORY         u64 npc, u8 0, u8 0: nothing to sell (an empty window opens)
//   SMSG_TRAINER_LIST           u64 npc, u32 kind, u32 0, the greeting: nothing to teach
//   SMSG_SPELL_START, SMSG_SPELL_GO   of a spell a unit casts at once on another, and nothing else yet
//   CMSG_AREATRIGGER            u32 the volume (AreaTrigger.dbc) the client says it entered
//
// For who sends them:
//   - The window opens only for a creature the client knows, once it has its text: CMSG_NPC_TEXT_QUERY is always answered.
//   - 32 quests at most; in 3.3.5a each has two fields more before its title.
//   - SMSG_TRAINER_LIST: only while its menu is open, or when it was asked; the menu is not closed first.
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

// The most options the client's window holds: 15, 32 in 3.3.5a. Past them, the rest of the packet is misread.
[[nodiscard]] std::size_t max_gossip_options() noexcept;
// The longest texts it takes, without their end.
inline constexpr std::size_t max_gossip_option_text = 2047;
[[nodiscard]] std::size_t max_npc_text() noexcept; // 1023; 3.3.5a: 2999
inline constexpr std::size_t max_poi_name = 63;

[[nodiscard]] cm::expected<std::uint64_t, std::string> read_npc_guid(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_npc_guid(std::uint64_t npc); // SMSG_BINDER_CONFIRM, a test's client

struct GossipOption
{
    std::uint32_t number = 0; // the server's own: with gaps
    std::uint8_t icon = 0;
    bool coded = false;
    std::uint32_t money = 0;
    std::string text;
    std::string question;

    friend bool operator==(GossipOption const&, GossipOption const&) = default;
};
struct GossipMenu
{
    std::uint64_t npc = 0;
    std::uint32_t menu = 0;
    std::uint32_t text = 0;
    std::vector<GossipOption> options;

    friend bool operator==(GossipMenu const&, GossipMenu const&) = default;
};
// Fails for a text with a zero in it, or more than max_gossip_options().
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_gossip_menu(GossipMenu const& menu);
[[nodiscard]] cm::expected<GossipMenu, std::string> read_gossip_menu(std::span<const std::uint8_t> body); // the tests

struct GossipChoice
{
    std::uint64_t npc = 0;
    std::uint32_t menu = 0; // 0 in 1.12.1, which does not say it
    std::uint32_t option = 0;
    std::string code;
};
[[nodiscard]] cm::expected<GossipChoice, std::string> read_gossip_choice(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_gossip_choice(GossipChoice const& choice); // a test's client

struct PointOfInterest
{
    std::uint32_t flags = 0;
    float x = 0;
    float y = 0;
    std::uint32_t icon = 0;
    std::uint32_t importance = 0;
    std::string_view name;
};
[[nodiscard]] std::vector<std::uint8_t> write_gossip_poi(PointOfInterest const& poi);

struct NpcTextQuery
{
    std::uint32_t text = 0;
    std::uint64_t npc = 0;
};
[[nodiscard]] cm::expected<NpcTextQuery, std::string> read_npc_text_query(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_npc_text_query(NpcTextQuery const& query); // a test's client

struct TextEmote
{
    std::uint32_t delay_ms = 0;
    std::uint32_t emote = 0;
};
struct NpcTextVariant
{
    float probability = 0;
    std::string_view male;
    std::string_view female;
    std::uint32_t language = 0;
    std::array<TextEmote, 3> emotes{};
};
[[nodiscard]] std::vector<std::uint8_t> write_npc_text(std::uint32_t text, std::array<NpcTextVariant, 8> const& variants);

[[nodiscard]] std::vector<std::uint8_t> write_player_bound(std::uint64_t npc, std::uint32_t area);
[[nodiscard]] std::vector<std::uint8_t> write_trainer_bought(std::uint64_t npc, std::uint32_t spell);
[[nodiscard]] std::vector<std::uint8_t> write_nothing_to_sell(std::uint64_t npc);
[[nodiscard]] std::vector<std::uint8_t> write_nothing_to_teach(std::uint64_t npc, std::uint32_t kind,
                                                               std::string_view greeting);

struct InstantCast
{
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    std::uint64_t target = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_spell_start(InstantCast const& cast);
[[nodiscard]] std::vector<std::uint8_t> write_spell_go(InstantCast const& cast, std::uint32_t now_ms);

[[nodiscard]] cm::expected<std::uint32_t, std::string> read_area_trigger(std::span<const std::uint8_t> body);

} // namespace cm::client
