// SPDX-License-Identifier: MIT
// `cm login`, `cm store`, `cm social`: a service of the centre. For now each one only does what all three have in common: it
// starts, tells its supervisor, writes its log, answers `status` on its socket, and ends when it is told to. Their own work comes
// on top of this.
#pragma once

#include <cm/link/msg/Supervision.h>

#include <filesystem>

namespace cm::centre
{

struct ServiceOptions
{
    link::ProcessKind kind = link::ProcessKind::store; // login, store or social
    std::filesystem::path data_dir;
    bool supervised = false; // launched by the supervisor: its launch block is on standard input
};

// Runs until it is told to stop. The exit code of the program.
[[nodiscard]] int run_service(ServiceOptions const& options);

} // namespace cm::centre
