# SPDX-License-Identifier: MIT
# The client on the disk: its archives (Mpq), which one of the three it is and what is in it (ClientFiles).
add_library(cm_extract_client STATIC ClientFiles.cpp Mpq.cpp Table.cpp)
add_library(cm::extract_client ALIAS cm_extract_client)
target_include_directories(cm_extract_client PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(cm_extract_client PUBLIC cm::bytes cm::link PRIVATE cm::bzip2 cm::paths cm::zlib cm_warnings)
target_compile_features(cm_extract_client PUBLIC cxx_std_23)

cm_add_test(cm_extract_client_tests DOMAINS extract SOURCES tests/Main.cpp tests/ClientTests.cpp tests/MpqTests.cpp
    LIBS cm::extract_client cm::bzip2 cm::zlib)
cm_add_fuzzer(cm_extract_fuzz_mpq SOURCES fuzz/FuzzMpq.cpp LIBS cm::extract_client)
