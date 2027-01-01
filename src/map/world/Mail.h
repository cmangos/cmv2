// SPDX-License-Identifier: MIT
// The letters of the players. They are at the store, and so is all that happens to them: somebody else is always concerned, who may be anywhere or
// nowhere. Here is what a client may ask, and what becomes of what its player carries.
//
//   a request      of a client, one after the other, each answered. What can be refused here is, without a word to the store
//   an action      (Handlers::post) the store does all of it or nothing: the money and the items leave the letter for the player, or the player for
//                  the letter, in one time. Until it answers, the player gains nothing and loses nothing by any other way: is_at_the_post(), that the
//                  one door of Items.h asks. Then the same is done here (mail_done)
//   he goes        before the answer: what the store did is in his last write (Keeper.h). The store falls: he is out, and comes back with what it has
//   the letters    as they were last shown to him: the store looks again at each action whether they are still so
//   what waits     asked at the store when his client asks; a letter that comes or is on its way is told by the store (mail_noticed), and the clients
//                  count the seconds themselves
//
// A mailbox: an object of the world, near him. There is none yet but the one that a game master puts down (Mailboxes.cpp).
#pragma once

#include "game/client/packets/Mail.h"
#include "map/Post.h"
#include "map/world/Items.h"
#include "map/world/MapCopy.h"
#include "map/world/Objects.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cm::map::world
{

struct Shared;

struct MailRequest
{
    enum class Kind : std::uint8_t
    {
        list,
        send,
        take_money,
        take_item,
        mark_read,
        give_back,
        erase,
        copy_text,
    };
    Kind kind = Kind::list;
    client::MailAsked asked{};
    client::MailWritten written{};
    bool bad = false; // it cannot be read: refused
};

// What a player asked of the mail. Of the realm (Shared::posts): it goes with him from map to map, and ends when he leaves the world.
struct PostOffice
{
    std::deque<MailRequest> waiting{};
    std::optional<MailRequest> doing{}; // at the store
    bool holds = false;                 // it changes what he has: nothing else may
    Deal deal{};                        // what it does to him, once it is done there
    std::vector<std::uint64_t> leaving{}; // items: theirs at the store
    std::uint64_t listing = 0;          // the number of the question
    std::vector<link::msg::MailEntry> letters{}; // as they were shown
    std::map<std::uint64_t, client::TextAsked> texts{}; // asked, by the number of the question
    std::uint64_t last_question = 0;
};

[[nodiscard]] PostOffice& post_of(MapCopy& m, entt::entity who);
// Something of his is in the hands of the store: what he has must stay as it is.
[[nodiscard]] bool is_at_the_post(MapCopy const& m, entt::entity who);
[[nodiscard]] bool leaves_by_mail(MapCopy const& m, entt::entity who, std::uint64_t item); // its number at the store

// --- From the store: World::posted(), answered(), noticed() ---

// False: what it did could not be done here.
[[nodiscard]] bool mail_done(MapCopy& m, entt::entity who, link::msg::EconomyReply const* reply);
void mail_answered(MapCopy& m, entt::entity who, std::uint64_t number, PostAnswer const& answer);
void mail_noticed(MapCopy const& m, entt::entity who, link::msg::Notice const& notice);

// --- What is shown: MailShown.cpp ---

[[nodiscard]] std::vector<std::uint8_t> shown_list(MapCopy& m, link::msg::MailListReply const& box);
[[nodiscard]] std::vector<std::uint8_t> shown_next(link::msg::MailSummary const& waiting);
// How a client names an item of a letter.
[[nodiscard]] std::uint32_t number_of_mailed(link::msg::gen::ItemRow const& item);
[[nodiscard]] bool may_read_text(MapCopy& m, entt::entity who, client::TextAsked const& asked, std::uint64_t& text);

// --- Mailboxes.cpp ---

[[nodiscard]] ObjectKind mailbox_kind(MapCopy const& m);
// This mailbox is there, near enough, and he may use one now.
[[nodiscard]] bool at_mailbox(MapCopy const& m, entt::entity who, std::uint64_t mailbox);

} // namespace cm::map::world
