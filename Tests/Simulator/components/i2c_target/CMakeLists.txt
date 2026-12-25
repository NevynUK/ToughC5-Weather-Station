idf_component_register(
    SRCS "BitMachine.cpp" "LinkProtocol.cpp" "SoftwareTarget.cpp" "LinkTarget.cpp"
    INCLUDE_DIRS "include"
    REQUIRES sensors esp_driver_gpio esp_driver_uart
    PRIV_REQUIRES esp_timer esp_hal_gpio
    LDFRAGMENTS "linker.lf"
)

include(${CMAKE_CURRENT_LIST_DIR}/../../../../Source/cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
