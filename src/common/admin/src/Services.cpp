// SPDX-License-Identifier: MIT
#include <cm/admin/Commands.h>
#include <cm/admin/Services.h>

#include <string>

namespace cm::admin
{

std::optional<Service> parse_service(std::string_view text) noexcept
{
    for (auto const service : all_services)
    {
        if (text == to_string(service))
            return service;
    }
    return std::nullopt;
}

std::filesystem::path socket_path(std::filesystem::path const& data_dir, Service service)
{
    return data_dir / (std::string{to_string(service)} + ".sock");
}

Domain const* find_domain(std::string_view name) noexcept
{
    for (auto const& domain : domains)
    {
        if (domain.name == name)
            return &domain;
    }
    return nullptr;
}

Domain const* domain_of_command(std::string_view command) noexcept
{
    return find_domain(domain_of(command));
}

bool answers(Service service, Domain const& domain) noexcept
{
    return domain.reach != Reach::one || domain.service == service;
}

} // namespace cm::admin
