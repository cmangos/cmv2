// SPDX-License-Identifier: MIT
// `cm map`: the service. The map on the control thread; the client's data are read by a thread of their own.
#pragma once

#include "centre/Service.h"
#include "map/Map.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/supervise/Watchdog.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::map
{

struct MapServiceOptions
{
    std::filesystem::path data_dir;    // its socket is there
    std::filesystem::path client_data; // where cm_extract wrote
    std::filesystem::path start_stats; // StartStats.h
    std::filesystem::path items;       // the folder of the cards of the items (ItemCards.h), when somebody made them
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    std::chrono::milliseconds look_again{10'000};        // at the client's data, when they lack or change
    MapOptions map;
};

class MapService
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<MapService>, std::string> open(MapServiceOptions options);
    MapService(MapService const&) = delete;
    MapService& operator=(MapService const&) = delete;
    ~MapService();

    void run(); // until stop() has ended
    // From any thread. The players have until then to be written.
    void stop(std::chrono::milliseconds within);

private:
    struct Impl;
    explicit MapService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_map(centre::ServiceOptions const& options);

} // namespace cm::map
