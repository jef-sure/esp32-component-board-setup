# Runs the commands board_setup of Tcl on the computer:
#
#     idf.py set-target linux build && ./build/board_setup_tcl.elf && BOARD_SETUP_NO_FORM=1 ./build/board_setup_tcl.elf
#
# The second run starts the setup without a form. Each prints ok and exits with 0; a check that fails ends it with 1.
cmake_minimum_required(VERSION 3.19)
# the component this project lies in, taken by its directory, so its name in the build is the directory's
get_filename_component(BOARD_SETUP_COMPONENT_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(EXTRA_COMPONENT_DIRS "${BOARD_SETUP_COMPONENT_DIR}")
# main and what it requires: the computer has not every component of the chips
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(board_setup_tcl)
