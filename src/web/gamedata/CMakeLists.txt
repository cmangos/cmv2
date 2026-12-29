# SPDX-License-Identifier: MIT
# What the page shows of the game, from the files cm_extract made of the user's client: the questions (GameData), and the text of a
# spell with its numbers in it (SpellText).
add_library(cm_web_gamedata STATIC GameData.cpp SpellText.cpp)
add_library(cm::web_gamedata ALIAS cm_web_gamedata)
target_include_directories(cm_web_gamedata PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_web_gamedata PUBLIC cxx_std_23)
target_link_libraries(cm_web_gamedata PUBLIC cm::admin cm::bytes cm::link PRIVATE cm::extract_manifest cm::gamedata cm::paths cm::store cm_warnings)

# On databases cm_extract makes, with rows invented here; on the real one too if CM_REAL_CLIENT_DATA says where.
cm_add_test(cm_web_gamedata_tests DOMAINS web SOURCES tests/GameDataTests.cpp tests/SpellTextTests.cpp TIMEOUT 300
    LIBS cm::web_gamedata cm::extract_db cm::extract_manifest cm::gamedata cm::link cm::paths cm::store cm::bzip2 cm::zlib)
if(TARGET cm_web_gamedata_tests)
    target_compile_definitions(cm_web_gamedata_tests PRIVATE CM_PAGE_TYPES="${PROJECT_SOURCE_DIR}/web/src/realms/types.ts")
endif()
