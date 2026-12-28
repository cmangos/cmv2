// SPDX-License-Identifier: MIT
#include "game/client/packets/CharCreate.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

cm::expected<CharCreate, std::string> read_char_create(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    CharCreate create;
    create.name = std::string{r.cstring(max_char_create_name)};
    create.race = r.u8();
    create.class_id = r.u8();
    create.gender = r.u8();
    create.skin = r.u8();
    create.face = r.u8();
    create.hair_style = r.u8();
    create.hair_colour = r.u8();
    create.facial_hair = r.u8();
    create.outfit = r.u8();
    if (!r.ok())
        return cm::unexpected(std::string{r.error() == bytes::ReadError::too_long ? "CMSG_CHAR_CREATE: a name too long"
                                                                                  : "CMSG_CHAR_CREATE: too short"});
    if (!r.at_end())
        return cm::unexpected(std::string{"CMSG_CHAR_CREATE: bytes left"});
    return create;
}

std::vector<std::uint8_t> write(CharCreate const& create)
{
    bytes::Writer w{create.name.size() + 10};
    w.cstring(create.name);
    w.u8(create.race);
    w.u8(create.class_id);
    w.u8(create.gender);
    w.u8(create.skin);
    w.u8(create.face);
    w.u8(create.hair_style);
    w.u8(create.hair_colour);
    w.u8(create.facial_hair);
    w.u8(create.outfit);
    return std::move(w).take();
}

cm::expected<std::uint64_t, std::string> read_char_delete(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_CHAR_DELETE: not one u64"});
    return guid;
}

std::vector<std::uint8_t> write_char_delete(std::uint64_t guid)
{
    bytes::Writer w{8};
    w.u64(guid);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_char_result(ResponseCode code)
{
    auto const number = wire(code);
    if (!number)
        return cm::unexpected(std::string{to_string(code)} + " is not in this version");
    return std::vector<std::uint8_t>{*number};
}

cm::expected<ResponseCode, std::string> read_char_result(std::span<const std::uint8_t> body)
{
    if (body.size() != 1)
        return cm::unexpected(std::string{"a character result: not one u8"});
    auto const code = find_response_code(body[0]);
    if (!code)
        return cm::unexpected("a character result: unknown code " + std::to_string(body[0]));
    return *code;
}

} // namespace cm::client
