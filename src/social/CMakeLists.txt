# SPDX-License-Identifier: MIT
# The social service, `cm social`: the people of the realms.
#   core     what is known of them and what becomes of what they say, realm by realm; no network
#   server   its links (Social), the service (SocialService)
add_library(cm_social_core STATIC core/Channels.cpp core/Chat.cpp core/Contacts.cpp core/Distributor.cpp core/GameData.cpp
    core/Names.cpp core/People.cpp core/Presence.cpp core/Realm.cpp)
add_library(cm::social_core ALIAS cm_social_core)
target_include_directories(cm_social_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_social_core PUBLIC cm::link PRIVATE cm_warnings)

add_library(cm_social STATIC server/Social.cpp server/SocialService.cpp)
add_library(cm::social ALIAS cm_social)
target_link_libraries(cm_social PUBLIC cm::admin cm::centre cm::log cm::social_core cm::supervise PRIVATE cm_warnings)

cm_add_test(cm_social_core_tests DOMAINS social LIBS cm::social_core
    SOURCES tests/Main.cpp tests/ChannelTests.cpp tests/ChatTests.cpp tests/DistributorTests.cpp tests/PeopleTests.cpp tests/PresenceTests.cpp)
