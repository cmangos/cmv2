// SPDX-License-Identifier: MIT
#include "login/db/Settings.h"

#include <chrono>

namespace cm::login::setting
{

bool applies_live(std::string_view key) noexcept
{
    return key != login_address.key && key != login_port.key;
}

} // namespace cm::login::setting

namespace cm::login
{

LoginSettings login_settings(store::Settings const& settings, std::array<std::uint8_t, 32> const& secret)
{
    LoginSettings out;
    out.server_secret = secret;
    out.strict_version_check = settings.boolean(setting::strict_version_check);
    out.step_timeout = std::chrono::seconds{settings.integer(setting::login_step_timeout)};
    out.challenge_timeout = std::chrono::seconds{settings.integer(setting::login_challenge_timeout)};
    out.authenticated_timeout = std::chrono::seconds{settings.integer(setting::login_idle_timeout)};
    out.refused_timeout = std::chrono::seconds{settings.integer(setting::login_refused_timeout)};
    out.session_key_lifetime = std::chrono::seconds{settings.integer(setting::session_key_lifetime)};
    // Range checked by the definition (0..10).
    out.totp_window = static_cast<std::uint32_t>(settings.integer(setting::totp_window));
    out.hide_offline_realms = settings.boolean(setting::hide_offline_realms);
    return out;
}

WrongPassPolicy wrong_pass_policy(store::Settings const& settings)
{
    WrongPassPolicy out;
    // Range checked by the definition (0..1000).
    out.max_count = static_cast<std::uint32_t>(settings.integer(setting::wrong_pass_max_count));
    out.exempt_loopback = settings.boolean(setting::login_exempt_loopback);
    out.ban_time = std::chrono::seconds{settings.integer(setting::wrong_pass_ban_time)};
    out.target = settings.text(setting::wrong_pass_ban_type) == "account" ? WrongPassPolicy::Target::account
                                                                          : WrongPassPolicy::Target::ip;
    return out;
}

} // namespace cm::login
