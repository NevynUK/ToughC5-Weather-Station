idf_component_register(
    SRCS "main.cpp" "Sensors.cpp" "SelfTest.cpp" "PowerTest.cpp" "DisplayDemo.cpp" "PulseCounter.cpp" "ReplayTest.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES board_toughc5 ui esp_driver_gpio esp_driver_i2c esp_driver_uart esp_driver_usb_serial_jtag esp_hal_gpio esp_timer esp-idf-lib__sht3x esp-idf-lib__bmp280 esp-idf-lib__tsl2591 esp-idf-lib__ads111x
)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
