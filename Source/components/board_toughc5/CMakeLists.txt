idf_component_register(
    SRCS "Board.cpp" "Touch.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c m5stack__m5pm1 m5stack__m5ioe1
    PRIV_REQUIRES esp-idf-lib__i2cdev
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
