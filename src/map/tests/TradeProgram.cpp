// SPDX-License-Identifier: MIT
// A map that TradeKillTests.cpp kills: a real Keeper and a real World, whose players trade all the time.
//
//   <dir> <id> <expansion>   the store is on <dir>/port, with the key <dir>/store.key; its own key is said in <dir>/map-<id>.print. It takes
//                            the characters that <dir>/map-<id>.orders names ("take <character> <epoch>"), and writes in
//                            <dir>/map-<id>.journal each exchange before it is sent (W), then once it is told to be kept (K)
// It ends when <dir>/stop-maps is there, or after two minutes.
#include "map/Keeper.h"
#include "map/World.h"
#include "map/tests/TradeWords.h"
#include "map/world/Items.h"
#include "map/world/Shared.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Trade.h"

#include <boost/asio/io_context.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <set>
#include <sstream>
#include <utility>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::Opcode;
namespace fs = std::filesystem;
namespace msg = link::msg;

namespace
{

std::string text_of(fs::path const& file)
{
    std::ifstream in{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}

class Program
{
public:
    Program(fs::path dir, std::string id, link::Expansion version)
        : m_dir(std::move(dir)), m_id(std::move(id)), m_version(version), m_scope{version}, m_random{static_cast<unsigned>(std::stoul(m_id))},
          m_journal{m_dir / ("map-" + m_id + ".journal"), std::ios::binary}
    {
        m_log.add_file({.path = m_dir / ("map-" + m_id + ".log"), .level = cm::log::Level::info});
        m_tables->set_item_cards(m_version, gamedata::ItemCards::parse(test::trade_cards).value());
        m_world = std::make_unique<World>(m_version, m_tables, m_log,
            World::Handlers{.send = [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) { hear(to, opcode, body); },
                .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {},
                .together = [this](Guid a, Guid b, std::function<bool()> const& change) { return together(a, b, change); }});
        KeeperOptions options;
        options.port = static_cast<std::uint16_t>(std::stoi(text_of(m_dir / "port")));
        options.centre_key = link::KeyPair::from_pem(text_of(m_dir / "store.key")).value().fingerprint();
        options.every = 40ms;
        options.again = 20ms;
        m_keeper = Keeper::open(m_io, m_log, "Realm", options,
            {.state = [this](Guid guid) { return m_world->state(guid, Clock::now()); }, .wanted = [this](Guid guid, msg::WorldLeftReason why) { out(guid, why); },
                .left = [this](Guid guid, msg::WorldLeftReason) { gone(guid); }, .on_ready = [] {}})
                       .value();
        std::ofstream{m_dir / "print.new", std::ios::binary} << m_keeper->key().to_string();
        fs::rename(m_dir / "print.new", m_dir / ("map-" + m_id + ".print")); // whole, or not there
    }

    void run()
    {
        auto const end = Clock::now() + 120s;
        while (!fs::exists(m_dir / "stop-maps") && Clock::now() < end)
        {
            take_orders();
            for (auto const& [guid, epoch] : std::exchange(m_again, {}))
                load(guid, epoch);
            m_world->turn(Clock::now());
            m_keeper->turn(Clock::now());
            for (int i = 0; i < 3 && m_here.size() > 1; ++i)
            {
                auto const a = anyone();
                auto const b = anyone();
                if (a != b)
                    trade(a, b);
                auto const what = m_random() % 60;
                if (what < 2) // with what it was just given, on its way to the disk still
                    out(what == 0 ? a : b, msg::WorldLeftReason::logout);
            }
            (void)m_io.run_for(2ms);
        }
        for (auto const guid : std::set{m_here})
            out(guid, msg::WorldLeftReason::logout);
        for (auto const until = Clock::now() + 20s; m_keeper->waiting() != 0 && Clock::now() < until;)
            (void)m_io.run_for(5ms);
        m_keeper->stop();
        (void)m_io.run_for(200ms);
    }

private:
    Guid anyone() { return *std::next(m_here.begin(), static_cast<std::ptrdiff_t>(m_random() % m_here.size())); }

    void take_orders()
    {
        std::ifstream in{m_dir / ("map-" + m_id + ".orders"), std::ios::binary};
        if (!in || !in.seekg(m_read))
            return;
        std::string const text{std::istreambuf_iterator<char>{in}, {}};
        auto const whole = text.rfind('\n') + 1; // 0: none
        m_read += static_cast<std::streamoff>(whole);
        std::istringstream lines{text.substr(0, whole)};
        for (std::string take; lines >> take;)
        {
            Guid guid = 0;
            std::uint64_t epoch = 0;
            lines >> guid >> epoch;
            load(guid, epoch);
        }
    }
    void load(Guid guid, std::uint64_t epoch)
    {
        m_keeper->load(guid, epoch, [this, guid, epoch](cm::expected<Character, msg::WorldEnterResult> const& loaded) {
            if (!loaded)
            {
                if (loaded.error() == msg::WorldEnterResult::unavailable) // the store is away
                    m_again.emplace_back(guid, epoch);
                return;
            }
            m_epochs[guid] = epoch;
            m_here.insert(guid);
            if (!m_world->enter(100 + guid, *loaded, {.security = 2}, Clock::now()))
                std::abort();
        });
    }
    void out(Guid guid, msg::WorldLeftReason why)
    {
        m_keeper->leave(guid, why);
        gone(guid);
    }
    void gone(Guid guid)
    {
        m_world->remove(guid);
        m_here.erase(guid);
    }

    void hear(std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body)
    {
        if (opcode != Opcode::SMSG_TRADE_STATUS_EXTENDED)
            return;
        if (auto const offer = client::read_trade_offer(body); offer && offer->others)
            for (auto const session : to)
                m_versions[static_cast<Guid>(session - 100)] = offer->version;
    }
    void say(Guid who, Opcode opcode, Bytes const& body = {}) { m_world->packet(who, client::wire(opcode).value(), body, Clock::now()); }
    static Bytes word(std::uint32_t n)
    {
        return {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8U), static_cast<std::uint8_t>(n >> 16U), static_cast<std::uint8_t>(n >> 24U)};
    }
    // As their two clients do, from the request to the accords.
    void trade(Guid a, Guid b)
    {
        m_versions[a] = m_versions[b] = 1;
        say(a, Opcode::CMSG_INITIATE_TRADE, client::write_npc_guid(b));
        say(b, Opcode::CMSG_BEGIN_TRADE);
        for (auto const who : {a, b})
        {
            auto const now = m_world->state(who, Clock::now());
            if (!now)
                return;
            std::uint8_t place = 0;
            for (auto const& row : now->rows.item)
                if (place < 6 && m_random() % 3 == 0)
                    say(who, Opcode::CMSG_SET_TRADE_ITEM, {place++, 255, static_cast<std::uint8_t>(row.slot)});
            say(who, Opcode::CMSG_SET_TRADE_GOLD, word(static_cast<std::uint32_t>(m_random() % static_cast<unsigned>(now->progress.money + 1))));
        }
        for (auto const who : {a, b})
            say(who, Opcode::CMSG_ACCEPT_TRADE, word(m_versions[who]));
        say(a, Opcode::CMSG_CANCEL_TRADE); // if it was not done
    }

    [[nodiscard]] test::Word word_of(Guid guid)
    {
        auto const now = m_world->state(guid, Clock::now()).value();
        return {guid, m_epochs.at(guid), now.progress.xp, now.progress.money, test::words_of(now.rows)};
    }
    // The experience of the two goes up by one with each: what is on the disk says how many it has.
    bool together(Guid a, Guid b, std::function<bool()> const& change)
    {
        auto const done = std::make_shared<std::string>();
        return m_keeper->together(a, b,
            [&] {
                if (!change())
                    return false;
                for (auto const guid : {a, b})
                {
                    auto& m = *world::shared_of(*m_world).players.at(guid);
                    ++m.registry().get<Character>(m.find(guid)).progress.xp;
                }
                *done = std::format("{} {}\n", word_of(a).text(), word_of(b).text());
                m_journal << "W " << *done << std::flush;
                return true;
            },
            [this, a, b, done] {
                m_journal << "K " << *done << std::flush;
                m_world->kept(a, b);
            });
    }

    fs::path m_dir;
    std::string m_id;
    link::Expansion m_version;
    client::VersionOf m_scope;
    std::mt19937 m_random;
    std::ofstream m_journal;
    cm::log::Log m_log;
    std::shared_ptr<Tables> m_tables = std::make_shared<Tables>();
    boost::asio::io_context m_io{1};
    std::unique_ptr<World> m_world;
    std::shared_ptr<Keeper> m_keeper;
    std::streamoff m_read = 0;
    std::map<Guid, std::uint64_t> m_epochs;
    std::map<Guid, std::uint32_t> m_versions;
    std::vector<std::pair<Guid, std::uint64_t>> m_again;
    std::set<Guid> m_here;
};

} // namespace

int main(int argc, char** argv)
{
    if (argc != 4)
        return 2;
    try
    {
        Program program{argv[1], argv[2], static_cast<link::Expansion>(std::stoi(argv[3]))};
        program.run();
        return 0;
    }
    catch (std::exception const& error)
    {
        std::cerr << error.what() << '\n';
        return 3;
    }
}
