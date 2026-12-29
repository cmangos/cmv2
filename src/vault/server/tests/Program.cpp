// SPDX-License-Identifier: MIT
// The processes that KillTests.cpp kills: the store service, and maps that play by themselves.
//
//   store <dir> <port>    its database is what <dir>/place says; its keys are there too
//   map <dir> <id>        its key is <dir>/map-<id>.key. It takes the characters that <dir>/map-<id>.orders names ("take <character>
//                         <epoch>"), plays them at random, and writes in <dir>/map-<id>.journal all that it knows, before it acts on it
// Each ends when <dir>/stop-store, or <dir>/stop-maps, is there; or after two minutes.
#include "Play.h"

#include "vault/server/VaultService.h"

#include <cm/log/Log.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/steady_timer.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace fs = std::filesystem;

namespace
{

std::string text_of(fs::path const& file)
{
    std::ifstream in{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}

link::KeyPair key_of(fs::path const& file)
{
    return link::KeyPair::from_pem(text_of(file)).value();
}

std::uint16_t port_of(std::string const& text)
{
    return static_cast<std::uint16_t>(std::stoi(text));
}

// Until it is told to end.
void wait_for(fs::path const& stop, std::function<void()> const& each)
{
    auto const end = std::chrono::steady_clock::now() + 120s;
    while (!fs::exists(stop) && std::chrono::steady_clock::now() < end)
    {
        each();
        std::this_thread::sleep_for(2ms);
    }
}

int run_store(fs::path const& dir, std::uint16_t port)
{
    cm::log::Log log;
    log.add_file({.path = dir / "store.log", .level = cm::log::Level::info});
    VaultServiceOptions options;
    options.data_dir = dir;
    options.database = supervise::parse_place(text_of(dir / "place"), dir).value();
    options.log = &log;
    options.writer.batch_window = std::chrono::milliseconds{1 + port % 4};
    options.old_mail_every = 100ms;
    options.writer.passive_checkpoint_pages = 64; // often, so that some are cut too
    options.writer.truncate_checkpoint_pages = 128;
    options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = key_of(dir / "store.key"),
        .login = link::Fingerprint::parse(text_of(dir / "login.print")).value(), .relay = {}};
    if (fs::exists(dir / "social.print"))
        options.door->social = link::Fingerprint::parse(text_of(dir / "social.print")).value();
    auto const service = VaultService::open(std::move(options));
    if (!service)
    {
        log.error("{}", service.error());
        std::cerr << service.error() << '\n';
        return 2;
    }
    std::thread waiter{[&] {
        wait_for(dir / "stop-store", [] {});
        (*service)->stop(10s);
    }};
    (*service)->run();
    waiter.join();
    return 0;
}

int run_map(fs::path const& dir, std::string const& id)
{
    // Written at once: it is killed without a word.
    std::ofstream journal{dir / ("map-" + id + ".journal"), std::ios::binary};
    auto const note = [&](char what, std::uint32_t character, Epoch epoch, Seq seq, World::State const& state) {
        std::ostringstream line;
        line << what << ' ' << character << ' ' << epoch << ' ' << seq << ' ' << state.xp << ' ' << state.money << ' ' << state.items << '\n';
        journal << line.str() << std::flush;
    };
    Loop loop;
    World::Events events;
    events.confirmed = [&](std::uint32_t character, Epoch epoch, Seq seq, World::State const& state) {
        note('C', character, epoch, seq, state);
    };
    events.writes = [&](std::uint32_t character, Epoch epoch, Seq seq, World::State const& state) { note('W', character, epoch, seq, state); };
    World world{loop, key_of(dir / ("map-" + id + ".key")),
        {port_of(text_of(dir / "port")), key_of(dir / "store.key").fingerprint(), link::Transport::automatic}, std::move(events),
        {.window = 16, .resend_after = 500ms}};

    world.grows = link::Expansion::classic;

    std::mt19937 random{static_cast<unsigned>(std::stoul(id))};
    boost::asio::steady_timer turn{loop.io};
    bool over = false; // on the loop
    std::function<void()> const play = [&] {
        if (over) // a turn that was due already when the timer was cancelled
            return;
        for (int i = 0; i < 4 && !world.players.empty(); ++i)
        {
            auto const any = [&] { return std::next(world.players.begin(), static_cast<std::ptrdiff_t>(random() % world.players.size()))->first; };
            auto const what = random() % 100;
            auto const with = any();
            if (what < 8)
            {
                // To one of the names that the administrator gives, which somebody has or not; a price, or money; too old at once.
                auto const& things = world.players.at(with).rows.item;
                auto const item = things.empty() || random() % 3 == 0 ? 0 : things[random() % things.size()].item_id;
                bool const cod = item != 0 && random() % 3 == 0;
                auto const money = static_cast<std::uint32_t>(random() % 40);
                world.post(with, {'n', 'e', static_cast<char>('a' + random() % 12)}, cod ? 0 : money, item, cod ? money : 0, random() % 3 == 0 ? 1 : 86'400);
            }
            else if (what < 30)
                world.use_mailbox(with, static_cast<std::uint32_t>(random()));
            else if (what < 42)
                world.use_auctions(with, static_cast<std::uint32_t>(random()));
            else if (what < 48)
                world.change(any());
            else if (what < 60)
                world.rummage(any(), static_cast<std::uint32_t>(random()));
            else if (what < 98)
                world.trade(any(), any(), 1 + static_cast<std::int64_t>(random() % 50), random() % 2 == 0);
            else if (world.players.size() > 2) // on a slow disk they come one by one: alone, none would ever trade
                world.last_write(any());
        }
        turn.expires_after(1ms);
        turn.async_wait([&](boost::system::error_code const& error) {
            if (!error)
                play();
        });
    };
    boost::asio::post(loop.io, play);

    std::size_t read = 0;
    wait_for(dir / "stop-maps", [&] {
        auto const orders = text_of(dir / ("map-" + id + ".orders"));
        for (auto end = orders.find('\n', read); end != std::string::npos; end = orders.find('\n', read))
        {
            std::istringstream line{orders.substr(read, end - read)};
            read = end + 1;
            std::string verb;
            std::uint32_t character = 0;
            Epoch epoch = 0;
            line >> verb >> character >> epoch;
            (void)world.enter(character, epoch); // or it was given to another since
        }
    });
    loop.call([&] {
        over = true;
        turn.cancel();
        std::vector<std::uint32_t> all;
        for (auto const& [character, player] : world.players)
            all.push_back(character);
        for (auto const character : all)
            world.last_write(character);
    });
    if (world.settled(10s))
        return 0;
    loop.call([&] {
        auto const stats = world.outbox->stats();
        std::cerr << "map " << id << " did not finish: " << stats.entries << " writes wait, " << stats.in_flight << " of them sent, "
                  << stats.resent << " sent again; connected " << (world.peer.reconnector->connection() != nullptr) << '\n';
        for (auto const& [character, player] : world.players)
            std::cerr << "  " << character << ": " << world.outbox->pending(character) << " wait, an action " << player.acts << ", its last write "
                      << player.last.value_or(0) << '\n';
    });
    return 3;
}

} // namespace

int main(int count, char** arguments)
{
    if (count == 4 && std::string{arguments[1]} == "store")
        return run_store(arguments[2], port_of(arguments[3]));
    if (count == 4 && std::string{arguments[1]} == "map")
        return run_map(arguments[2], arguments[3]);
    std::fputs("store <dir> <port> | map <dir> <id>\n", stderr);
    return 1;
}
