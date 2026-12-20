# the component this project lies in, named by its directory; it brings DGX with it
get_filename_component(board_setup "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
get_filename_component(board_setup "${board_setup}" NAME)
idf_component_register(SRCS "main.c" PRIV_REQUIRES ${board_setup})
# the page of the tests on the computer, which has every kind of field
board_setup_form(../../host/sample.html)
# the checks, compiled with the program into the modules dgx_asset_test and dgx_asset_no_form
dgx_tcl_need(test.tcl)
dgx_tcl_need(no_form.tcl)
