# SPDX-License-Identifier: MIT
# cm_embed(<out.cpp> <namespace> <file>...): each file as bytes in the program, `extern const std::string_view <its name without its end>`.
# Written again when one of them changes.
function(cm_embed out namespace)
    set(text "// Made by CmEmbed.cmake: do not edit.\n#include <string_view>\nnamespace ${namespace}\n{\n")
    foreach(file IN LISTS ARGN)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
        get_filename_component(name "${file}" NAME_WE)
        file(READ "${file}" hex HEX)
        string(LENGTH "${hex}" digits)
        math(EXPR size "${digits} / 2")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
        string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" bytes "${bytes}")
        string(APPEND text "static constexpr char ${name}_bytes[] = {\n${bytes}0};\n"
            "extern const std::string_view ${name};\nconst std::string_view ${name}{${name}_bytes, ${size}};\n")
    endforeach()
    string(APPEND text "}\n")
    file(CONFIGURE OUTPUT "${out}" CONTENT "${text}" @ONLY)
endfunction()
