// SPDX-License-Identifier: MIT
// `cm relay`: the relay (Relay.h) as a service of the centre: its status, the client's data it reads, its supervisor.
#pragma once

#include "centre/Service.h"
#include "relay/Relay.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/supervise/Watchdog.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::relay
{

struct RelayServiceOptions
{
    std::filesystem::path data_dir;     // its socket is there
    std::filesystem::path client_data;  // where cm_extract wrote
    std::filesystem::path start_places; // StartPlaces.h
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    std::chrono::milliseconds look_again{10'000}; // at the client's data, when they lack or change
    RelayOptions relay;
};

class RelayService
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<RelayService>, std::string> open(RelayServiceOptions options);
    RelayService(RelayService const&) = delete;
    RelayService& operator=(RelayService const&) = delete;
    ~RelayService();

    void run(); // until stop()
    void stop(); // from any thread

private:
    struct Impl;
    explicit RelayService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_relay(centre::ServiceOptions const& options);

} // namespace cm::relay
