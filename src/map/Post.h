// SPDX-License-Identifier: MIT
// What a world asks the store about the mail (world/Mail.h), by its Keeper, and what it is answered.
#pragma once

#include <cm/link/msg/StoreMail.h>

#include <variant>

namespace cm::map
{

// What changes something: one at a time for each character, which neither gains nor loses anything else until it is answered. Its key and its party
// are the Keeper's to fill.
using PostAction = std::variant<link::msg::MailSend, link::msg::MailTakeItem, link::msg::MailTakeMoney, link::msg::MailRead, link::msg::MailReturn, link::msg::MailDelete>;

// What is only looked at. Its character and its epoch are the Keeper's too.
using PostQuestion = std::variant<link::msg::MailList, link::msg::MailPending, link::msg::ItemText>;
using PostAnswer = std::variant<std::monostate, link::msg::MailListReply, link::msg::MailSummary, link::msg::ItemTextReply>; // the first: the store does not say

} // namespace cm::map
