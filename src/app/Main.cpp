// SPDX-License-Identifier: MIT
#include "CommandLine.h"

#include "centre/Run.h"
#include "centre/Service.h"
#include "cli/Cli.h"
#include "cli/Terminal.h"
#include "login/server/LoginService.h"
#include "map/MapService.h"
#include "relay/RelayService.h"
#include "social/server/SocialService.h"
#include "vault/server/VaultService.h"
#include "web/server/WebService.h"

#include <cm/paths/Paths.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace
{

// From the folder of the program, never from the current one.
std::filesystem::path place(std::filesystem::path const& given)
{
    return (cm::paths::executable_dir() / given).lexically_normal();
}

int run(std::vector<std::string> const& arguments)
{
    auto const asked = cm::app::parse(arguments);
    if (auto const* answer = std::get_if<cm::app::Answer>(&asked))
    {
        cm::cli::put(answer->is_error ? stderr : stdout, answer->text);
        return answer->exit_code;
    }
    auto const program = cm::paths::executable();
    if (program.empty())
        throw std::runtime_error{"the system does not say where this program is"};
    auto const data_dir = [](std::filesystem::path const& given) { return place(given.empty() ? "data" : given); };
    if (auto const* service = std::get_if<cm::app::RunService>(&asked))
    {
        cm::centre::ServiceOptions const options{service->kind, data_dir(service->data_dir), service->supervised};
        switch (service->kind)
        {
        case cm::link::ProcessKind::login: return cm::login::run_login(options);
        case cm::link::ProcessKind::store: return cm::vault::run_store(options);
        case cm::link::ProcessKind::social: return cm::social::run_social(options);
        case cm::link::ProcessKind::web: return cm::web::run_web(options);
        case cm::link::ProcessKind::relay: return cm::relay::run_relay(options);
        case cm::link::ProcessKind::map: return cm::map::run_map(options);
        default: return cm::centre::run_service(options);
        }
    }
    if (auto const* command = std::get_if<cm::app::RunCommand>(&asked))
        return cm::cli::run(command->words, {data_dir(command->data_dir), command->service, command->json});
    auto const& centre = std::get<cm::app::RunCentre>(asked);
    return cm::centre::run_centre(
        {data_dir(centre.data_dir), program, centre.log_dir.empty() ? std::filesystem::path{} : place(centre.log_dir)});
}

int run_safely(std::vector<std::string> const& arguments) noexcept
{
    try
    {
        return run(arguments);
    }
    catch (std::exception const& error)
    {
        static_cast<void>(std::fprintf(stderr, "cm: %s\n", error.what()));
        return 1;
    }
}

} // namespace

#ifdef _WIN32
// The words as Windows has them: the others would be in the language of the machine.
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i)
        arguments.push_back(cm::paths::to_utf8(argv[i]));
    return run_safely(arguments);
}
#else
int main(int argc, char** argv)
{
    return run_safely(std::vector<std::string>(argv + (argc > 0 ? 1 : 0), argv + argc));
}
#endif
