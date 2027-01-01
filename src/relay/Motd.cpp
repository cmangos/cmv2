// SPDX-License-Identifier: MIT
#include "relay/Motd.h"

#include "game/client/Languages.h"
#include "game/client/Version.h"
#include "game/client/packets/People.h"

#include <utility>

namespace cm::relay
{

using client::Opcode;

client::Opcode before_motd() noexcept
{
    return client::since(link::Expansion::tbc) ? Opcode::SMSG_FEATURE_SYSTEM_STATUS : Opcode::SMSG_IGNORE_LIST;
}

std::vector<client::ChatPacket> motd_packets(std::string_view text)
{
    std::vector<client::ChatPacket> out;
    auto const lines = client::motd_lines(text);
    if (lines.empty())
        return out;
    if (client::since(link::Expansion::tbc))
    {
        out.push_back({Opcode::SMSG_MOTD, client::write_motd(lines)});
        return out;
    }
    for (auto const& line : lines)
    {
        client::ChatLine said;
        said.type = client::ChatType::CHAT_MSG_SYSTEM;
        said.language = client::language_universal;
        said.text = line;
        if (auto packet = client::write_chat_line(said))
            out.push_back(std::move(*packet));
    }
    return out;
}

} // namespace cm::relay
