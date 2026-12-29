// SPDX-License-Identifier: MIT
// `cm login`, `cm store`, `cm social`, `cm web`, `cm relay`, `cm map`: a service of the centre. What they have in common: its log, its keys, its supervisor,
// what `status` says of the program (ServiceHost); and a service that has nothing of its own to do yet (run_service).
#pragma once

#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace cm::centre
{

struct ServiceOptions
{
    link::ProcessKind kind = link::ProcessKind::store; // login, store, social, web, relay or map
    std::filesystem::path data_dir;
    bool supervised = false; // launched by the supervisor: its launch block is on standard input
};

class ServiceHost
{
public:
    static constexpr std::string_view software = "cm " CM_VERSION;

    // Its log, its keys, its link to the supervisor. Nothing when it cannot start: the log said why.
    [[nodiscard]] static std::unique_ptr<ServiceHost> open(ServiceOptions const& options);

    [[nodiscard]] cm::log::Log& log() noexcept { return m_log; }
    [[nodiscard]] supervise::ServiceRuntime& runtime() noexcept { return *m_runtime; }
    // Its version, its process, its supervisor.
    [[nodiscard]] boost::json::object status() const;
    // It serves: said to its supervisor, and in the log.
    void ready();

private:
    ServiceHost() = default;
    cm::log::Log m_log; // the last to go
    std::unique_ptr<supervise::ServiceRuntime> m_runtime;
    std::string m_name;
    std::chrono::steady_clock::time_point m_started = std::chrono::steady_clock::now();
};

// Starts, answers `status`, ends when it is told to. The exit code of the program.
[[nodiscard]] int run_service(ServiceOptions const& options);

} // namespace cm::centre
