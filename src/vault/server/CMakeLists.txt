# SPDX-License-Identifier: MIT
# The store service: the databases of the realms, and what is asked of them.
add_library(cm_vault_server STATIC Bases.cpp Door.cpp Eraser.cpp Goods.cpp Holders.cpp Kept.cpp Maps.cpp RuleKeeper.cpp Screens.cpp Social.cpp Tickets.cpp VaultService.cpp)
add_library(cm::vault_server ALIAS cm_vault_server)
target_include_directories(cm_vault_server PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_vault_server PUBLIC cm::admin cm::centre cm::link cm::log cm::store cm::supervise cm::vault_api cm::vault_db PRIVATE cm::paths cm::rules_game cm_warnings)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU") # GCC 14 sees a false overflow where a small answer is encoded into an empty vector
    set_source_files_properties(Goods.cpp PROPERTIES COMPILE_OPTIONS -Wno-stringop-overflow)
endif()

cm_add_test(cm_vault_bases_tests DOMAINS vault SOURCES tests/BasesTests.cpp TIMEOUT 200 LIBS cm::vault_server)
cm_add_test(cm_vault_service_tests DOMAINS vault SOURCES tests/ServiceTests.cpp TIMEOUT 200 LIBS cm::vault_server cm::link_testing)
# The characters while they are played.
cm_add_test(cm_vault_play_tests DOMAINS vault SOURCES tests/PlayTests.cpp TIMEOUT 200 LIBS cm::vault_server cm::link_testing)
# Real processes, killed at any moment.
if(CM_TESTS)
    add_executable(cm_vault_program tests/Program.cpp)
    cm_program(cm_vault_program)
    target_link_libraries(cm_vault_program PRIVATE cm::vault_server cm_test_support cm_warnings)
endif()
cm_add_test(cm_vault_kill_tests DOMAINS vault SOURCES tests/KillTests.cpp TIMEOUT 200 LIBS cm::vault_server cm::link_testing)
cm_add_test(cm_vault_social_kill_tests DOMAINS vault SOURCES tests/SocialKillTests.cpp TIMEOUT 200 LIBS cm::vault_server cm::link_testing)
foreach(killer cm_vault_kill_tests cm_vault_social_kill_tests)
    if(TARGET ${killer})
        add_dependencies(${killer} cm_vault_program)
        target_compile_definitions(${killer} PRIVATE CM_VAULT_PROGRAM="$<TARGET_FILE:cm_vault_program>")
        foreach(engine mysql postgresql) # skipped without the address of a server
            add_test(NAME ${killer}_${engine} COMMAND ${killer})
            set_tests_properties(${killer}_${engine} PROPERTIES TIMEOUT 300 LABELS vault SKIP_RETURN_CODE 77
                ENVIRONMENT CM_TEST_ENGINE=${engine})
        endforeach()
    endif()
endforeach()
