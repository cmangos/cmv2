// SPDX-License-Identifier: MIT
// `cm` without a command: the supervisor of the centre. It starts the store, the login service, the social service and the web page, each as
// this same program with its role, watches them, starts them again, and answers its commands on <data_dir>/supervisor.sock
// (Commands.h). No game logic, no game data. The work itself: Centre.h.
//
// Its screen shows the lines of the services too, each with the name of its service: they have no window of their own.
//
// `cm stop`, Ctrl-C, SIGTERM, a terminal or a window that closes: the whole centre stops, in order. Under systemd
// (Type=notify), it says READY=1 once supervising, and the states of its services as STATUS= lines (Notify.h).
#pragma once

#include <filesystem>

namespace cm::centre
{

struct RunOptions
{
    std::filesystem::path data_dir; // supervisor.db, the keys, the sockets, by default every database and the logs
    std::filesystem::path program;  // of the services
    // The directory of the logs, absolute: written to log.dir when it differs, before anything starts. Empty: log.dir as it is.
    std::filesystem::path log_dir;
};

// Runs until the whole centre is stopped. The exit code of the program.
[[nodiscard]] int run_centre(RunOptions const& options);

} // namespace cm::centre
