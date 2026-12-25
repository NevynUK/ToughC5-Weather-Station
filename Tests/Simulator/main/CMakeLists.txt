idf_component_register(
    SRCS "main.cpp" "Console.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES sensors i2c_target pulses esp_driver_uart vfs
)

include(${CMAKE_CURRENT_LIST_DIR}/../../../Source/cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
