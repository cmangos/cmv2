// SPDX-License-Identifier: MIT
#include "relay/ClientData.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cm::relay
{

namespace msg = link::msg;
using client::Opcode;
using client::VersionOf;

static_assert(client::max_account_data == msg::max_client_data_size);
static_assert(client::account_data_slots - 1 <= msg::max_client_data_slot);
static_assert(client::tutorial_bytes <= msg::max_tutorial_bytes);
static_assert((client::account_slots_mask & client::character_slots_mask) == 0);

namespace
{

// Not now: the same may be asked again. Just started, the store refuses a session it was not told of yet.
bool passing(link::Errc code) noexcept
{
    return code == link::Errc::unavailable || code == link::Errc::closed || code == link::Errc::timeout || code == link::Errc::goodbye ||
           code == link::Errc::backlog || code == link::Errc::would_block || code == link::Errc::refused;
}

std::int64_t unix_now()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// As 3.3.5a carries it; what does not fit is no time.
std::uint32_t narrow_time(std::int64_t time)
{
    return time > 0 && time <= 0xFFFFFFFF ? static_cast<std::uint32_t>(time) : 0;
}

} // namespace

ClientData::ClientData(boost::asio::any_io_executor executor, client::Expansion version, std::uint64_t session, std::uint32_t account, Hooks hooks)
    : m_executor(std::move(executor)), m_version(version), m_session(session), m_account(account), m_hooks(std::move(hooks))
{
}

void ClientData::after(std::chrono::milliseconds delay, std::function<void()> work)
{
    std::erase_if(m_timers, [](auto const& one) { return one.expired(); });
    auto const timer = std::make_shared<boost::asio::steady_timer>(m_executor, delay);
    m_timers.push_back(timer);
    timer->async_wait([weak = weak_from_this(), work = std::move(work), timer](boost::system::error_code const& error) {
        if (auto const self = weak.lock(); self && !error && !self->m_finished)
        {
            VersionOf const scope{self->m_version};
            work();
        }
    });
}

// What waits goes now, without its rest.
void ClientData::finish(std::function<void()> done)
{
    if (std::exchange(m_finished, true))
        return;
    m_closed = std::move(done);
    m_last = 1;
    ++m_load;
    m_done = nullptr;
    for (auto const& one : m_timers)
        if (auto const timer = one.lock())
            timer->cancel();
    VersionOf const scope{m_version};
    for (std::uint8_t slot = 0; slot < m_slots.size(); ++slot)
    {
        auto& its = m_slots[slot];
        auto const writing = std::exchange(its.writing, std::nullopt); // it may be between two tries: once more does no harm
        if (!its.waiting)
            its.waiting = writing;
        its.resting = false;
        write_next(slot);
    }
    m_tutorials_changed = m_tutorials_changed || m_tutorials_writing;
    m_tutorials_writing = false;
    write_tutorials();
    last_ended();
}

void ClientData::last_ended()
{
    if (--m_last == 0)
        if (auto const done = std::exchange(m_closed, nullptr))
            done();
}

void ClientData::said(std::string const& line)
{
    if (!std::exchange(m_said, true))
        m_hooks.warn(line);
}

// --- Before it goes in ---

void ClientData::load(std::uint32_t character, std::chrono::milliseconds wait, std::function<void()> done)
{
    if (m_finished)
        return;
    m_character = character;
    m_known = false;
    m_digests = {};
    m_times = {};
    m_done = std::move(done);
    auto const load = ++m_load;
    after(wait, [this, load] {
        if (load != m_load || !m_done)
            return;
        m_hooks.warn("the store does not say what it keeps for its client: it goes on without, until it does");
        std::exchange(m_done, nullptr)();
    });
    load_slots(load);
    if (!m_tutorials) // they are this session's alone while it is open: read once
        load_tutorials(load);
}

void ClientData::loaded(Late what)
{
    if (!m_done)
        return m_hooks.late(what);
    if (m_known && m_tutorials)
        std::exchange(m_done, nullptr)();
}

template <class Request>
void ClientData::read(Request request, std::uint64_t load, std::function<void(typename Request::Reply&&)> then, std::function<void()> again)
{
    auto const store = m_hooks.store();
    if (!store)
        return after(pace(), std::move(again));
    store->request(
        request,
        [self = shared_from_this(), load, then = std::move(then), again = std::move(again)](cm::expected<typename Request::Reply, link::Error> reply) {
            if (self->m_finished || load != self->m_load)
                return;
            VersionOf const scope{self->m_version};
            if (!reply)
                return self->after(std::max(self->pace(), reply.error().retry_after), again);
            then(std::move(*reply));
        },
        m_hooks.request_timeout);
}

void ClientData::load_slots(std::uint64_t load)
{
    if (load != m_load)
        return;
    msg::ClientDataGet wanted;
    wanted.session = m_session;
    wanted.account = m_account;
    wanted.character = m_character;
    wanted.account_slots = client::account_slots_mask;
    wanted.character_slots = m_character != 0 ? client::character_slots_mask : 0;
    read<msg::ClientDataGet>(
        wanted, load,
        [this](msg::ClientDataReply&& reply) {
            for (auto const& entry : reply.entries)
                if (entry.slot < m_digests.size() && entry.digest.size() == m_digests[entry.slot].size() && entry.per_character == of_character(entry.slot))
                {
                    std::ranges::copy(entry.digest, m_digests[entry.slot].begin());
                    m_times[entry.slot] = narrow_time(entry.time);
                }
            // What its client gave and the store has not confirmed is newer.
            for (std::uint8_t slot = 0; slot < m_slots.size(); ++slot)
                for (auto const* const content : {&m_slots[slot].writing, &m_slots[slot].waiting})
                    if (*content && (*content)->character == owner_of(slot))
                    {
                        auto const& data = (*content)->data;
                        auto const digest = digest_of(data);
                        m_digests[slot] = digest.value_or(client::AccountDataDigest{});
                        m_times[slot] = digest ? data.time : 0;
                    }
            m_known = true;
            loaded(Late::settings);
        },
        [this, load] { load_slots(load); });
}

void ClientData::load_tutorials(std::uint64_t load)
{
    if (load != m_load || m_tutorials)
        return;
    read<msg::TutorialsGet>(
        {.session = m_session, .account = m_account}, load,
        [this](msg::TutorialsReply&& reply) {
            if (m_tutorials) // its client said all or none meanwhile
                return;
            auto& bits = m_tutorials.emplace();
            bits.fill(0);
            std::copy_n(reply.bits.begin(), std::min(reply.bits.size(), bits.size()), bits.begin());
            loaded(Late::tutorials);
        },
        [this, load] { load_tutorials(load); });
}

std::vector<std::uint8_t> ClientData::tutorial_flags() const
{
    if (m_tutorials)
        return {m_tutorials->begin(), m_tutorials->end()};
    return std::vector<std::uint8_t>(client::tutorial_bytes, 0xFF);
}

cm::expected<std::vector<std::uint8_t>, std::string> ClientData::account_data_times(std::uint32_t slots) const
{
    if (by_time())
        return client::write_account_data_times(client::AccountDataTimes{.now = narrow_time(unix_now()), .slots = slots, .times = m_times});
    return client::write_account_data_times(m_digests);
}

// --- What it gives ---

template <class Request>
void ClientData::write(std::shared_ptr<Request const> request, Clock::time_point until, std::string what, std::function<void()> ended)
{
    auto const failed = [self = shared_from_this(), request, until, what, ended](std::string const& why, std::chrono::milliseconds delay) {
        if (!self->m_finished && Clock::now() + delay < until)
            return self->after(delay, [self, request, until, what, ended] { self->write(request, until, what, ended); });
        self->m_hooks.warn(std::format("{}: not kept: {}", what, why));
        ended();
    };
    auto const store = m_hooks.store();
    if (!store)
        return failed("the store is not there", m_hooks.again);
    store->request(
        *request,
        [self = shared_from_this(), failed, what, ended](cm::expected<msg::ClientDataSetResult, link::Error> const& reply) {
            VersionOf const scope{self->m_version};
            if (!reply && passing(reply.error().code))
                return failed(reply.error().message, std::max(reply.error().retry_after, self->m_hooks.again));
            if (reply && reply->result == msg::ClientDataResult::unavailable)
                return failed("not now", self->m_hooks.again);
            if (!reply)
                self->m_hooks.warn(std::format("{}: not kept: {}", what, reply.error().message));
            else if (reply->result != msg::ClientDataResult::ok)
                self->m_hooks.warn(std::format("{}: not kept: not a character of this account", what));
            ended();
        },
        m_finished ? std::min(m_hooks.last, m_hooks.request_timeout) : m_hooks.request_timeout);
}

std::optional<client::AccountDataDigest> ClientData::digest_of(client::AccountData const& data) const
{
    if (data.size == 0)
        return std::nullopt;
    if (auto const digest = client::digest_of(data))
        return *digest;
    return std::nullopt;
}

cm::expected<void, std::string> ClientData::on_update(std::span<const std::uint8_t> body)
{
    auto data = client::read_account_data(body);
    if (!data)
        return cm::unexpected(data.error());
    if (data->size > client::max_account_data || data->data.size() > msg::max_client_data_bytes)
    {
        said(std::format("the slot {} of its settings: {} bytes, more than {}: its client alone keeps them", data->slot, data->size, client::max_account_data));
        data->size = 0;
    }
    if (data->size == 0)
        data->data.clear();
    auto const slot = data->slot;
    if (by_time())
        m_hooks.send(Opcode::SMSG_UPDATE_ACCOUNT_DATA_COMPLETE, client::write_account_data_complete(slot));
    if (is_nobodys(slot))
    {
        said(std::format("the slot {} of its settings: no character is in, it is not kept", slot));
        return {};
    }
    m_slots[slot].waiting = Content{owner_of(slot), std::move(*data)};
    write_next(slot);
    return {};
}

void ClientData::write_next(std::uint8_t slot)
{
    auto& its = m_slots[slot];
    if (its.writing || its.resting || !its.waiting)
        return;
    its.writing = std::exchange(its.waiting, std::nullopt);
    auto const& [character, data] = *its.writing;
    auto what = std::format("the slot {} of its settings", slot);
    auto const set = std::make_shared<msg::ClientDataSet>();
    if (auto const digest = digest_of(data))
    {
        set->digest.assign(digest->begin(), digest->end());
        set->data = data.data;
        set->size = data.size;
    }
    else if (data.size != 0 && data.size != data.data.size()) // else it is a short one of 1.12.1
        said(std::format("{}: it cannot be read: its client alone keeps it", what));
    set->key = m_hooks.next_key();
    set->session = m_session;
    set->account = m_account;
    set->character = character;
    set->slot = slot;
    set->time = by_time() ? std::int64_t{data.time} : unix_now();
    if (m_finished)
        ++m_last;
    write<msg::ClientDataSet>(set, Clock::now() + m_hooks.give_up, std::move(what),
        [self = shared_from_this(), slot, last = m_finished] { last ? self->last_ended() : self->write_ended(slot); });
}

void ClientData::write_ended(std::uint8_t slot)
{
    if (m_finished)
        return;
    m_slots[slot].writing.reset();
    m_slots[slot].resting = true;
    after(m_hooks.write_every, [this, slot] {
        m_slots[slot].resting = false;
        write_next(slot);
    });
}

// --- What it asks for ---

cm::expected<void, std::string> ClientData::on_request(std::span<const std::uint8_t> body)
{
    auto const slot = client::read_request_account_data(body);
    if (!slot)
        return cm::unexpected(slot.error());
    auto& its = m_slots[*slot];
    if (std::exchange(its.asked, m_load) == m_load)
        return {};
    if (is_nobodys(*slot))
    {
        give({.slot = *slot, .size = 0, .data = {}});
        return {};
    }
    for (auto const* const content : {&its.waiting, &its.writing})
        if (*content && (*content)->character == owner_of(*slot))
        {
            auto const& data = (*content)->data;
            give(digest_of(data) ? data : client::AccountData{.slot = *slot, .size = 0, .data = {}});
            return {};
        }
    read_slot(*slot, m_load);
    return {};
}

void ClientData::read_slot(std::uint8_t slot, std::uint64_t load)
{
    if (load != m_load)
        return;
    msg::ClientDataGet wanted;
    wanted.session = m_session;
    wanted.account = m_account;
    wanted.character = owner_of(slot);
    (of_character(slot) ? wanted.character_slots : wanted.account_slots) = 1U << slot;
    wanted.with_data = true;
    read<msg::ClientDataGet>(
        wanted, load,
        [this, slot](msg::ClientDataReply&& reply) {
            client::AccountData data{.slot = slot, .size = 0, .data = {}};
            if (!reply.entries.empty() && reply.entries.front().slot == slot)
            {
                auto& entry = reply.entries.front();
                data.size = entry.size;
                data.data = std::move(entry.data);
                data.time = by_time() ? narrow_time(entry.time) : 0;
            }
            give(std::move(data));
        },
        [this, slot, load] { read_slot(slot, load); });
}

void ClientData::give(client::AccountData data) const
{
    data.owner = m_character; // 3.3.5a's alone is told
    if (auto const body = client::write_account_data(data))
        m_hooks.send(Opcode::SMSG_UPDATE_ACCOUNT_DATA, *body);
}

// --- The tutorials ---

cm::expected<void, std::string> ClientData::on_tutorial_flag(std::span<const std::uint8_t> body)
{
    auto const tutorial = client::read_tutorial_flag(body);
    if (!tutorial)
        return cm::unexpected(tutorial.error());
    if (!m_tutorials) // one bit alone would erase the others
        return {};
    auto& byte = m_tutorials->at(*tutorial / 8);
    auto const bit = static_cast<std::uint8_t>(1U << (*tutorial % 8));
    if ((byte & bit) != 0)
        return {};
    byte = static_cast<std::uint8_t>(byte | bit);
    m_tutorials_changed = true;
    write_tutorials();
    return {};
}

void ClientData::on_tutorial_clear()
{
    m_tutorials.emplace().fill(0xFF);
    m_tutorials_changed = true;
    write_tutorials();
}

void ClientData::on_tutorial_reset()
{
    m_tutorials.emplace().fill(0);
    m_tutorials_changed = true;
    write_tutorials();
}

void ClientData::write_tutorials()
{
    if (m_tutorials_writing || !m_tutorials_changed || !m_tutorials)
        return;
    m_tutorials_changed = false;
    m_tutorials_writing = true;
    if (m_finished)
        ++m_last;
    auto const set = std::make_shared<msg::TutorialsSet>();
    set->key = m_hooks.next_key();
    set->session = m_session;
    set->account = m_account;
    set->bits.assign(m_tutorials->begin(), m_tutorials->end());
    write<msg::TutorialsSet>(set, Clock::now() + m_hooks.give_up, "the tutorials", [self = shared_from_this(), last = m_finished] {
        if (last)
            return self->last_ended();
        if (self->m_finished)
            return;
        self->after(self->m_hooks.write_every, [self] {
            self->m_tutorials_writing = false;
            self->write_tutorials();
        });
    });
}

} // namespace cm::relay
