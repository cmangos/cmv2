# SPDX-License-Identifier: MIT
# The generator of the rows of a character on the link (gen.py). What it makes is committed: building needs no Python, its tests
# do. The rows themselves: cm_link_row_tests.
if(NOT CM_TESTS)
    return()
endif()
find_package(Python3 3.11 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
    message(STATUS "python3 not found: the tests of schemagen do not run")
    return()
endif()
foreach(test IN ITEMS "generated gen.py --check" "model test_model.py" "rows test_rowgen.py")
    separate_arguments(test)
    list(POP_FRONT test name script)
    add_test(NAME schemagen_${name} COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/${script}" ${test})
    set_tests_properties(schemagen_${name} PROPERTIES TIMEOUT 60 LABELS link)
endforeach()
