// SPDX-License-Identifier: MIT
#include "rules/Watch.h"

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>
#include <variant>

namespace cm::rules
{

Watch::Watch(store::Place place, std::chrono::milliseconds every, Handlers handlers)
    : m_place(std::move(place)), m_every(every), m_handlers(std::move(handlers)), m_thread([this] { run(); })
{
}

Watch::~Watch()
{
    {
        std::lock_guard const lock{m_mutex};
        m_ends = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void Watch::run()
{
    std::optional<store::Database> db;
    std::int64_t known = 0;
    bool troubled = false;
    auto const look = [&]() -> cm::expected<void, store::Error> {
        if (!db)
        {
            std::error_code none;
            if (auto const* const file = std::get_if<std::filesystem::path>(&m_place); file != nullptr && !std::filesystem::exists(*file, none))
                return {}; // not made yet
            auto opened = store::connect(m_place, {.role = store::ConnectionRole::reader});
            if (!opened)
                return cm::unexpected(opened.error());
            db.emplace(std::move(*opened));
        }
        auto const now = revision(*db);
        if (!now)
            return cm::unexpected(now.error());
        if (*now == known)
            return {};
        auto read = changes(*db);
        if (!read)
            return cm::unexpected(read.error());
        known = *now; // read before the changes: one that came between the two is read again
        m_handlers.on_changes(std::move(*read));
        return {};
    };
    std::unique_lock lock{m_mutex};
    while (!m_ends)
    {
        lock.unlock();
        if (auto const done = look(); !done)
        {
            db.reset();
            if (!std::exchange(troubled, true) && m_handlers.on_trouble)
                m_handlers.on_trouble(store::describe(done.error()));
        }
        else
            troubled = false;
        lock.lock();
        m_wake.wait_for(lock, m_every, [this] { return m_ends; });
    }
}

} // namespace cm::rules
