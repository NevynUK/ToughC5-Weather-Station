#
#   ESP-IDF project for the sensor simulator (Documentation/TestRunner.md).
#
#   Build with idf.py -C Tests/Simulator build, or for the emulator with
#   Tests/Runner/build_emulated.sh.
#
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

#
#   Build only the components main needs.
#
idf_build_set_property(MINIMAL_BUILD ON)

project(SensorSimulator)
