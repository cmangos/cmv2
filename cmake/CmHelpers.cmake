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

# cm_add_test(<name> DOMAINS <domains...> SOURCES <files...> [LIBS <targets...>] [TIMEOUT <seconds>] [PARTS <count>] [SERVERS <seconds>]
# [SERVER_PARTS <count>] [DISK]): a test program, with Boost.Test (its headers only: one file defines BOOST_TEST_MODULE and includes
# <boost/test/included/unit_test.hpp>). The domains are its labels: ctest -L crypto
#   PARTS    the cases of a long one, in so many parts that run at the same time: <name>, <name>_2... (cm/test/Parts.h, which it includes)
#   SERVERS  again on MySQL and on PostgreSQL, with this limit: <name>_mysql, <name>_postgresql; SERVER_PARTS: in parts, <name>_2_mysql...
#            Skipped without the address of a server (CM_TEST_MYSQL, CM_TEST_POSTGRESQL)
#   DISK     something falls while it writes: to run with TMPDIR on a real disk, where a write takes its time (ctest -L disk). In memory, all
#            is written before the fall, and half of what is tested is never met. The others may have TMPDIR in memory: far shorter
function(cm_add_test name)
    if(NOT CM_TESTS)
        return()
    endif()
    cmake_parse_arguments(ARG "DISK" "TIMEOUT;PARTS;SERVERS;SERVER_PARTS" "DOMAINS;SOURCES;LIBS" ${ARGN})
    if(NOT ARG_DOMAINS)
        message(FATAL_ERROR "cm_add_test(${name}): DOMAINS is required")
    endif()
    if(ARG_DISK)
        list(APPEND ARG_DOMAINS disk)
    endif()
    if(NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 120)
    endif()
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CmBoost.cmake")
    add_executable(${name} ${ARG_SOURCES})
    cm_program(${name})
    target_link_libraries(${name} PRIVATE ${ARG_LIBS} cm::boost cm_test_support cm_warnings)
    cm_test_parts(${name} "" "${ARG_PARTS}" ${ARG_TIMEOUT} "${ARG_DOMAINS}" "")
    if(ARG_SERVERS)
        foreach(engine mysql postgresql)
            cm_test_parts(${name} _${engine} "${ARG_SERVER_PARTS}" ${ARG_SERVERS} "${ARG_DOMAINS}" CM_TEST_ENGINE=${engine})
        endforeach()
    endif()
endfunction()

function(cm_test_parts name suffix parts timeout labels environment)
    if(NOT parts)
        set(parts 1)
    endif()
    foreach(part RANGE 1 ${parts})
        set(test ${name}${suffix})
        set(variables ${environment})
        if(part GREATER 1)
            set(test ${name}_${part}${suffix})
        endif()
        if(parts GREATER 1)
            list(APPEND variables CM_TEST_PART=${part}/${parts})
        endif()
        add_test(NAME ${test} COMMAND ${name})
        set_tests_properties(${test} PROPERTIES TIMEOUT ${timeout} LABELS "${labels}" ENVIRONMENT "${variables}")
        if(suffix) # 77: no server given
            set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
        endif()
    endforeach()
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
