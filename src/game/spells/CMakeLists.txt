# SPDX-License-Identifier: MIT
# What a spell comes to for who casts it, and whether it may be cast: tables and numbers in, an answer out. No world, no
# database, no network, no clock: what comes from elsewhere is given.
#   Attributes.h    the bits of a spell that count, by name
#   CastResult.h    why one is refused, as each version's client numbers it
#   Modifiers.h     what talents and sets change of the spells of a class
#   ClassMasks.h    which spells they change
#   Formulas.h      time, duration, recovery, cost, range, radius, amounts
#   Charges.h       which auras with charges a cast used up
#   Cooldowns.h     what one who casts still has to wait for
#   Diminishing.h   what holds a unit less and less when it comes back soon
#   Immunities.h    what the auras of someone keep away, let through, take away
#   Targets.h       whom a spell is for
#   Allies.h        which of a group, when it is for several
#   Enemies.h       which enemies, when it is for several; and whom it jumps to
#   Stacking.h      which auras go together on someone, and which one gives way
#   Companions.h    what comes with a spell that no row ties to it, from data/companions.txt
#   Checks.h        all that may stand in the way, in order
#   ProcTable.h     what each aura listens for, from the client's rows and data/procs.txt
#   Procs.h         what an event sets off among the auras of a unit
include("${PROJECT_SOURCE_DIR}/cmake/CmEmbed.cmake")
cm_embed("${CMAKE_CURRENT_BINARY_DIR}/Texts.cpp" cm::spells::text "${PROJECT_SOURCE_DIR}/data/companions.txt" "${PROJECT_SOURCE_DIR}/data/exclusive_auras.txt" "${PROJECT_SOURCE_DIR}/data/procs.txt")
add_library(cm_game_spells STATIC Allies.cpp Charges.cpp Checks.cpp ClassMasks.cpp Companions.cpp Cooldowns.cpp Diminishing.cpp Enemies.cpp Formulas.cpp Immunities.cpp Modifiers.cpp Procs.cpp ProcTable.cpp Stacking.cpp Targets.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/Texts.cpp")
add_library(cm::game_spells ALIAS cm_game_spells)
target_include_directories(cm_game_spells PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_game_spells PUBLIC cm::gamedata cm::link PRIVATE cm_warnings)
target_compile_features(cm_game_spells PUBLIC cxx_std_23)

# On rows written here; on the real client's too if CM_REAL_CLIENT_DATA says where they are.
cm_add_test(cm_game_spells_tests DOMAINS spells game
    SOURCES tests/AlliesTests.cpp tests/ChargesTests.cpp tests/ChecksTests.cpp tests/ClassMasksTests.cpp tests/CompanionsTests.cpp tests/CooldownsTests.cpp tests/DiminishingTests.cpp tests/EnemiesTests.cpp tests/FormulasTests.cpp tests/ImmunitiesTests.cpp tests/Main.cpp tests/ModifiersTests.cpp tests/ProcsTests.cpp tests/ProcTableTests.cpp tests/RealSpellsTests.cpp tests/StackingTests.cpp tests/TargetsTests.cpp
    LIBS cm::game_spells cm::game_talents cm::extract_manifest cm::paths)
