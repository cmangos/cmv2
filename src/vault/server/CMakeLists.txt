# SPDX-License-Identifier: MIT
# The store service: the databases of the realms, and what is asked of them.
add_library(cm_vault_server STATIC Bases.cpp LoginDoor.cpp VaultService.cpp)
add_library(cm::vault_server ALIAS cm_vault_server)
target_include_directories(cm_vault_server PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_vault_server PUBLIC cm::admin cm::centre cm::link cm::log cm::store cm::supervise cm::vault_api cm::vault_db PRIVATE cm::paths cm_warnings)

cm_add_test(cm_vault_bases_tests DOMAINS vault SOURCES tests/BasesTests.cpp TIMEOUT 200 LIBS cm::vault_server)
cm_add_test(cm_vault_service_tests DOMAINS vault SOURCES tests/ServiceTests.cpp TIMEOUT 200 LIBS cm::vault_server)
