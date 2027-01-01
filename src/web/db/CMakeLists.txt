# SPDX-License-Identifier: MIT
# The accounts of the administration page, and the settings of its service.
add_library(cm_web_db STATIC Accounts.cpp Database.cpp Passwords.cpp)
add_library(cm::web_db ALIAS cm_web_db)
target_include_directories(cm_web_db PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_web_db PUBLIC cxx_std_23)
target_link_libraries(cm_web_db PUBLIC cm::bytes cm::crypto cm::store PRIVATE cm_warnings)

cm_add_test(cm_web_db_tests DOMAINS web SERVERS 300 SOURCES tests/AccountTests.cpp LIBS cm::web_db)
