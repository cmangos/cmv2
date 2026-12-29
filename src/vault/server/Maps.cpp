// SPDX-License-Identifier: MIT
#include "vault/server/Maps.h"

#include <cm/link/Drain.h>
#include <cm/link/Limits.h>
#include <cm/link/Text.h>

#include <boost/asio/post.hpp>

#include <format>
#include <utility>

namespace cm::vault
{

namespace asio = boost::asio;
namespace msg = link::msg;

namespace
{

constexpr std::chrono::milliseconds ask_again{1000};

std::string_view reason_of(msg::RefusalReason reason)
{
    switch (reason)
    {
    case msg::RefusalReason::conversion: return "it cannot be converted";
    case msg::RefusalReason::content: return "it has what the map does not know";
    case msg::RefusalReason::inconsistent: break;
    }
    return "it breaks a rule of the game";
}

} // namespace

Maps::Maps(asio::io_context& io, cm::log::Log& log, Bases& bases, Holders& holders, std::uint64_t era, std::function<std::int64_t()> unix_now,
    std::chrono::milliseconds old_mail_every)
    : m_io(io), m_log(log), m_bases(bases), m_holders(holders), m_goods(log, bases, holders, std::move(unix_now), old_mail_every,
          [this](ProcessId process, msg::Notice const& notice, std::function<void(bool)> done) { tell(process, notice, std::move(done)); }),
      m_era(era),
      m_acks(
          [this](std::uint64_t process, msg::DurableAck const& ack) {
              // One that does not leave: the map sends its writes again, and is told again.
              if (auto const link = m_links.find(process); link != m_links.end())
                  (void)link->second->notify(ack);
          },
          [this, still = std::weak_ptr{m_alive}](cm::move_only_function<void()> flush) {
              asio::post(m_io, [still, flush = std::move(flush)]() mutable {
                  if (!still.expired())
                      flush();
              });
          }),
      m_commands(link::CommandSender::create(io.get_executor()))
{
}

Maps::~Maps()
{
    stop();
}

void Maps::stop()
{
    m_goods.stop();
    m_commands->stop();
}

std::optional<MapOf> Maps::map_of(ProcessId process, std::int64_t realm) const
{
    auto const expansion = m_bases.expansion(realm);
    return expansion ? std::optional{MapOf{process, realm, *expansion}} : std::nullopt;
}

void Maps::accept(std::shared_ptr<link::Connection> const& connection, link::RegisteredProcess const& process)
{
    auto const id = process.id;
    std::int64_t const realm = process.realm;
    if (auto const before = m_links.find(id); before != m_links.end())
        before->second->goodbye(link::GoodbyeReason::replaced, "the same map came again");
    m_links[id] = connection;
    m_log.info("map process {} ({}) is connected, realm {}", id, process.name, realm);
    // Everything here runs on the control thread; what is left once the store has stopped does nothing.
    std::weak_ptr<bool> const still = m_alive;

    connection->on<msg::StoreHello>([this, still, id, realm](msg::StoreHello const& hello, link::Responder<msg::StoreHello> const& answer) {
        if (still.expired())
            return;
        auto const not_now = [answer] { answer.fail(link::Errc::unavailable, "the database of its realm does not answer now", ask_again); };
        auto const map = map_of(id, realm);
        if (!map)
            return not_now();
        m_holders.hello(*map, hello.leases, [answer, not_now, era = m_era](std::optional<Holders::Welcome> welcome) {
            if (!welcome)
                return not_now();
            msg::StoreWelcome out;
            out.era = era;
            out.leases = std::move(welcome->leases);
            out.freed = std::move(welcome->freed);
            (void)answer.reply(out);
        });
    });
    connection->on<msg::LoadCharacter>(
        [this, still, id, realm](msg::LoadCharacter const& wanted, link::Responder<msg::LoadCharacter> const& answer) {
            if (still.expired())
                return;
            auto const not_now = [answer] { answer.fail(link::Errc::unavailable, "it cannot be read now", ask_again); };
            auto const map = map_of(id, realm);
            if (!map)
                return not_now();
            m_holders.load(*map, wanted.character, wanted.epoch,
                [this, id, wanted, answer, not_now](std::optional<msg::CharacterImageReply> const& reply) {
                    if (!reply)
                        return not_now();
                    if (reply->result != msg::LoadResult::ok)
                        m_log.warning("map process {}: character {} (epoch {}) is not given to it: {}", id, wanted.character, wanted.epoch,
                            static_cast<int>(reply->result));
                    (void)answer.reply(*reply);
                });
        });
    m_goods.accept(connection, id, realm);
    // By its last link only: what comes late by another is older than what was said of it since.
    auto const is_last = [this, still, id, which = std::weak_ptr{connection}] {
        if (still.expired())
            return false;
        auto const link = m_links.find(id);
        return link != m_links.end() && link->second == which.lock();
    };
    connection->on<msg::CharacterWrite>([this, is_last, id, realm](msg::CharacterWrite one) {
        if (!is_last())
            return;
        std::vector<msg::WriteEntry> writes;
        writes.push_back({one.character, one.epoch, one.seq, std::move(one.difference)});
        write(id, realm, std::move(writes), {});
    });
    connection->on<msg::CharacterWrites>([this, is_last, id, realm](msg::CharacterWrites several) {
        if (is_last())
            write(id, realm, std::move(several.writes), std::move(several.consumed));
    });
    connection->on<msg::CharacterRefused>(
        [this, still, id, realm](msg::CharacterRefused const& refused, link::Responder<msg::CharacterRefused> const& answer) {
            if (still.expired())
                return;
            auto const not_now = [answer] { answer.fail(link::Errc::unavailable, "it cannot be written now", ask_again); };
            auto const map = map_of(id, realm);
            if (!map)
                return not_now();
            m_holders.refuse(*map, refused.character, refused.epoch, std::format("{}: {}", reason_of(refused.reason), refused.detail),
                [answer, not_now](std::optional<msg::QuarantineResult> const& result) {
                    if (!result)
                        return not_now();
                    (void)answer.reply({*result});
                });
        });
    connection->on_close([this, still, id, which = std::weak_ptr{connection}](link::Error const& error) {
        if (still.expired())
            return;
        auto const link = m_links.find(id);
        if (link == m_links.end() || link->second != which.lock())
            return; // another one took its place
        m_links.erase(link);
        m_commands->detach(id);
        m_holders.link_down(id);
        m_log.info("map process {} is not connected any more: {}", id, error.message);
    });
    m_commands->bind(id, connection);
}

void Maps::write(ProcessId process, std::int64_t realm, std::vector<msg::WriteEntry> writes, std::vector<msg::ItemUnits> consumed)
{
    auto const map = map_of(process, realm);
    if (!map)
        return; // no answer: sent again
    std::vector<link::Numbered> numbers;
    numbers.reserve(writes.size());
    for (auto const& one : writes)
        numbers.push_back({one.character, one.epoch, one.seq});
    m_holders.write(*map, std::move(writes), std::move(consumed), [this, process, numbers = std::move(numbers)](std::span<Answer const> answers) {
        for (std::size_t i = 0; i < answers.size(); ++i)
            answer(process, numbers[i], answers[i]);
    });
}

void Maps::answer(ProcessId process, link::Numbered const& write, Answer const& answer)
{
    auto const refuse = [&](link::WriteRefusal reason) {
        m_acks.flush(); // what was applied before is heard before
        m_log.print(reason == link::WriteRefusal::gap ? cm::log::Level::info : cm::log::Level::warning,
            "map process {}: write {} of character {} (epoch {}) is refused: {}", process, write.seq, write.entity, write.epoch,
            reason == link::WriteRefusal::gap              ? std::format("{} is the last one here", answer.last_applied)
                : reason == link::WriteRefusal::stale_epoch ? "it was given again since"
                : reason == link::WriteRefusal::not_holder  ? "it does not hold it"
                                                            : answer.why);
        if (auto const link = m_links.find(process); link != m_links.end())
            (void)link->second->notify(msg::WriteRefused{write.entity, write.epoch, write.seq, reason, answer.last_applied,
                link::sanitize_text(answer.why, link::limits::text)});
    };
    switch (answer.verdict)
    {
    case Verdict::applied: return m_acks.add(process, write);
    case Verdict::gap: return refuse(link::WriteRefusal::gap);
    case Verdict::stale_epoch: return refuse(link::WriteRefusal::stale_epoch);
    case Verdict::not_holder: return refuse(link::WriteRefusal::not_holder);
    case Verdict::invalid: return refuse(link::WriteRefusal::invalid);
    case Verdict::not_known: break;
    }
    m_log.warning("map process {}: a write of character {} under epoch {}, which was never given", process, write.entity, write.epoch);
}

void Maps::ask_back(ProcessId process, std::uint32_t character, Epoch epoch, msg::ReturnReason reason)
{
    m_log.info("map process {} is asked for character {}: its player comes from elsewhere", process, character);
    m_commands->send(process, msg::ReturnCharacter{0, character, epoch, reason},
        [this, still = std::weak_ptr{m_alive}, process, character, epoch](std::optional<msg::CommandAck> const& ack) {
            if (!still.expired() && ack && ack->result == link::CommandResult::not_loaded)
                m_holders.not_loaded(process, character, epoch);
        });
}

void Maps::tell(ProcessId process, msg::Notice const& notice, std::function<void(bool)> done)
{
    m_commands->send(process, notice, [still = std::weak_ptr{m_alive}, done = std::move(done)](std::optional<msg::CommandAck> const& ack) {
        if (!still.expired()) // a map that is gone does not have it
            done(ack && ack->result != link::CommandResult::not_loaded && ack->result != link::CommandResult::stale);
    });
}

void Maps::dead(ProcessId process)
{
    m_commands->dead(process);
}

void Maps::forget(ProcessId process)
{
    m_goods.forget(process);
}

void Maps::drain(std::chrono::milliseconds limit, std::function<void()> done)
{
    std::vector<std::shared_ptr<link::Connection>> links;
    links.reserve(m_links.size());
    for (auto const& [id, link] : m_links)
        links.push_back(link);
    m_log.info("{} maps are told to send their last writes, {} ms at most", links.size(), limit.count());
    link::drain_peers(m_io.get_executor(), links, limit, [this, still = std::weak_ptr{m_alive}, links, done = std::move(done)](std::size_t left) {
        if (still.expired())
            return;
        if (left != 0)
            m_log.warning("{} maps did not finish in time: what they had not sent is lost", left);
        for (auto const& link : links)
            link->goodbye(link::GoodbyeReason::restart, "the store stops");
        done();
    });
}

} // namespace cm::vault
