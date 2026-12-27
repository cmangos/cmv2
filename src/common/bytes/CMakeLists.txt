# SPDX-License-Identifier: MIT
# Headers only.
add_library(cm_bytes INTERFACE)
add_library(cm::bytes ALIAS cm_bytes)
target_include_directories(cm_bytes INTERFACE include)
target_compile_features(cm_bytes INTERFACE cxx_std_23)

cm_add_test(cm_bytes_tests DOMAINS bytes SOURCES tests/BytesTests.cpp tests/FunctionTests.cpp LIBS cm::bytes)

cm_add_fuzzer(cm_bytes_fuzz_reader SOURCES fuzz/FuzzReader.cpp LIBS cm::bytes)
