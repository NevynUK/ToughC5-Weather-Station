idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES board_toughc5 esp_driver_i2c esp-idf-lib__sht3x
)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
