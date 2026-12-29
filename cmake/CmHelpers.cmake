# SPDX-License-Identifier: MIT
# For every part of the project: warnings, tests, fuzzers.
include_guard(GLOBAL)

# Warnings for our own code.
add_library(cm_warnings INTERFACE)
if(MSVC)
    target_compile_options(cm_warnings INTERFACE /W4 /permissive- /utf-8 /bigobj)
    target_compile_definitions(cm_warnings INTERFACE _CRT_SECURE_NO_WARNINGS) # std::getenv, std::localtime
else()
    target_compile_options(cm_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor
        -Wold-style-cast -Wcast-align -Wimplicit-fallthrough)
endif()
# Errors for us only: a newer compiler must not stop those who just build a server.
option(CM_WARNINGS_AS_ERRORS "Warnings are errors" OFF)
if(CM_WARNINGS_AS_ERRORS)
    target_compile_options(cm_warnings INTERFACE $<IF:$<BOOL:${MSVC}>,/WX,-Werror>)
endif()

# What every test may include: cm/test/TempDir.h...
add_library(cm_test_support INTERFACE)
target_include_directories(cm_test_support INTERFACE "${CMAKE_CURRENT_LIST_DIR}/../tests/include")

# A program whose texts are UTF-8 on Windows too (utf8.manifest).
function(cm_program name)
    if(WIN32)
        target_sources(${name} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/utf8.manifest")
    endif()
endfunction()

# cm_add_test(<name> DOMAINS <domains...> SOURCES <files...> [LIBS <targets...>] [TIMEOUT <seconds>]): a test program, with
# Boost.Test (its headers only: one file defines BOOST_TEST_MODULE and includes <boost/test/included/unit_test.hpp>). The
# domains are its labels: ctest -L crypto
function(cm_add_test name)
    if(NOT CM_TESTS)
        return()
    endif()
    cmake_parse_arguments(ARG "" "TIMEOUT" "DOMAINS;SOURCES;LIBS" ${ARGN})
    if(NOT ARG_DOMAINS)
        message(FATAL_ERROR "cm_add_test(${name}): DOMAINS is required")
    endif()
    if(NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 120)
    endif()
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CmBoost.cmake")
    add_executable(${name} ${ARG_SOURCES})
    cm_program(${name})
    target_link_libraries(${name} PRIVATE ${ARG_LIBS} cm::boost cm_test_support cm_warnings)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT ${ARG_TIMEOUT} LABELS "${ARG_DOMAINS}")
endfunction()

# cm_add_fuzzer(<name> SOURCES <files...> [LIBS <targets...>]): only with CM_FUZZ (Clang, libFuzzer).
function(cm_add_fuzzer name)
    if(NOT CM_FUZZ)
        return()
    endif()
    cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE ${ARG_LIBS} cm_warnings)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()
