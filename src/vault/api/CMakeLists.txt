# SPDX-License-Identifier: MIT
# The commands of the store service.
add_library(cm_vault_api STATIC Commands.cpp)
add_library(cm::vault_api ALIAS cm_vault_api)
target_include_directories(cm_vault_api PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_vault_api PUBLIC cm::admin cm::vault_db PRIVATE cm_warnings)
