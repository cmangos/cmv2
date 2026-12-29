// SPDX-License-Identifier: MIT
#include <cm/supervise/Platform.h>
#include <cm/supervise/Profiles.h>

#include <system_error>

namespace cm::supervise
{

bool is_valid_profile_name(std::string_view name) noexcept
{
    if (name.empty() || name.size() > link::limits::name)
        return false;
    for (char const c : name)
    {
        bool const ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

cm::expected<Profile, std::string> make_profile(std::string_view name, link::ProcessKind kind,
                                                const std::filesystem::path& binary,
                                                const std::filesystem::path& data_dir,
                                                std::optional<link::Expansion> expansion, std::uint16_t game_port)
{
    if (!is_valid_profile_name(name))
        return cm::unexpected("invalid profile name \"" + std::string{name} +
                              "\": 1 to 64 letters, digits, '.', '_' or '-'");
    if (link::is_game_kind(kind))
    {
        if (!expansion)
            expansion = parse_expansion(name);
        if (!expansion && !link::is_centre_kind(kind))
            return cm::unexpected("which expansion does profile \"" + std::string{name} +
                                  "\" run? give --expansion classic|tbc|wotlk");
    }
    else if (expansion)
        return cm::unexpected("a " + std::string{link::to_string(kind)} + " profile has no expansion");
    if (game_port != 0 && kind != link::ProcessKind::relay)
        return cm::unexpected(std::string{"a game port is for a relay profile only"});

    std::error_code error;
    auto const binary_path = std::filesystem::absolute(binary, error).lexically_normal();
    if (error || !platform::is_program(binary_path))
        return cm::unexpected("binary " + binary_path.string() + " is not an executable file");
    auto const data_path = std::filesystem::absolute(data_dir, error).lexically_normal();
    if (error || !std::filesystem::is_directory(data_path, error))
        return cm::unexpected("data directory " + data_path.string() + " is not a directory");

    Profile profile;
    profile.name = std::string{name};
    profile.kind = kind;
    profile.binary = binary_path;
    profile.data_dir = data_path;
    profile.expansion = expansion;
    profile.game_port = game_port;
    return profile;
}

link::msg::NodeProfile announce(const Profile& profile)
{
    link::msg::NodeProfile announced;
    announced.name = profile.name;
    announced.kind = profile.kind;
    announced.expansion = profile.expansion.value_or(link::Expansion::classic);
    announced.capabilities.all = profile.kind == link::ProcessKind::map;
    announced.game_port = profile.game_port;
    return announced;
}

} // namespace cm::supervise
