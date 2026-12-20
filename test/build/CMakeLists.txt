# Builds a program with board-setup for each way of the setup:
#
#     idf.py -B build-<chip>-<way> -DSDKCONFIG_DEFAULTS="sdkconfig.<way>" set-target <chip> build
#
# and with the commands board_setup of Tcl:
#
#     idf.py -B build-<chip>-<way>-tcl -DSDKCONFIG_DEFAULTS="sdkconfig.<way>;sdkconfig.tcl" set-target <chip> build
#
cmake_minimum_required(VERSION 3.16)
# the component this project lies in, taken by its directory, so its name in the build is the directory's
get_filename_component(BOARD_SETUP_COMPONENT_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(EXTRA_COMPONENT_DIRS "${BOARD_SETUP_COMPONENT_DIR}")
# the configuration of each build directory stays in it, so the builds do not share one
set(SDKCONFIG ${CMAKE_BINARY_DIR}/sdkconfig)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# a lock of each build directory: the manifest of the component has a rule by the way of the setup, which the
# component manager solves again only for a lock it has not seen
idf_build_set_property(DEPENDENCIES_LOCK ${CMAKE_BINARY_DIR}/dependencies.lock)
project(board_setup_build)
