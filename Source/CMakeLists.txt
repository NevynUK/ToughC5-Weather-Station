#
#   ESP-IDF project for the weather station firmware (M5Stack ToughC5, ESP32-C5).
#
#   Build with ../build.sh, idf.py -C Source build, or from CLion / VSCode, which all share
#   Source/build.
#
cmake_minimum_required(VERSION 3.22)

#
#   Extra component directories (Source/components) are found by ESP-IDF automatically.
#
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(WeatherStation)
