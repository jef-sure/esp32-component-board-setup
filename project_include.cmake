# The page of settings of a program, made C: called in the CMakeLists.txt of the component that has the page, after
# idf_component_register():
#
#     board_setup_form(settings.html)    # settings.c and settings.h: settings_t, settings_get(), settings_form
#
# The files are made in the build directory, compiled into the component, and made again when the page changes.
set(BOARD_SETUP_DIR "${COMPONENT_DIR}")

function(board_setup_form page)
    get_filename_component(source "${page}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
    get_filename_component(name "${source}" NAME_WE)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/board_setup_made")
    set(tool "${BOARD_SETUP_DIR}/tools/board_setup_form.py")
    idf_build_get_property(python PYTHON)
    file(MAKE_DIRECTORY "${out}")
    add_custom_command(OUTPUT "${out}/${name}.c" "${out}/${name}.h"
        COMMAND ${python} "${tool}" "${source}" "${out}" "${name}"
        DEPENDS "${source}" "${tool}"
        COMMENT "board-setup: ${page} made C, ${name}.c and ${name}.h"
        VERBATIM)
    target_sources(${COMPONENT_LIB} PRIVATE "${out}/${name}.c" "${out}/${name}.h")
    # public: the other components of the program that require the component of the page include the header too
    target_include_directories(${COMPONENT_LIB} PUBLIC "${out}")
endfunction()
