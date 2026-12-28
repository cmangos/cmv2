// SPDX-License-Identifier: MIT
#include "game/client/packets/AccountData.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <openssl/evp.h>
#include <zlib.h>

#include <algorithm>

namespace cm::client
{

namespace
{

cm::expected<void, std::string> by_digest()
{
    if (since(Expansion::wotlk))
        return cm::unexpected(std::string{"this version's account data are known by their times"});
    return {};
}

cm::expected<AccountData, std::string> read_update(std::span<const std::uint8_t> body, bool given)
{
    bool const wotlk = since(Expansion::wotlk);
    bytes::Reader r{body};
    AccountData out;
    if (wotlk && given)
        out.owner = r.u64();
    auto const slot = r.u32();
    if (wotlk)
        out.time = r.u32();
    out.size = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"UPDATE_ACCOUNT_DATA: too short"});
    if (slot >= account_data_slots)
        return cm::unexpected("UPDATE_ACCOUNT_DATA: slot " + std::to_string(slot));
    out.slot = static_cast<std::uint8_t>(slot);
    auto const data = r.bytes(r.remaining());
    out.data.assign(data.begin(), data.end());
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_update(AccountData const& data, bool given)
{
    if (data.slot >= account_data_slots)
        return cm::unexpected("UPDATE_ACCOUNT_DATA: slot " + std::to_string(data.slot)); // the client's memory after its slots
    bool const wotlk = since(Expansion::wotlk);
    bytes::Writer w{20 + data.data.size()};
    if (wotlk && given)
        w.u64(data.owner);
    w.u32(data.slot);
    if (wotlk)
        w.u32(data.time);
    w.u32(data.size);
    w.bytes(data.data);
    return std::move(w).take();
}

std::vector<std::uint8_t> u32_only(std::uint32_t value)
{
    bytes::Writer w{4};
    w.u32(value);
    return std::move(w).take();
}

} // namespace

cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times(AccountDataDigests const& digests)
{
    if (auto here = by_digest(); !here)
        return cm::unexpected("SMSG_ACCOUNT_DATA_TIMES: " + here.error());
    bytes::Writer w{16 * account_data_slots};
    for (auto const& digest : digests)
        w.bytes(digest);
    return std::move(w).take();
}

cm::expected<AccountDataDigests, std::string> read_account_data_times(std::span<const std::uint8_t> body)
{
    if (auto here = by_digest(); !here)
        return cm::unexpected("SMSG_ACCOUNT_DATA_TIMES: " + here.error());
    if (body.size() != 16 * account_data_slots)
        return cm::unexpected(std::string{"SMSG_ACCOUNT_DATA_TIMES: not 128 bytes"});
    AccountDataDigests digests{};
    for (std::size_t slot = 0; slot < digests.size(); ++slot)
        std::ranges::copy(body.subspan(16 * slot, 16), digests[slot].begin());
    return digests;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times(AccountDataTimes const& times)
{
    if (before(Expansion::wotlk))
        return cm::unexpected(std::string{"SMSG_ACCOUNT_DATA_TIMES: this version's account data are known by digest"});
    bytes::Writer w{9 + 4 * account_data_slots};
    w.u32(times.now);
    w.u8(1);
    w.u32(times.slots & (account_slots_mask | character_slots_mask));
    for (std::size_t slot = 0; slot < times.times.size(); ++slot)
        if ((times.slots >> slot & 1U) != 0)
            w.u32(times.times[slot]);
    return std::move(w).take();
}

cm::expected<AccountDataTimes, std::string> read_account_data_slot_times(std::span<const std::uint8_t> body)
{
    if (before(Expansion::wotlk))
        return cm::unexpected(std::string{"SMSG_ACCOUNT_DATA_TIMES: this version's account data are known by digest"});
    bytes::Reader r{body};
    AccountDataTimes out;
    out.now = r.u32();
    r.u8();
    out.slots = r.u32();
    for (std::size_t slot = 0; slot < out.times.size(); ++slot)
        if ((out.slots >> slot & 1U) != 0)
            out.times[slot] = r.u32();
    if (!r.ok() || !r.at_end() || (out.slots >> account_data_slots) != 0)
        return cm::unexpected(std::string{"SMSG_ACCOUNT_DATA_TIMES: not a time for each of its slots"});
    return out;
}

cm::expected<AccountData, std::string> read_account_data(std::span<const std::uint8_t> body)
{
    return read_update(body, false);
}

cm::expected<AccountData, std::string> read_account_data_given(std::span<const std::uint8_t> body)
{
    return read_update(body, true);
}

cm::expected<std::vector<std::uint8_t>, std::string> write_account_data(AccountData const& data)
{
    return write_update(data, true);
}

cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_sent(AccountData const& data)
{
    return write_update(data, false);
}

std::vector<std::uint8_t> write_account_data_complete(std::uint8_t slot)
{
    bytes::Writer w{8};
    w.u32(slot);
    w.u32(0);
    return std::move(w).take();
}

cm::expected<AccountDataDigest, std::string> digest_of(AccountData const& data)
{
    if (data.size == 0 || data.size > max_account_data)
        return cm::unexpected("account data of " + std::to_string(data.size) + " bytes");
    std::vector<std::uint8_t> text(data.size);
    uLongf length = data.size;
    if (::uncompress(text.data(), &length, data.data.data(), static_cast<uLong>(data.data.size())) != Z_OK ||
        length != data.size)
        return cm::unexpected(std::string{"account data: not zlib, or not of its size"});
    AccountDataDigest digest{};
    unsigned int written = 0;
    if (EVP_Digest(text.data(), text.size(), digest.data(), &written, EVP_md5(), nullptr) != 1 ||
        written != digest.size())
        return cm::unexpected(std::string{"MD5: no digest"});
    return digest;
}

cm::expected<AccountData, std::string> pack_account_data(std::uint8_t slot, std::string_view text)
{
    AccountData out;
    out.slot = slot;
    out.size = static_cast<std::uint32_t>(text.size());
    out.data.resize(::compressBound(static_cast<uLong>(text.size())));
    auto length = static_cast<uLongf>(out.data.size());
    if (::compress2(out.data.data(), &length, reinterpret_cast<Bytef const*>(text.data()),
                    static_cast<uLong>(text.size()), 1) != Z_OK)
        return cm::unexpected(std::string{"zlib: compress failed"});
    out.data.resize(length);
    return out;
}

cm::expected<std::uint8_t, std::string> read_request_account_data(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const slot = r.u32();
    if (!r.ok() || !r.at_end() || slot >= account_data_slots)
        return cm::unexpected(std::string{"CMSG_REQUEST_ACCOUNT_DATA: not one slot"});
    return static_cast<std::uint8_t>(slot);
}

std::vector<std::uint8_t> write_request_account_data(std::uint8_t slot)
{
    return u32_only(slot);
}

cm::expected<std::uint32_t, std::string> read_tutorial_flag(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const tutorial = r.u32();
    if (!r.ok() || !r.at_end() || tutorial >= 8 * tutorial_bytes)
        return cm::unexpected(std::string{"CMSG_TUTORIAL_FLAG: not one tutorial"});
    return tutorial;
}

std::vector<std::uint8_t> write_tutorial_flag(std::uint32_t tutorial)
{
    return u32_only(tutorial);
}

} // namespace cm::client
