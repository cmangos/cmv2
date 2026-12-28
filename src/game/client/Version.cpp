// SPDX-License-Identifier: MIT
#include "game/client/Version.h"

#include <cstdio>
#include <cstdlib>

namespace cm::client
{

namespace detail
{

void version_not_set(const char* what) noexcept
{
    static_cast<void>(std::fprintf(stderr,
                                   "cm::client: %s was read before it was set: a program sets it once at its start "
                                   "(cm::client::set_version), before anything of the game\n",
                                   what));
    static_cast<void>(std::fflush(stderr));
    std::abort();
}

} // namespace detail

cm::expected<void, std::string> set_version(Expansion expansion)
{
    auto const value = static_cast<std::uint8_t>(expansion);
    if (value >= link::expansion_count)
        return cm::unexpected("unknown version " + std::to_string(value));
    if (version_is_set())
        return cm::unexpected("the process's version is already " +
                              std::string{link::to_string(static_cast<Expansion>(detail::process_version))} +
                              ": it is set once, at start");
    detail::process_version = value;
    return {};
}

} // namespace cm::client
