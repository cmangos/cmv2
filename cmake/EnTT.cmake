# SPDX-License-Identifier: MIT
# EnTT::EnTT (MIT, headers only): what holds the entities of a map. One published release, its archive checked by its hash.
include_guard(GLOBAL)

include(FetchContent)
FetchContent_Declare(entt
    URL https://github.com/skypjack/entt/archive/refs/tags/v3.16.0.tar.gz
    URL_HASH SHA256=7d7b4037b737992342049ffab14f22fa10243e01664f8c3a0657aa247ac52f71
    DOWNLOAD_EXTRACT_TIMESTAMP OFF
    SYSTEM)
FetchContent_MakeAvailable(entt)
