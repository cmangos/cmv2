// SPDX-License-Identifier: MIT
// Who leads a player: a human, or an AI, with its client that watches or without any.
#include "map/tests/DuelPlay.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/Speeds.h"
#include "map/world/Controllers.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Fighting.h"
#include "map/world/Moves.h"
#include "map/world/Sight.h"
#include "map/world/Travel.h"

#include <memory>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using namespace cm::map::world;

namespace
{

using Texts = std::vector<std::string>;
auto const in_order = boost::test_tools::per_element();
constexpr Guid bot = 9;

// As a bot does: one of three states, changed by what happens; and a reaction that is always there.
class Three : public AIController
{
public:
    explicit Three(Texts& to) : m_to(to) {}
    void on_possess(Actor const& actor) override
    {
        m_to.push_back("possess");
        turn_to(!actor.is_alive() ? "Dead" : actor.is_in_combat() ? "Combat" : "NonCombat");
    }
    void on_unpossess(Actor const& /*actor*/) override { m_to.push_back("unpossess"); }
    void on_combat_start(Actor const& actor, EntityRef /*with*/) override
    {
        if (actor.is_alive())
            turn_to("Combat");
    }
    void on_combat_end(Actor const& actor) override
    {
        if (actor.is_alive())
            turn_to("NonCombat");
    }
    void on_death(Actor const& /*actor*/) override { turn_to("Dead"); }
    void on_alive(Actor const& /*actor*/) override { turn_to("NonCombat"); }
    void tick(Actor const& /*actor*/) override { ++reactions; }

    int reactions = 0;

private:
    void turn_to(std::string const& to)
    {
        if (std::exchange(m_state, to) != to)
            m_to.push_back(to);
    }
    Texts& m_to;
    std::string m_state;
};

struct Leading : Two
{
    explicit Leading(Expansion given = Expansion::wotlk) : Two(given) {}
    std::shared_ptr<Three> possess(Guid who)
    {
        auto by = std::make_shared<Three>(said);
        world::possess(map(who), entity(who), by);
        return by;
    }
    void unpossess(Guid who) { world::unpossess(map(who), entity(who)); }
    // Without a client.
    void enter_bot(float x = home_x + 5)
    {
        BOOST_REQUIRE(world->enter(no_session, character(bot, warrior, {id::duel}, 10, x), {.account = 49, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
    }
    Texts take() { return std::exchange(said, {}); }
    // What its client was told last of its control: 1, 0; -1, nothing.
    [[nodiscard]] int control(Guid who) const
    {
        auto const all = heard(who, Opcode::SMSG_CLIENT_CONTROL_UPDATE);
        return all.empty() ? -1 : all.back().back();
    }
    [[nodiscard]] float x(Guid who) { return map(who).place(entity(who)).x; }
    Texts said;
};

} // namespace

BOOST_AUTO_TEST_SUITE(controllers)

BOOST_DATA_TEST_CASE(a_human_leads_until_an_ai_does, each_version, version)
{
    Leading play{version};
    BOOST_TEST(controller_of(play.map(1), play.entity(1))->is_player_controller());
    play.move(1, home_x + 1);
    BOOST_TEST(play.x(1) == home_x + 1);

    auto const by = play.possess(1);
    BOOST_TEST(play.control(1) == 0);
    BOOST_TEST(controller_of(play.map(1), play.entity(1)) == by.get());
    BOOST_TEST((motion_now(play.map(1), play.entity(1)).flags & client::move_flag::in_motion) == 0U); // it ran: it does no more
    play.move(1, home_x + 9); // its client is not heard
    play.cast(1, id::duel, 2);
    play.turn(3);
    BOOST_TEST(play.x(1) == home_x + 1);
    BOOST_TEST(play.flag(1) == 0U);
    BOOST_TEST(by->reactions == 3);

    play.told.clear();
    play.type(1, "Hello"); // but what it says is
    BOOST_TEST(play.heard(2, Opcode::SMSG_MESSAGECHAT).size() == 1U);

    play.unpossess(1);
    BOOST_TEST(play.control(1) == 1);
    play.move(1, home_x + 2);
    BOOST_TEST(play.x(1) == home_x + 2);
    play.turn();
    BOOST_TEST(by->reactions == 3);
    BOOST_TEST(play.take() == (Texts{"possess", "NonCombat", "unpossess"}), in_order);
}

// Who watches sees what things are called, whoever leads.
BOOST_DATA_TEST_CASE(what_its_client_only_asks_is_answered, each_version, version)
{
    Leading play{version};
    auto const by = play.possess(1);
    play.told.clear();
    auto const answered = [&](Opcode asked, Bytes const& body, Opcode answer) {
        play.say(1, asked, body);
        BOOST_TEST(play.heard(1, answer).size() == 1U, client::to_string(asked) << " is not answered once");
    };
    Bytes const item{25, 0, 0, 0};
    Bytes const item_and_guid{25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    answered(Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = 21680, .guid = 5}), Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE);
    answered(Opcode::CMSG_ITEM_QUERY_SINGLE, version == Expansion::classic ? item_and_guid : item, Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE);
    answered(Opcode::CMSG_PLAYED_TIME, version == Expansion::wotlk ? Bytes{1} : Bytes{}, Opcode::SMSG_PLAYED_TIME);
    answered(Opcode::CMSG_QUERY_TIME, {}, Opcode::SMSG_QUERY_TIME_RESPONSE);
    answered(Opcode::MSG_CORPSE_QUERY, {}, Opcode::MSG_CORPSE_QUERY);

    for (auto const asks : {Opcode::CMSG_CREATURE_QUERY, Opcode::CMSG_ITEM_NAME_QUERY, Opcode::CMSG_ITEM_TEXT_QUERY, Opcode::CMSG_NAME_QUERY})
        BOOST_TEST(by->accepts_client_packet(asks), client::to_string(asks));
    // These do something, even those that seem to ask.
    for (auto const does : {Opcode::CMSG_TAXIQUERYAVAILABLENODES, Opcode::CMSG_GET_MAIL_LIST, Opcode::CMSG_REPOP_REQUEST, Opcode::CMSG_CAST_SPELL})
        BOOST_TEST(!by->accepts_client_packet(does), client::to_string(does));
}

BOOST_DATA_TEST_CASE(what_happens_changes_its_state, each_version, version)
{
    Leading play{version};
    play.fight();
    auto const by = play.possess(1);
    BOOST_TEST(play.take() == (Texts{"possess", "NonCombat"}), in_order);
    fight(play.map(1), play.entity(1), play.entity(2));
    play.turn();
    BOOST_TEST(play.take() == Texts{"Combat"}, in_order);
    play.wait(8s);
    BOOST_TEST(play.take() == Texts{"NonCombat"}, in_order);
    die(play.map(1), play.entity(1));
    play.turn();
    BOOST_TEST(play.take() == Texts{"Dead"}, in_order);
    auto const before = by->reactions;
    play.turn(5);
    BOOST_TEST(by->reactions == before + 5); // dead too
    play.type(2, ".revive Playerb");
    play.turn();
    BOOST_TEST(play.take() == Texts{"NonCombat"}, in_order);
}

BOOST_AUTO_TEST_CASE(who_is_dead_when_it_begins_is_seen_dead)
{
    Leading play;
    die(play.map(1), play.entity(1));
    play.turn();
    play.possess(1);
    BOOST_TEST(play.take() == (Texts{"possess", "Dead"}), in_order);
}

BOOST_DATA_TEST_CASE(without_a_client_it_is_a_player_as_another, each_version, version)
{
    Leading play{version};
    play.enter_bot();
    play.possess(bot);
    play.turn();
    BOOST_TEST(std::ranges::none_of(play.told, [](auto const& one) { return one.session == no_session; })); // nothing goes nowhere
    BOOST_TEST(contains(play.map(1).registry().get<Sight>(play.entity(1)).seen, bot));
    BOOST_TEST(contains(play.map(bot).registry().get<Sight>(play.entity(bot)).seen, 1)); // it sees too
    BOOST_TEST(play.world->facts(bot)->name == "Playerj");

    play.told.clear();
    Actor const actor{play.map(bot), play.entity(bot)};
    BOOST_TEST(!actor.has_client());
    auto const line = client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = 7, .target = {}, .text = "Hello"}).value();
    BOOST_TEST(actor.act(Opcode::CMSG_MESSAGECHAT, line));
    BOOST_TEST(play.heard(1, Opcode::SMSG_MESSAGECHAT).size() == 1U);
    BOOST_TEST(!actor.act(Opcode::SMSG_MESSAGECHAT)); // no client says that
}

BOOST_AUTO_TEST_CASE(the_last_human_goes_and_the_world_of_the_bot_stays)
{
    Leading play;
    play.enter_bot();
    auto const by = play.possess(bot);
    for (Guid const one : {1, 2, 3})
        play.world->remove(one);
    play.turn(10);
    BOOST_TEST(play.world->size() == 1U);
    BOOST_TEST(by->reactions == 10);
    BOOST_TEST(play.world->state(bot, play.now).has_value());
    play.take();
    play.world->remove(bot);
    BOOST_TEST(play.take() == Texts{"unpossess"}, in_order);
    BOOST_TEST(play.world->size() == 0U);
}

BOOST_AUTO_TEST_CASE(a_fear_that_ends_does_not_give_it_back_to_its_client)
{
    Leading play;
    play.possess(1);
    drive(play.map(1), play.entity(1), Drive::flees, 2);
    play.turn(3);
    drive(play.map(1), play.entity(1), Drive::none, 0);
    BOOST_TEST(play.control(1) == 0);
    // Left to its player while it is afraid: once that is over.
    drive(play.map(1), play.entity(1), Drive::flees, 2);
    play.unpossess(1);
    BOOST_TEST(play.control(1) == 0);
    drive(play.map(1), play.entity(1), Drive::none, 0);
    BOOST_TEST(play.control(1) == 1);
}

BOOST_DATA_TEST_CASE(it_goes_along_to_another_map, each_version, version)
{
    Leading play{version};
    play.enter_bot();
    for (Guid const one : {Guid{1}, bot})
    {
        auto const by = play.possess(one);
        play.take();
        BOOST_REQUIRE((send_to(play.map(one), play.entity(one), {.map = 1, .place = {1, 2, 3, 0}}) == Sent::yes));
        play.turn();
        BOOST_TEST(is_on_the_road(play.map(one), play.entity(one)));
        play.told.clear();
        if (one == bot) // it says itself that it is ready
            BOOST_TEST((Actor{play.map(one), play.entity(one)}.act(Opcode::MSG_MOVE_WORLDPORT_ACK)));
        else
            play.say(one, Opcode::MSG_MOVE_WORLDPORT_ACK);
        BOOST_TEST(play.map(one).key().map == 1U);
        BOOST_TEST(controller_of(play.map(one), play.entity(one)) == by.get());
        if (one != bot)
            BOOST_TEST(play.control(one) == 0); // its client had it again
        auto const before = by->reactions;
        play.turn();
        BOOST_TEST(by->reactions == before + 1);
        die(play.map(one), play.entity(one));
        play.turn();
        BOOST_TEST(play.take() == Texts{"Dead"}, in_order); // it hears of what happens there
    }
}

BOOST_AUTO_TEST_CASE(it_may_be_replaced_from_within)
{
    struct Once : AIController
    {
        void tick(Actor const& actor) override
        {
            world::unpossess(actor.map(), actor.entity());
            ticks += 1; // still there
        }
        int ticks = 0;
    };
    Leading play;
    std::weak_ptr<Once> gone;
    {
        auto by = std::make_shared<Once>();
        gone = by;
        world::possess(play.map(1), play.entity(1), std::move(by));
    }
    play.turn();
    BOOST_TEST(gone.expired());
    BOOST_TEST(controller_of(play.map(1), play.entity(1))->is_player_controller());
    BOOST_TEST(play.control(1) == 1);
}

BOOST_AUTO_TEST_SUITE_END()
