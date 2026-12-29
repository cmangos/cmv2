// SPDX-License-Identifier: MIT
// The commands of the supervisor (<data>/supervisor.sock): the services and the logs of the centre, then the generic ones
// (setting.*, status, api.*).
//
//     cm service list                 the services: state, pid, memory, failures, held
//     cm service start <service>      start it (and stop holding it)
//     cm service stop <service>       stop it (it drains, then ends) and hold it stopped, across restarts
//     cm service restart <service>    stop it, then start it again
//     cm service resume               after the guard halted the centre
//     cm service storage              where each database is, and the logs
//     cm service database <service> <place>   a new place, from its next start
//     cm stop                         service.shutdown: the ordered stop of the whole centre
//     log.level <level> [--seconds] [--process]   the level of the logs of the centre, at once, over the supervision links;
//                                     answered once each told its state
//     log.status [--process]          the same, without a change
//     log.follow [--level] [--process]   a subscription: the lines of the supervisor and its services as they are logged, events
//                                     "log", until the client leaves
#pragma once

#include "Centre.h"
#include "Database.h"

#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>

#include <functional>
#include <memory>
#include <span>

namespace cm::centre
{

[[nodiscard]] std::span<const admin::CommandSpec> centre_commands();

struct CommandContext
{
    CentreDb& db;
    std::function<std::shared_ptr<Centre>()> centre; // null until the centre runs
    std::function<void()> on_shutdown_done;          // the ordered stop is over: the supervisor ends
    std::function<void(cm::log::Level)> on_log_level; // log.level changed
    boost::asio::io_context* io = nullptr; // for an order that waits for the disk: not longer than its client; null: no limit
};

// Registers every command of centre_commands() (the dispatcher's table).
void add_commands(admin::Dispatcher& dispatcher, CommandContext context);

} // namespace cm::centre
