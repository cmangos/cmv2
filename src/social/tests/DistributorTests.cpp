// SPDX-License-Identifier: MIT
// What goes to the relays: one copy each, in its order, a little at a time, the least important dropped first.
#include <boost/test/unit_test.hpp>

#include "CoreSupport.h"

#include "social/core/Distributor.h"

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;

namespace
{

msg::ChatEvent chat(std::string text)
{
    return msg::ChatEvent{{}, msg::ChatEventType::channel, 0, msg::Speaker{4211, "Maria", false, false, false},
                          std::move(text), {}};
}

msg::AddonEvent addon(std::string const& text)
{
    return msg::AddonEvent{{}, msg::ChatType::guild, msg::Speaker{4211, "Maria", false, false, false}, raw(text)};
}

msg::SystemEvent notice()
{
    return msg::SystemEvent{{}, msg::SystemKind::player_not_found, "Bob", 0};
}

std::string text_of(Event const& event)
{
    if (auto const* c = std::get_if<msg::ChatEvent>(&event))
        return c->text;
    if (auto const* a = std::get_if<msg::AddonEvent>(&event))
        return {a->text.begin(), a->text.end()};
    return "notice";
}

} // namespace

BOOST_AUTO_TEST_SUITE(distribution)

// A message to 1 000 recipients on 3 relays is 3 sends.
BOOST_AUTO_TEST_CASE(one_copy_per_relay)
{
    Distributor distributor;
    std::array<std::shared_ptr<RecordingPort>, 3> ports{std::make_shared<RecordingPort>(),
                                                        std::make_shared<RecordingPort>(),
                                                        std::make_shared<RecordingPort>()};
    for (std::size_t r = 0; r < ports.size(); ++r)
        distributor.attach(3001 + r, ports[r]);
    std::vector<Route> recipients;
    for (std::uint64_t i = 0; i < 1000; ++i)
        recipients.push_back({3001 + i % 3, 100 + i, static_cast<Guid>(5000 + i)});
    recipients.push_back({3999, 1, 1}); // a relay that is not there
    distributor.deliver(Level::channel, chat("hello"), recipients);
    std::size_t sessions = 0;
    for (auto const& port : ports)
    {
        BOOST_REQUIRE(port->sent.size() == 1u);
        auto const& event = std::get<msg::ChatEvent>(port->sent[0]);
        BOOST_TEST(event.text == "hello");
        sessions += event.to.size();
        for (auto const& one : event.to) // each session with its own character
            BOOST_TEST(one.character == one.session + 4900);
    }
    BOOST_TEST(sessions == 1000u);
    BOOST_TEST(distributor.unroutable() == 1u);
    auto const counters = distributor.counters();
    BOOST_TEST(counters.at(3001).messages == 1u);
    BOOST_TEST(counters.at(3001).recipients == 334u);
}

BOOST_AUTO_TEST_CASE(priorities_and_order_once_the_link_has_room)
{
    Distributor distributor{DistributorLimits{1024, 1 << 20}};
    auto port = std::make_shared<RecordingPort>();
    distributor.attach(3001, port);
    port->queued_bytes = 4096; // the link is full: everything waits here
    Route const to{3001, 7, 1};
    distributor.deliver(Level::addon, addon("a1"), to);
    distributor.deliver(Level::channel, chat("c1"), to);
    distributor.deliver(Level::addon, addon("a2"), to);
    distributor.deliver(Level::whisper, chat("w1"), to);
    distributor.deliver(Level::system, notice(), to);
    distributor.deliver(Level::channel, chat("c2"), to);
    BOOST_TEST(port->sent.empty());
    BOOST_TEST(distributor.backlog());
    port->queued_bytes = 0;
    BOOST_TEST(!distributor.pump());
    std::vector<std::string> order;
    for (auto const& event : port->sent)
        order.push_back(text_of(event));
    BOOST_TEST((order == std::vector<std::string>{"notice", "w1", "c1", "c2", "a1", "a2"}));
}

BOOST_AUTO_TEST_CASE(a_window_at_a_time)
{
    auto sized = chat("c0");
    sized.to = {{7, 1}};
    // A window of one message: one at a time is handed to the link.
    Distributor distributor{DistributorLimits{link::encoded_size(sized) + link::frame_header_size, 1 << 20}};
    auto port = std::make_shared<RecordingPort>();
    // The port only drains when the test says so.
    struct Filling final : RelayPort
    {
        std::shared_ptr<RecordingPort> inner;
        std::size_t bytes = 0;
        std::size_t queued(link::Priority) const override { return bytes; }
        bool send(Event const& event) override
        {
            bytes += 200;
            return inner->send(event);
        }
    };
    auto filling = std::make_shared<Filling>();
    filling->inner = port;
    distributor.attach(3001, filling);
    for (int i = 0; i < 5; ++i)
        distributor.deliver(Level::channel, chat("c" + std::to_string(i)), Route{3001, 7, 1});
    BOOST_TEST(port->sent.size() == 1u);
    BOOST_TEST(distributor.counters().at(3001).waiting[static_cast<std::size_t>(Level::channel)] == 4u);
    filling->bytes = 0;
    distributor.pump();
    BOOST_TEST(port->sent.size() == 2u);
}

BOOST_AUTO_TEST_CASE(a_full_queue_drops_addons_first)
{
    auto sized = addon("x");
    sized.to = {{7, 1}};
    auto const one = link::encoded_size(sized) + link::frame_header_size;
    Distributor distributor{DistributorLimits{1024, one * 4}};
    auto port = std::make_shared<RecordingPort>();
    port->queued_bytes = 1 << 20; // the link never has room
    distributor.attach(3001, port);
    Route const to{3001, 7, 1};
    for (int i = 0; i < 4; ++i)
        distributor.deliver(Level::addon, addon("x"), to);
    // A fifth addon finds only addons: it is dropped itself.
    distributor.deliver(Level::addon, addon("x"), to);
    auto counters = distributor.counters().at(3001);
    BOOST_TEST(counters.dropped[static_cast<std::size_t>(Level::addon)] == 1u);
    BOOST_TEST(counters.waiting[static_cast<std::size_t>(Level::addon)] == 4u);
    // A whisper (higher) makes room by dropping the oldest addons.
    distributor.deliver(Level::whisper, chat("w"), to);
    counters = distributor.counters().at(3001);
    BOOST_TEST(counters.waiting[static_cast<std::size_t>(Level::whisper)] == 1u);
    BOOST_TEST(counters.dropped[static_cast<std::size_t>(Level::addon)] >= 2u);
    BOOST_TEST(counters.waiting_bytes <= one * 4);
    // Detached: what waited is lost, counted.
    auto const waiting = counters.waiting[1] + counters.waiting[4];
    distributor.detach(3001);
    BOOST_TEST(distributor.lost() == waiting);
    BOOST_TEST(!distributor.backlog());
}

BOOST_AUTO_TEST_CASE(a_refused_send_is_counted)
{
    Distributor distributor;
    auto port = std::make_shared<RecordingPort>();
    port->refuse = true;
    distributor.attach(3001, port);
    distributor.deliver(Level::whisper, chat("w"), Route{3001, 7, 1});
    BOOST_TEST(distributor.counters().at(3001).failed == 1u);
    BOOST_TEST(!distributor.backlog());
}

BOOST_AUTO_TEST_SUITE_END()
