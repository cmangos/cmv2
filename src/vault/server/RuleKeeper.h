// SPDX-License-Identifier: MIT
// The rules of the game, for the commands of an administrator: their database (rules/Database.h), which this service alone writes, on a thread of
// its own. The maps read it by themselves.
#pragma once

#include <cm/admin/Dispatcher.h>
#include <cm/bytes/Expected.h>
#include <cm/store/AsyncDatabase.h>

#include <boost/asio/io_context.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::vault
{

class RuleKeeper
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<RuleKeeper>, std::string> open(
        boost::asio::io_context& io, std::filesystem::path const& data_dir, std::string const& software, std::function<std::int64_t()> now);

    // One of rule.*. Its answer comes on the control thread.
    void run(admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller, admin::Dispatcher::Done done);

private:
    RuleKeeper(boost::asio::io_context& io, store::Database db, std::function<std::int64_t()> now);

    boost::asio::io_context& m_io;
    std::function<std::int64_t()> m_now;
    store::AsyncDatabase m_db;
};

} // namespace cm::vault
