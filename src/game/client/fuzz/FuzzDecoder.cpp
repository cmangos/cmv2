// SPDX-License-Identifier: MIT
// The world connection's framing, as the server reads a client (and a test's client the server): the input is the
// stream, delivered in reads whose sizes it chooses (its first bytes), with or without the header encryption (a key
// from the input). Whatever the bytes, the decoder never reads past what it was given, a body view lies inside its
// buffer and within the bound, and an error ends it.
#include "game/client/Version.h"
#include "game/client/crypt/HeaderCrypt.h"
#include "game/client/packets/Frame.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// The header encryption is that of the process's version (2.4.3's: the server's first one).
extern "C" int LLVMFuzzerInitialize(int*, char***)
{
    return cm::client::set_version(cm::client::Expansion::tbc) ? 0 : 1;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if (size < 2)
        return 0;
    auto const from = (data[0] & 1) != 0 ? cm::client::Sender::client : cm::client::Sender::server;
    bool const encrypted = (data[0] & 2) != 0;
    std::size_t const max_body = (data[0] & 4) != 0 ? 64 : 0x10000;
    std::size_t const step = std::size_t{data[1]} + 1;
    std::span<const std::uint8_t> rest{data + 2, size - 2};
    std::optional<cm::client::HeaderCrypt> crypt;
    if (encrypted)
    {
        if (rest.size() < 40)
            return 0;
        auto made = cm::client::HeaderCrypt::make(rest.first(40));
        if (!made)
            return 0;
        crypt = std::move(*made);
        rest = rest.subspan(40);
    }
    cm::client::Decoder decoder{from, max_body};
    if (crypt)
        decoder.set_crypt(&*crypt);
    std::size_t sink = 0;
    for (std::size_t at = 0; at < rest.size();)
    {
        auto const read = std::min(step, rest.size() - at);
        decoder.feed(rest.subspan(at, read));
        at += read;
        for (;;)
        {
            auto const packet = decoder.next_view();
            if (!packet)
                return 0; // the connection is dropped
            if (!*packet)
                break;
            if ((*packet)->body.size() > max_body)
                __builtin_trap();
            for (auto const byte : (*packet)->body)
                sink += byte; // read every byte of the view (AddressSanitizer)
        }
        if (decoder.pending() > rest.size())
            __builtin_trap();
    }
    return sink == static_cast<std::size_t>(-1) ? 1 : 0;
}
