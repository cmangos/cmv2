// SPDX-License-Identifier: MIT
#include <cm/link/DurableInbox.h>

#include <cm/link/Limits.h>

#include <algorithm>

namespace cm::link
{

std::string_view to_string(WriteVerdict verdict) noexcept
{
    switch (verdict)
    {
    case WriteVerdict::apply: return "apply";
    case WriteVerdict::duplicate: return "duplicate";
    case WriteVerdict::gap: return "gap";
    case WriteVerdict::stale_epoch: return "stale_epoch";
    case WriteVerdict::newer_epoch: return "newer_epoch";
    case WriteVerdict::invalid: return "invalid";
    }
    return "unknown";
}

WriteVerdict classify(DurableMark known, Epoch epoch, Seq seq, bool full_state) noexcept
{
    if (epoch < known.epoch)
        return WriteVerdict::stale_epoch;
    if (epoch > known.epoch)
        return WriteVerdict::newer_epoch;
    if (seq == 0)
        return WriteVerdict::invalid;
    if (seq <= known.last_applied)
        return WriteVerdict::duplicate;
    if (seq == known.last_applied + 1 || full_state)
        return WriteVerdict::apply;
    return WriteVerdict::gap;
}

GroupVerdict classify_group(std::span<const DurableMark> known, std::span<const Numbered> writes,
                            std::span<const bool> full_state) noexcept
{
    if (writes.empty() || known.size() != writes.size() || (!full_state.empty() && full_state.size() != writes.size()))
        return {WriteVerdict::invalid, 0};
    std::size_t applies = 0;
    std::size_t duplicates = 0;
    for (std::size_t i = 0; i < writes.size(); ++i)
    {
        auto const verdict =
            classify(known[i], writes[i].epoch, writes[i].seq, !full_state.empty() && full_state[i]);
        switch (verdict)
        {
        case WriteVerdict::apply: ++applies; break;
        case WriteVerdict::duplicate: ++duplicates; break;
        default: return {verdict, i};
        }
    }
    if (applies == writes.size())
        return {WriteVerdict::apply, 0};
    if (duplicates == writes.size())
        return {WriteVerdict::duplicate, 0};
    // Partly applied: one transaction applies all or nothing, so a correct sender never sends this.
    for (std::size_t i = 0; i < writes.size(); ++i)
        if (writes[i].seq <= known[i].last_applied)
            return {WriteVerdict::invalid, i};
    return {WriteVerdict::invalid, 0};
}

DurableAckBatcher::DurableAckBatcher(Send send, Post post) : m_send(std::move(send)), m_post(std::move(post)) {}

void DurableAckBatcher::add(std::uint64_t sender, Numbered write)
{
    bool post_flush = false;
    {
        std::lock_guard lock{m_mutex};
        auto& entries = m_acks[sender];
        auto [it, inserted] = entries.try_emplace({write.entity, write.epoch}, write.seq);
        if (inserted)
            ++m_pending;
        else
            it->second = std::max(it->second, write.seq);
        if (m_post && !m_flush_posted)
        {
            m_flush_posted = true;
            post_flush = true;
        }
    }
    if (post_flush)
        m_post([this] { flush(); });
}

std::vector<std::pair<std::uint64_t, msg::DurableAck>> DurableAckBatcher::take()
{
    std::map<std::uint64_t, std::map<std::pair<Entity, Epoch>, Seq>> acks;
    {
        std::lock_guard lock{m_mutex};
        acks = std::exchange(m_acks, {});
        m_pending = 0;
        m_flush_posted = false;
    }
    std::vector<std::pair<std::uint64_t, msg::DurableAck>> out;
    for (auto& [sender, entries] : acks)
    {
        msg::DurableAck ack;
        for (auto const& [key, seq] : entries)
        {
            if (ack.entries.size() == limits::durable_acks)
            {
                out.emplace_back(sender, std::move(ack));
                ack = {};
            }
            ack.entries.push_back(msg::DurableAckEntry{key.first, key.second, seq});
        }
        if (!ack.entries.empty())
            out.emplace_back(sender, std::move(ack));
    }
    return out;
}

void DurableAckBatcher::flush()
{
    auto acks = take();
    {
        std::lock_guard lock{m_mutex};
        m_messages += acks.size();
    }
    for (auto& [sender, ack] : acks)
        m_send(sender, std::move(ack));
}

std::size_t DurableAckBatcher::pending() const
{
    std::lock_guard lock{m_mutex};
    return m_pending;
}

std::uint64_t DurableAckBatcher::messages_sent() const
{
    std::lock_guard lock{m_mutex};
    return m_messages;
}

} // namespace cm::link
