# The page of the tests on the computer, which has every kind of field, made C in a component of its own: main includes
# sample.h from here, as another component of a program includes the header of the page. The component that calls
# board_setup_form() has a source file of its own: one without any is an interface library, which takes no sources.
# The component of board-setup is named by its directory.
get_filename_component(board_setup "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
get_filename_component(board_setup "${board_setup}" NAME)
idf_component_register(SRCS "settings.c" REQUIRES ${board_setup})
board_setup_form(../../../host/sample.html)
