// SPDX-License-Identifier: MIT
// What every message header brings along: the message model (Message.h), the limits (Limits.h), the control family
// (msg/Control.h: handshake, heartbeat, goodbye, errors, acknowledgements) and the supervision family
// (msg/Supervision.h, 0x01xx: nodes, processes).
//
// Adding a message is mechanical:
//   1. a struct in `msg`, in its family's header (msg/<Family>.h), with `static constexpr Opcode opcode` (in its
//      domain's range), `static constexpr MessageClass message_class`, `using Reply = ...`
//      for a request (the reply is a payload struct of its own, without opcode: it travels with the request's opcode,
//      priority and the reply flag), its fields, `fields()` (see Codec.h) and a defaulted operator==;
//   2. the struct (and its reply and records) in its family's TypeList; a new family adds its list to Registry.h,
//      which the round-trip tests, the opcode checks, the names and the fuzzer walk.
// A notification is a struct with an opcode and no Reply. Every string and list has a limit (namespace limits).
// Any change to a message's fields, bounds or values is a new protocol version (Version.h): no peer of another
// version ever reads it.
#pragma once

#include <cm/link/Codec.h>
#include <cm/link/Error.h>
#include <cm/link/Keys.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Version.h>
#include <cm/link/msg/Control.h>
#include <cm/link/msg/Supervision.h>

#include <concepts>
#include <cstdint>
#include <string>
#include <vector>
