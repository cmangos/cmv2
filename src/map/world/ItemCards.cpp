// SPDX-License-Identifier: MIT
// What the clients ask of the items they do not know: the card of each, or its name alone. Always answered: a client asks once, and 1.12.1's
// never again before it is started anew. The same one asked over and over is answered within a measure: the question is short, the answer long.
#include "map/world/Items.h"
#include "map/world/Shared.h"

#include "game/client/packets/Items.h"

#include <algorithm>
#include <chrono>
#include <unordered_set>

namespace cm::map::world
{

using client::Opcode;

namespace
{

constexpr double again_at_once = 100;
constexpr double again_per_second = 20;

struct ItemQuestions
{
    std::unordered_set<std::uint32_t> answered;
    double left = again_at_once;
    Clock::time_point since;
};

bool may_answer(MapCopy& m, entt::entity who, std::uint32_t entry)
{
    constexpr std::size_t remembered = 100'000; // more than there are
    auto& its = m.registry().get_or_emplace<ItemQuestions>(who);
    if (its.answered.size() < remembered && its.answered.insert(entry).second)
        return true;
    its.left = std::min(again_at_once, its.left + (std::chrono::duration<double>(m.now() - its.since).count() * again_per_second));
    its.since = m.now();
    if (its.left < 1)
        return false;
    its.left -= 1;
    return true;
}

template <bool name_alone>
void on_question(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const entry = name_alone ? client::read_item_name_query(packet.body) : client::read_item_query(packet.body);
    if (!entry || *entry == 0 || !may_answer(m, who, *entry))
        return;
    auto const& cards = m.shared().tables->item_cards(m.shared().version);
    auto const card = cards ? cards->find(*entry) : std::nullopt;
    auto const answer = name_alone ? Opcode::SMSG_ITEM_NAME_QUERY_RESPONSE : Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE;
    if (!card)
        m.send(who, answer, client::write_no_item(*entry));
    else
        m.send(who, answer, name_alone ? client::write_item_name(*entry, card->name, card->numbers.inventory_type) : client::write_item_card(*card));
}

} // namespace

void item_cards(Subjects& to)
{
    to.packet(Opcode::CMSG_ITEM_QUERY_SINGLE, &on_question<false>);
    to.packet(Opcode::CMSG_ITEM_NAME_QUERY, &on_question<true>);
    to.carries<ItemQuestions>();
}

} // namespace cm::map::world
