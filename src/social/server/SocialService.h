// SPDX-License-Identifier: MIT
// `cm social`: the service. Everything on its one thread.
#pragma once

#include "centre/Service.h"
#include "social/server/Social.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/supervise/Watchdog.h>

#include <boost/json/object.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::social
{

struct SocialServiceOptions
{
    std::filesystem::path data_dir;    // its socket is there
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    SocialOptions social;
};

class SocialService
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<SocialService>, std::string> open(SocialServiceOptions options);
    SocialService(SocialService const&) = delete;
    SocialService& operator=(SocialService const&) = delete;
    ~SocialService();

    void run(); // until stop() has ended
    void stop(); // from any thread

private:
    struct Impl;
    explicit SocialService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_social(centre::ServiceOptions const& options);

} // namespace cm::social
