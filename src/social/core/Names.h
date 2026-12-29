// SPDX-License-Identifier: MIT
// Names of characters and channels as they are looked for: by their key, every letter in lower case ("Maria", "MARIA" and "maria" are
// one name). The letters that have two cases are those of cm/link/Text.h, the same for every service.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace cm::social
{

// The key of a name. Text that is not valid UTF-8 keeps its bytes.
[[nodiscard]] std::string name_key(std::string_view name);

// The name as a client shows it: its first letter in upper case, the others in lower case.
[[nodiscard]] std::string normalise_name(std::string_view name);

// `text` cut to its first `characters` code points (valid UTF-8 in, valid UTF-8 out).
[[nodiscard]] std::string clip_characters(std::string_view text, std::size_t characters);

} // namespace cm::social
