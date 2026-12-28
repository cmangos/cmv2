# SPDX-License-Identifier: MIT
# The commands of `cm` (cm status, cm stop, cm service restart login, cm log follow store...): which service answers, the words
# turned into a request, the answer shown to people.
add_library(cm_cli STATIC Cli.cpp Log.cpp LogFollow.cpp Render.cpp Status.cpp Table.cpp Terminal.cpp)
add_library(cm::cli ALIAS cm_cli)
target_include_directories(cm_cli PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(cm_cli PUBLIC cxx_std_23)
target_link_libraries(cm_cli PUBLIC cm::admin cm::bytes PRIVATE cm::link cm::log cm::paths cm::supervise cm_warnings)

cm_add_test(cm_cli_table_tests DOMAINS cli SOURCES tests/TableTests.cpp LIBS cm::cli)
cm_add_test(cm_cli_tests DOMAINS cli SOURCES tests/CliTests.cpp LIBS cm::cli cm::paths)

cm_add_fuzzer(cm_cli_fuzz_table SOURCES fuzz/FuzzTable.cpp LIBS cm::cli)
