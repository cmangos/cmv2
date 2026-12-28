// SPDX-License-Identifier: MIT
#include "CloseWatch.h"

namespace cm::centre
{

// NOLINTNEXTLINE(performance-unnecessary-value-param): Windows keeps them
CloseWatch::CloseWatch(std::function<void()> /*on_close*/, std::function<void()> /*on_urgent*/) {}
CloseWatch::~CloseWatch() = default; // NOLINT(performance-trivially-destructible): on Windows it does something

} // namespace cm::centre
