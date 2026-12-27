// SPDX-License-Identifier: MIT
// Decodes the input as one of a character's rows (msg/gen/: a row, a key, an image, a difference, an item with its
// children) or one of the messages that carry them (0x1007-0x1009, 0x1103-0x1104), chosen by the first byte.
// Whatever the bytes:
//   - no read out of bounds (AddressSanitizer), no undefined behaviour (UBSan);
//   - what decodes is canonical: encoding it again gives exactly the input, and decoding that gives the same value;
//   - the checks against each version (gen::check) run on what decodes without fault.
#include <cm/link/msg/StoreMap.h>
#include <cm/link/msg/gen/CharacterRows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace
{

using Check = void (*)(std::span<const std::uint8_t>);
namespace msg = cm::link::msg;

template <class T>
void check_versions(T const& value)
{
    if constexpr (requires { msg::gen::check(value, cm::link::Expansion::tbc); })
        for (auto const expansion : {cm::link::Expansion::classic, cm::link::Expansion::tbc, cm::link::Expansion::wotlk})
            (void)msg::gen::check(value, expansion);
    else if constexpr (requires { msg::check(value, cm::link::Expansion::tbc); })
        for (auto const expansion : {cm::link::Expansion::classic, cm::link::Expansion::tbc, cm::link::Expansion::wotlk})
            (void)msg::check(value, expansion);
}

template <class T>
void check_payload(std::span<const std::uint8_t> payload)
{
    auto const decoded = cm::link::decode<T>(payload);
    if (!decoded)
        return;
    auto const encoded = cm::link::encode(*decoded);
    if (!encoded || !std::equal(encoded->begin(), encoded->end(), payload.begin(), payload.end()))
        __builtin_trap();
    auto const again = cm::link::decode<T>(*encoded);
    if (!again || !(*again == *decoded))
        __builtin_trap();
    check_versions(*decoded);
}

template <class... T>
constexpr auto checks_of(cm::link::TypeList<T...>)
{
    return std::array<Check, sizeof...(T)>{&check_payload<T>...};
}

using Payloads = decltype(cm::link::concat_lists(msg::gen::RowPayloads{},
    cm::link::TypeList<msg::PendingOrder, msg::CharacterImage, msg::Difference, msg::CharacterImageReply,
        msg::LoadCharacter, msg::Handover, msg::CharacterRefusedResult, msg::CharacterRefused, msg::CharacterWrite,
        msg::WriteEntry, msg::CharacterWrites>{}));
constexpr auto checks = checks_of(Payloads{});

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    static_assert(checks.size() <= 256, "one byte selects the check");
    if (size == 0)
        return 0;
    checks[data[0] % checks.size()](std::span<const std::uint8_t>{data + 1, size - 1});
    return 0;
}
