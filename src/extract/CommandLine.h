// SPDX-License-Identifier: MIT
// What cm_extract is asked on its command line.
#pragma once

#include "extract/Extract.h"

#include <span>
#include <string>
#include <variant>

namespace cm::extract
{

struct Answer // said at once, nothing to do
{
    std::string text;
    bool is_error = false;
};

// `options.out` is left empty when it is not given.
using Asked = std::variant<Answer, ExtractOptions>;
[[nodiscard]] Asked parse(std::span<std::string const> arguments, std::span<const Part> all);

// What was done, to be shown: a line for each part, then what lacked, each thing once.
[[nodiscard]] std::string report(std::span<const PartDone> done);

} // namespace cm::extract
