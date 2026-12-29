// SPDX-License-Identifier: MIT
// Who plays with the store service in its tests: the login service and maps, as their processes will be, over real links. Each
// lives on the thread of a Loop; what is asked of them from another one waits for its answer.
#pragma once

#include "../../db/tests/Own.h"
#include "vault/db/Saves.h"

#include <cm/link/Command.h>
#include <cm/link/Drain.h>
#include <cm/link/DurableOutbox.h>
#include <cm/link/Idempotent.h>
#include <cm/link/Reconnector.h>
#include <cm/link/Tls.h>
#include <cm/link/msg/RowOps.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/link/msg/StoreMap.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <format>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace cm::vault::test
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
using namespace std::chrono_literals;

inline link::KeyPair new_key()
{
    auto key = link::KeyPair::generate();
    if (!key)
        throw std::runtime_error{"no key"};
    return *key;
}

class Loop
{
public:
    Loop() : m_thread{[this] { io.run(); }} {}
    Loop(Loop const&) = delete;
    Loop& operator=(Loop const&) = delete;
    ~Loop()
    {
        m_work.reset();
        io.stop();
        m_thread.join();
    }

    // Runs it there, and waits for what it gives.
    template <class F>
    auto call(F f) -> std::invoke_result_t<F&>
    {
        std::packaged_task<std::invoke_result_t<F&>()> task{std::move(f)};
        auto result = task.get_future();
        boost::asio::post(io, [&task] { task(); });
        return result.get();
    }
    bool until(std::function<bool()> const& condition, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (!call(condition))
        {
            if (std::chrono::steady_clock::now() >= end)
                return false;
            std::this_thread::sleep_for(2ms);
        }
        return true;
    }

    boost::asio::io_context io{1};

private:
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type> m_work{io.get_executor()};
    std::thread m_thread;
};

struct Address
{
    std::uint16_t port = 0;
    link::Fingerprint store;
    link::Transport transport = link::Transport::automatic;
};

// A link to the store, opened again when it falls.
class Peer
{
public:
    Peer(Loop& given, link::KeyPair pair, link::PeerRole role, Address const& address,
        std::function<void(std::shared_ptr<link::Connection> const&)> connected, std::function<void()> lost = {})
        : loop(given), key(std::move(pair))
    {
        link::Reconnector::Options options;
        options.client.host = "127.0.0.1";
        options.client.port = address.port;
        options.client.server_key = address.store;
        options.client.name = "test";
        options.client.software = "test";
        options.client.server_role = link::PeerRole::store;
        options.client.role = role;
        options.client.transport = address.transport;
        options.first_delay = 10ms;
        options.max_delay = 100ms;
        reconnector = link::Reconnector::create(loop.io.get_executor(), link::make_tls_context(key).value(), std::move(options));
        reconnector->on_connected(std::move(connected));
        reconnector->on_disconnected([lost = std::move(lost)](link::Error const&) {
            if (lost)
                lost();
        });
        reconnector->on_revoked([this](link::Error const&) { revoked = true; });
    }
    ~Peer()
    {
        loop.call([this] {
            auto const connection = reconnector->connection();
            reconnector->stop();
            if (connection)
                connection->abort();
        });
        loop.call([] {}); // what was on its way has come
    }
    Peer(Peer const&) = delete;
    Peer& operator=(Peer const&) = delete;

    // Not from the loop's thread.
    template <class T>
    cm::expected<typename T::Reply, link::Error> ask(T const& wanted, std::chrono::milliseconds limit = 5s)
    {
        auto const promise = std::make_shared<std::promise<cm::expected<typename T::Reply, link::Error>>>();
        auto answer = promise->get_future();
        boost::asio::post(loop.io, [this, wanted, promise, limit] {
            auto const connection = reconnector->connection();
            if (!connection)
                return promise->set_value(cm::unexpected(link::Error{link::Errc::closed, "not connected", {}}));
            connection->request(wanted, [promise](auto reply) { promise->set_value(std::move(reply)); }, limit);
        });
        return answer.get();
    }
    template <class T>
    void tell(T const& message)
    {
        loop.call([&] {
            if (auto const connection = reconnector->connection())
                (void)connection->notify(message);
        });
    }
    bool connected(std::chrono::milliseconds limit = 20s)
    {
        return loop.until([this] { return reconnector->connection() != nullptr; }, limit);
    }

    Loop& loop;
    link::KeyPair key;
    std::shared_ptr<link::Reconnector> reconnector;
    bool revoked = false; // on the loop
};

// The login service: it knows the processes, and gives them the characters.
class Login
{
public:
    Login(Loop& loop, link::KeyPair key, Address const& address)
        : peer(loop, std::move(key), link::PeerRole::login, address,
              [this](std::shared_ptr<link::Connection> const& connection) {
                  (void)connection->notify(m_registry);
                  m_commands->bind(1, connection);
              },
              [this] { m_commands->detach(1); }),
          m_commands(link::CommandSender::create(loop.io.get_executor(), {.replay_after = 200ms}))
    {
        peer.reconnector->start();
    }
    ~Login() { m_commands->stop(); }

    // Every process of the game there is.
    void know(std::vector<msg::RegistryPeer> peers)
    {
        peer.loop.call([&] {
            m_registry.peers = std::move(peers);
            ++m_registry.version;
            if (auto const connection = peer.reconnector->connection())
                (void)connection->notify(m_registry);
        });
    }
    static msg::RegistryPeer process(std::uint64_t id, link::PeerRole role, std::uint8_t realm, link::KeyPair const& key)
    {
        return {id, role, realm, std::string{link::to_string(role)} + std::to_string(id), key.fingerprint().digest()};
    }

    msg::ReserveResult reserve(std::uint32_t character, std::uint32_t account, std::uint64_t session, std::uint8_t realm = 1)
    {
        auto const answer = peer.ask(msg::LeaseReserve{character, account, realm, 1, session});
        return answer ? answer->result : msg::ReserveResult::unavailable;
    }
    msg::Granted grant(std::uint32_t character, std::uint64_t session, std::uint64_t map, std::uint8_t realm = 1)
    {
        return peer.ask(msg::LeaseGrant{character, realm, 1, session, map}).value_or(msg::Granted{});
    }
    // As for a player who enters: again as long as the store says to. Its epoch.
    std::optional<Epoch> give(
        std::uint32_t character, std::uint32_t account, std::uint64_t map, std::uint8_t realm = 1, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        auto const session = ++m_session;
        for (; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(5ms))
        {
            auto const reserved = reserve(character, account, session, realm);
            if (reserved == msg::ReserveResult::busy || reserved == msg::ReserveResult::unavailable)
                continue;
            if (reserved != msg::ReserveResult::reserved)
                return std::nullopt;
            auto const granted = grant(character, session, map, realm);
            if (granted.result == msg::GrantResult::granted)
                return granted.epoch;
        }
        return std::nullopt;
    }
    msg::Holder holder(std::uint32_t character, std::uint8_t realm = 1)
    {
        return peer.ask(msg::HolderOf{character, realm}).value_or(msg::Holder{});
    }
    // Said until the store has written it.
    bool dead(std::uint64_t process, std::chrono::milliseconds limit = 20s)
    {
        auto const promise = std::make_shared<std::promise<bool>>();
        auto heard = promise->get_future();
        m_commands->send(1, msg::ProcessDead{0, process},
            [promise](std::optional<msg::CommandAck> const& ack) { promise->set_value(ack && ack->result == link::CommandResult::done); });
        return heard.wait_for(limit) == std::future_status::ready && heard.get();
    }

    Peer peer;

private:
    msg::PeerRegistry m_registry;
    std::shared_ptr<link::CommandSender> m_commands;
    std::uint64_t m_session = 1000;
};

// What a character has, in a word for each item: "7:0/23=25x1" is the item 7, in the slot 23 of its own, one of the entry 25.
inline std::string words_of(std::vector<gen::ItemRow> items)
{
    std::ranges::sort(items, {}, &gen::ItemRow::item_id);
    std::string out;
    for (auto const& one : items)
        out += std::format("{}{}:{}/{}={}x{}", out.empty() ? "" : ",", one.item_id, one.container, one.slot, one.entry, one.stack_count);
    return out.empty() ? "-" : out;
}

// Things that only go from one to another: there are always as many. The others are made and destroyed.
inline constexpr std::int32_t treasure = 1000;

// A map: its players play in memory, their characters are saved through its outbox. `money` and the treasures only go from one to
// another, `xp` goes up by one at each change: what is on the disk can be told from what was lost, or written twice.
class World
{
public:
    struct State
    {
        std::int64_t xp = 0;
        std::int64_t money = 0;
        std::string items = "-"; // words_of()
        bool operator==(State const&) const = default;
    };
    static State state_of(gen::CharacterRows const& rows)
    {
        return {rows.character_progress->xp, rows.character_progress->money, words_of(rows.item)};
    }
    struct Trade
    {
        Seq seq = 0;
        std::int64_t given = 0;
        std::optional<gen::ItemRow> item{}; // as it was with who gave it
    };
    struct Player
    {
        Epoch epoch = 0;
        gen::CharacterRows rows;
        gen::CharacterRows sent = rows;   // as its last write says
        gen::CharacterRows before = rows; // as the one before
        std::map<Seq, State> written; // not confirmed yet
        std::vector<Trade> trades;    // likewise
        std::optional<Seq> last;      // it leaves with this one
        bool acts = false;            // an answer is awaited: nothing of it changes meanwhile
        bool leaves = false;          // once it is there
        std::vector<msg::MailEntry> mailbox{}; // as it was shown last
        [[nodiscard]] State state() const { return state_of(rows); }
        [[nodiscard]] std::int16_t free_slot() const
        {
            std::int16_t slot = 23;
            while (std::ranges::contains(rows.item, slot, &gen::ItemRow::slot))
                ++slot;
            return slot;
        }
    };
    struct Events // on the loop
    {
        std::function<void(std::uint32_t character, Epoch epoch, Seq seq, State const&)> confirmed;
        std::function<void(std::uint32_t character, Epoch epoch)> left; // its last write is confirmed
        std::function<void(std::uint32_t character, Epoch epoch, Seq seq, State const&)> writes; // before anything of it is sent
    };

    World(Loop& loop, link::KeyPair key, Address const& address, Events given = {}, link::DurableOutboxOptions options = {})
        : outbox(link::DurableOutbox::create(loop.io.get_executor(), options)), events(std::move(given)),
          peer(loop, std::move(key), link::PeerRole::map, address,
              [this](std::shared_ptr<link::Connection> const& connection) { came(connection); }, [this] { outbox->detach(); })
    {
        outbox->on_full_state([this](link::Entity character, Epoch epoch, Seq from) { write_whole(character, epoch, from); });
        outbox->on_dropped([this](link::Entity character, Epoch, link::WriteRefusal why, std::string const& detail) {
            refused.emplace_back(character, why, detail);
            players.erase(character);
        });
        peer.reconnector->start();
    }

    // --- From another thread ---

    msg::LoadResult enter(std::uint32_t character, Epoch epoch, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (true)
        {
            auto loaded = peer.ask(msg::LoadCharacter{character, epoch});
            if (loaded)
            {
                if (loaded->result == msg::LoadResult::ok)
                    peer.loop.call([&] {
                        auto& player = players[character] = {.epoch = epoch, .rows = std::move(loaded->image.rows), .written = {}, .trades = {}, .last = {}};
                        if (!player.rows.character_sheet) // as a map does: with its first write
                            player.rows.character_sheet.emplace();
                    });
                return loaded->result;
            }
            if (std::chrono::steady_clock::now() >= end)
                throw std::runtime_error{"no character: " + loaded.error().message};
            std::this_thread::sleep_for(10ms);
        }
    }
    void play(std::uint32_t character)
    {
        peer.loop.call([&] { change(character); });
    }
    void leave(std::uint32_t character)
    {
        peer.loop.call([&] { last_write(character); });
    }
    bool settled(std::chrono::milliseconds limit = 20s)
    {
        return peer.loop.until([this] { return outbox->empty(); }, limit);
    }
    std::optional<State> state(std::uint32_t character)
    {
        return peer.loop.call([&]() -> std::optional<State> {
            auto const at = players.find(character);
            return at == players.end() ? std::nullopt : std::optional{at->second.state()};
        });
    }

    // --- On the loop ---

    std::optional<link::Expansion> grows{}; // all else that a map writes follows its experience then (Own.h)


    void change(std::uint32_t character)
    {
        auto const at = players.find(character);
        if (at == players.end() || at->second.last || at->second.acts)
            return;
        auto const xp = ++at->second.rows.character_progress->xp;
        if (grows)
            grow(at->second.rows, character, xp, *grows);
        write(character, at->second, false);
    }
    // Something of a character's things changes: one is found, moved to another place, thrown away. `any`: which.
    void rummage(std::uint32_t character, std::uint32_t any)
    {
        auto const at = players.find(character);
        if (at == players.end() || at->second.last || at->second.acts)
            return;
        auto& items = at->second.rows.item;
        if (items.empty() || (items.size() < 8 && any % 3 == 0))
        {
            if (numbers.empty())
                return ask_numbers();
            gen::ItemRow found;
            found.item_id = numbers.back();
            numbers.pop_back();
            found.slot = at->second.free_slot();
            found.entry = 25;
            found.stack_count = 1 + static_cast<std::int32_t>(any % 20);
            items.push_back(found);
        }
        else if (auto const chosen = items.begin() + static_cast<std::ptrdiff_t>(any % items.size()); any % 3 == 1 && chosen->entry != treasure)
            items.erase(chosen);
        else
            chosen->slot = at->second.free_slot();
        msg::rows::sort(at->second.rows);
        change(character);
    }
    // The numbers of the items it will make.
    void ask_numbers()
    {
        auto const connection = peer.reconnector->connection();
        if (!connection || asking)
            return;
        asking = true;
        connection->request(msg::IdReserve{number_key, msg::ReserveKind::item, 20}, [this](cm::expected<msg::IdRange, link::Error> const& given) {
            asking = false;
            if (!given)
                return; // asked again with the same key
            ++number_key;
            for (auto id = given->first; given->result == msg::IdResult::ok && id <= given->last; ++id)
                numbers.push_back(static_cast<std::int64_t>(id));
        });
    }
    // Money, and one of its treasures if it has one and `with_item`.
    void trade(std::uint32_t from, std::uint32_t to, std::int64_t amount, bool with_item = false)
    {
        auto const a = players.find(from);
        auto const b = players.find(to);
        if (a == players.end() || b == players.end() || a == b || a->second.last || b->second.last || a->second.acts || b->second.acts || a->second.state().money < amount)
            return;
        a->second.rows.character_progress->money -= amount;
        b->second.rows.character_progress->money += amount;
        auto& hers = a->second.rows;
        std::optional<gen::ItemRow> item;
        if (auto const one = std::ranges::find(hers.item, treasure, &gen::ItemRow::entry); with_item && one != hers.item.end())
        {
            item = *one;
            hers.item.erase(one);
            auto given = *item;
            given.slot = b->second.free_slot();
            b->second.rows.item.push_back(given);
            msg::rows::sort(b->second.rows);
        }
        auto const part = [&item](std::uint32_t character, Player& player, Seq seq) {
            msg::WriteEntry out{character, player.epoch, seq, {}};
            out.difference.changes = msg::rows::difference(player.sent, player.rows);
            if (item) // it is not destroyed: the other has it
                std::erase_if(out.difference.changes.item.deleted, [&](auto const& key) { return key.item_id == item->item_id; });
            player.sent = player.rows;
            return out;
        };
        auto const seqs = outbox->write_group<msg::CharacterWrites>({{from, a->second.epoch}, {to, b->second.epoch}},
            [&](std::span<Seq const> given) {
                note(from, a->second, given[0]);
                note(to, b->second, given[1]);
                return msg::CharacterWrites{{part(from, a->second, given[0]), part(to, b->second, given[1])}, {}};
            });
        if (!seqs)
            throw std::runtime_error{"a trade is not written: " + seqs.error().message};
        a->second.trades.push_back({seqs->at(0), amount, item});
        b->second.trades.push_back({seqs->at(1), -amount, item});
        a->second.written[seqs->at(0)] = a->second.state();
        b->second.written[seqs->at(1)] = b->second.state();
    }
    void last_write(std::uint32_t character)
    {
        auto const at = players.find(character);
        if (at == players.end() || at->second.last)
            return;
        if (at->second.acts)
        {
            at->second.leaves = true;
            return;
        }
        at->second.last = write(character, at->second, true);
        outbox->release(character);
    }

    // --- The mail ---

    // Asked of the store, which alone does it: the answer says what the character has then. `would_be`: if it is done.
    template <class T>
    void act(std::uint32_t character, T wanted, msg::EconomyParty T::*by, State const& would_be,
        std::function<void(cm::expected<msg::EconomyReply, link::Error> const&)> then = {})
    {
        auto& player = players.at(character);
        player.acts = true;
        wanted.key = m_keys.next();
        auto const epoch = player.epoch;
        auto const seq = std::make_shared<Seq>(0);
        auto const taken = outbox->request<T>({{character, epoch}},
            [&](std::span<Seq const> given) {
                *seq = given[0];
                note(character, player, given[0]);
                if (events.writes)
                    events.writes(character, epoch, given[0], would_be);
                wanted.*by = {character, epoch, given[0]};
                return wanted;
            },
            [this, character, epoch, seq, then = std::move(then)](cm::expected<msg::EconomyReply, link::Error> const& reply) {
                acted(character, epoch, *seq, reply);
                if (then)
                    then(reply);
            });
        if (!taken)
            throw std::runtime_error{"an action does not leave: " + taken.error().message};
    }
    [[nodiscard]] bool can_act(std::uint32_t character) const
    {
        auto const at = players.find(character);
        return at != players.end() && !at->second.last && !at->second.acts;
    }
    // A letter with money, and one of its things if `item` is one.
    void post(std::uint32_t character, std::string to, std::uint32_t money, std::int64_t item = 0, std::uint32_t cod = 0,
        std::uint32_t expire_in = 30 * 86'400, std::uint32_t deliver_in = 0)
    {
        if (!can_act(character))
            return;
        auto after = players.at(character).rows;
        msg::MailSend wanted{.sender = {}, .recipient = std::move(to), .subject = "Hello", .body = "A letter.", .money = money, .cod = cod, .items = {}, .item_limit = 12,
            .mailbox_limit = 100, .deliver_in = deliver_in, .expire_in = expire_in};
        if (auto const at = std::ranges::find(after.item, item, &gen::ItemRow::item_id); at != after.item.end())
        {
            wanted.items.push_back({static_cast<std::uint64_t>(at->item_id),
                {msg::OwnerKind::character, character, static_cast<std::uint64_t>(at->container), static_cast<std::uint16_t>(at->slot)},
                static_cast<std::uint32_t>(at->stack_count)});
            after.item.erase(at);
        }
        after.character_progress->money -= money;
        act(character, std::move(wanted), &msg::MailSend::sender, state_of(after));
    }
    void open_mailbox(std::uint32_t character)
    {
        auto const connection = peer.reconnector->connection();
        if (!connection || !players.contains(character))
            return;
        auto const epoch = players.at(character).epoch;
        connection->request(msg::MailList{character, epoch, 50}, [this, character, epoch](cm::expected<msg::MailListReply, link::Error> const& reply) {
            auto const at = players.find(character);
            if (reply && at != players.end() && at->second.epoch == epoch)
                at->second.mailbox = reply->mails;
        });
    }
    // One thing of a letter, as it was shown; `cod`: the price that its player agrees to.
    void take_item(std::uint32_t character, msg::MailEntry const& letter, gen::ItemRow const& item)
    {
        auto after = players.at(character).rows;
        auto const slot = players.at(character).free_slot();
        msg::MailTakeItem wanted{.receiver = {}, .mail = letter.mail,
            .item = {static_cast<std::uint64_t>(item.item_id), {msg::OwnerKind::mail, letter.mail, 0, static_cast<std::uint16_t>(item.slot)},
                static_cast<std::uint32_t>(item.stack_count)},
            .to = {msg::OwnerKind::character, character, 0, static_cast<std::uint16_t>(slot)}, .cod = letter.cod, .expire_in = 30 * 86'400};
        after.item.push_back(item);
        after.item.back().slot = slot;
        after.character_progress->money -= letter.cod;
        act(character, wanted, &msg::MailTakeItem::receiver, state_of(after));
    }
    // Something at random with one of the letters it was shown, which may be another's by now.
    void use_mailbox(std::uint32_t character, std::uint32_t any)
    {
        if (!can_act(character))
            return;
        auto const& box = players.at(character).mailbox;
        if (box.empty() || any % 4 == 0)
            return open_mailbox(character);
        auto const letter = box[any / 16 % box.size()];
        auto after = players.at(character).rows;
        if (any % 16 == 1)
            return act(character, msg::MailReturn{.receiver = {}, .mail = letter.mail, .expire_in = 30 * 86'400}, &msg::MailReturn::receiver, state_of(after));
        if (any % 16 == 2)
            return act(character, msg::MailRead{.receiver = {}, .mail = letter.mail}, &msg::MailRead::receiver, state_of(after));
        if (!letter.items.item.empty())
            return take_item(character, letter, letter.items.item.front());
        if (letter.money == 0)
            return act(character, msg::MailDelete{.receiver = {}, .mail = letter.mail}, &msg::MailDelete::receiver, state_of(after));
        after.character_progress->money += letter.money;
        act(character, msg::MailTakeMoney{.receiver = {}, .mail = letter.mail, .money = letter.money}, &msg::MailTakeMoney::receiver, state_of(after));
    }

    // --- The auction house ---

    // One of its things for sale; `kept`: the deposit, and the cut, in thousandths.
    void sell(std::uint32_t character, gen::ItemRow const& item, std::uint32_t start, std::uint32_t buyout, std::uint32_t duration,
        std::uint32_t deposit = 0, std::uint16_t cut = 0)
    {
        if (!can_act(character))
            return;
        auto after = players.at(character).rows;
        std::erase_if(after.item, [&](auto const& row) { return row.item_id == item.item_id; });
        after.character_progress->money -= deposit;
        act(character,
            msg::AuctionPost{.key = 0, .seller = {}, .item = {static_cast<std::uint64_t>(item.item_id), {msg::OwnerKind::character, character,
                static_cast<std::uint64_t>(item.container), static_cast<std::uint16_t>(item.slot)}, static_cast<std::uint32_t>(item.stack_count)},
                .start_bid = start, .buyout = buyout, .duration = duration, .deposit = deposit, .cut_permille = cut, .mail_expire_in = 30 * 86'400},
            &msg::AuctionPost::seller, state_of(after));
    }
    // An offer for one it was shown, or its price.
    void offer(std::uint32_t character, msg::AuctionView const& lot, std::uint32_t amount)
    {
        if (!can_act(character))
            return;
        auto after = players.at(character).rows;
        after.character_progress->money -= std::int64_t{amount} - (lot.bidder == character ? lot.bid : 0);
        if (lot.buyout != 0 && amount >= lot.buyout)
            act(character, msg::AuctionBuyout{.key = 0, .buyer = {}, .auction = lot.auction, .version = lot.version, .price = amount}, &msg::AuctionBuyout::buyer, state_of(after));
        else
            act(character, msg::AuctionBid{.key = 0, .bidder = {}, .auction = lot.auction, .version = lot.version, .amount = amount}, &msg::AuctionBid::bidder, state_of(after));
    }
    void take_back(std::uint32_t character, msg::AuctionView const& lot)
    {
        if (!can_act(character))
            return;
        auto after = players.at(character).rows;
        after.character_progress->money -= std::int64_t{lot.bid} * lot.cut_permille / 1000;
        act(character, msg::AuctionCancel{.key = 0, .seller = {}, .auction = lot.auction, .version = lot.version}, &msg::AuctionCancel::seller, state_of(after));
    }
    // What one of its players sells: the others of this map may buy it.
    void look_at_auctions(std::uint32_t character)
    {
        auto const connection = peer.reconnector->connection();
        if (!connection || !players.contains(character))
            return;
        connection->request(msg::AuctionListOwner{character, players.at(character).epoch}, [this](cm::expected<msg::AuctionListReply, link::Error> const& reply) {
            if (reply && !reply->auctions.empty())
                auctions = reply->auctions;
        });
    }
    // Something at random with one of those it was shown, which may be over by now. Nothing is kept by the house: the money goes round.
    void use_auctions(std::uint32_t character, std::uint32_t any)
    {
        if (!can_act(character))
            return;
        auto const& things = players.at(character).rows.item;
        if (any % 8 == 0 && !things.empty())
            return sell(character, things[any / 8 % things.size()], 1 + any / 64 % 5, any % 3 == 0 ? 0 : 5 + any / 512 % 20, 1 + any / 4096 % 2);
        if (auctions.empty() || any % 8 < 3)
            return look_at_auctions(character);
        auto const lot = auctions[any / 8 % auctions.size()];
        if (lot.seller == character)
            return any % 8 == 3 ? take_back(character, lot) : look_at_auctions(character);
        offer(character, lot, lot.buyout != 0 && any % 2 == 0 ? lot.buyout : std::max(lot.start_bid, lot.bid + 1));
    }

    std::shared_ptr<link::DurableOutbox> outbox;
    std::map<std::uint32_t, Player> players;
    std::vector<msg::AuctionView> auctions; // shown last
    std::vector<std::tuple<std::uint32_t, link::WriteRefusal, std::string>> refused;
    std::vector<msg::ReturnCharacter> asked_back;
    std::vector<msg::Notice> notices; // heard
    std::size_t too_early = 0;        // about a character that it does not have
    std::map<msg::EconomyResult, std::size_t> answers;
    std::vector<std::int64_t> numbers; // for the items it will make
    std::uint64_t number_key = 1;
    bool asking = false;
    bool obeys = true; // gives back what it is asked for
    std::uint64_t era = 0;
    std::size_t eras = 0;  // it was told of another one
    std::size_t dropped = 0; // for one
    std::size_t whole_states = 0;
    std::size_t caught_up = 0; // writes that were on the disk, and that it only learnt when it came back
    Events events;
    Peer peer;

private:
    link::IdempotencyKeys m_keys;

    void acted(std::uint32_t character, Epoch epoch, Seq seq, cm::expected<msg::EconomyReply, link::Error> const& reply)
    {
        auto const at = players.find(character);
        if (reply)
            ++answers[reply->result];
        if (at == players.end() || at->second.epoch != epoch)
            return;
        auto& player = at->second;
        player.acts = false;
        if (!reply || link::msg::outbox_verdict(*reply).kind != link::OutboxVerdict::Kind::took)
            return; // the whole of it is asked, or it is dropped
        for (auto const& change : reply->changes)
        {
            player.rows.character_progress->money = change.money;
            for (auto const id : change.items_removed)
                std::erase_if(player.rows.item, [id](auto const& row) { return row.item_id == static_cast<std::int64_t>(id); });
            player.rows.item.insert(player.rows.item.end(), change.items_added.item.begin(), change.items_added.item.end());
        }
        msg::rows::sort(player.rows);
        player.sent = player.rows;
        if (events.confirmed)
            events.confirmed(character, epoch, seq, player.state());
        if (player.leaves)
            last_write(character);
    }
    void note(std::uint32_t character, Player const& player, Seq seq) const
    {
        if (events.writes)
            events.writes(character, player.epoch, seq, player.state());
    }
    Seq write(std::uint32_t character, Player& player, bool leaves, bool whole = false)
    {
        std::function<void(msg::CharacterWrite&)> fold;
        if (!leaves && !whole)
            fold = [this, character, &player](msg::CharacterWrite& unsent) {
                note(character, player, unsent.seq);
                unsent.difference.changes = msg::rows::difference(player.before, player.rows);
                player.sent = player.rows;
            };
        auto const seq = outbox->write<msg::CharacterWrite>(
            character, player.epoch,
            [&](Seq given) {
                note(character, player, given);
                msg::CharacterWrite out{character, player.epoch, given, {}};
                out.difference.full_state = whole;
                out.difference.release = leaves;
                out.difference.logout = leaves;
                if (whole)
                    out.difference.state = player.rows;
                else
                    out.difference.changes = msg::rows::difference(player.sent, player.rows);
                player.before = std::exchange(player.sent, player.rows);
                return out;
            },
            std::move(fold));
        if (!seq)
            throw std::runtime_error{"a character is not written: " + seq.error().message};
        player.written[*seq] = player.state();
        return *seq;
    }
    // The store asks for the whole of it. What it wrote from `from` on never happened, its trades neither; those before stand.
    void write_whole(std::uint32_t character, Epoch epoch, Seq from)
    {
        auto const at = players.find(character);
        if (at == players.end() || at->second.epoch != epoch)
            return;
        ++whole_states;
        auto& player = at->second;
        for (auto const& trade : player.trades | std::views::reverse)
        {
            if (trade.seq < from)
                break;
            player.rows.character_progress->money += trade.given;
            if (trade.item && trade.given >= 0) // it gave it
            {
                player.rows.item.push_back(*trade.item);
                player.rows.item.back().slot = static_cast<std::int16_t>(300 + trade.item->item_id % 1000); // its place may be taken
            }
            else if (trade.item)
                std::erase_if(player.rows.item, [&](auto const& row) { return row.item_id == trade.item->item_id; });
        }
        msg::rows::sort(player.rows);
        std::erase_if(player.trades, [from](Trade const& one) { return one.seq >= from; });
        player.written.erase(player.written.lower_bound(from), player.written.end());
        bool const leaves = player.last || player.leaves;
        auto const seq = write(character, player, leaves, true);
        if (leaves)
        {
            player.last = seq;
            outbox->release(character);
        }
    }
    // What it wrote up to there is on the disk.
    void confirm(std::uint32_t character, Player& player, Seq seq)
    {
        auto const after = player.written.upper_bound(seq);
        if (after != player.written.begin() && events.confirmed)
            events.confirmed(character, player.epoch, std::prev(after)->first, std::prev(after)->second);
        player.written.erase(player.written.begin(), after);
        std::erase_if(player.trades, [seq](Trade const& one) { return one.seq <= seq; });
    }
    void heard(msg::DurableAck const& ack)
    {
        for (auto const& entry : ack.entries)
            if (auto const at = players.find(entry.character); at != players.end() && at->second.epoch == entry.epoch)
            {
                confirm(entry.character, at->second, entry.seq);
                if (at->second.last && *at->second.last <= entry.seq)
                {
                    players.erase(at);
                    if (events.left)
                        events.left(entry.character, entry.epoch);
                }
            }
        outbox->acknowledge(ack);
    }
    void drop(std::uint32_t character)
    {
        outbox->drop(character);
        dropped += players.erase(character);
    }

    void came(std::shared_ptr<link::Connection> const& connection)
    {
        outbox->bind(connection);
        connection->on<msg::DurableAck>([this](msg::DurableAck const& ack) {
            heard(ack);
        });
        connection->on<msg::ReturnCharacter>([this, from = std::weak_ptr{connection}](msg::ReturnCharacter const& wanted) {
            asked_back.push_back(wanted);
            auto const at = players.find(wanted.character);
            auto result = link::CommandResult::done;
            if (at == players.end())
                result = link::CommandResult::not_loaded;
            else if (at->second.epoch != wanted.epoch)
                result = link::CommandResult::stale;
            else if (obeys)
                last_write(wanted.character);
            if (auto const to = from.lock())
                (void)to->notify(msg::CommandAck{.command_id = wanted.command_id, .result = result, .code = 0, .value = 0, .detail = {}});
        });
        connection->on<msg::Notice>([this, from = std::weak_ptr{connection}](msg::Notice const& notice) {
            auto const at = players.find(notice.character);
            auto const result = at == players.end() ? link::CommandResult::not_loaded
                : at->second.epoch != notice.epoch  ? link::CommandResult::stale
                                                    : link::CommandResult::done;
            if (result == link::CommandResult::done)
                notices.push_back(notice);
            else
                ++too_early;
            if (auto const to = from.lock())
                (void)to->notify(msg::CommandAck{.command_id = notice.command_id, .result = result, .code = 0, .value = 0, .detail = {}});
        });
        link::answer_drains(connection, {link::drain_source(outbox)}, 30s);
        hello(connection);
    }
    void hello(std::shared_ptr<link::Connection> const& connection)
    {
        msg::StoreHello out;
        std::set<std::uint32_t> declared;
        for (auto const& lease : outbox->leases())
        {
            out.leases.push_back({lease.entity, lease.epoch, lease.last_sent, lease.last_acked});
            declared.insert(lease.entity);
        }
        for (auto const& [character, player] : players) // those that wrote nothing yet
            if (!declared.contains(character))
                out.leases.push_back({character, player.epoch, 0, 0});
        connection->request(out, [this, from = std::weak_ptr{connection}](cm::expected<msg::StoreWelcome, link::Error> const& welcome) {
            auto const to = from.lock();
            if (!to)
                return;
            if (!welcome) // not now
            {
                auto const wait = std::make_shared<boost::asio::steady_timer>(peer.loop.io, 20ms);
                return wait->async_wait([this, wait, from](boost::system::error_code const& error) {
                    if (auto const again = from.lock(); !error && again)
                        hello(again);
                });
            }
            if (era != 0 && era != welcome->era)
                ++eras;
            era = welcome->era;
            msg::DurableAck before;
            for (auto const& lease : welcome->leases)
                if (auto const at = players.find(lease.character); lease.verdict == msg::LeaseVerdict::keep && at != players.end())
                    before.entries.push_back({lease.character, at->second.epoch, lease.last_applied});
            auto const waiting = outbox->stats().entries;
            heard(before);
            caught_up += waiting - outbox->stats().entries;
            for (auto const& lease : welcome->leases)
                if (lease.verdict != msg::LeaseVerdict::keep)
                    drop(lease.character);
            outbox->resume();
        });
    }
};

} // namespace cm::vault::test
