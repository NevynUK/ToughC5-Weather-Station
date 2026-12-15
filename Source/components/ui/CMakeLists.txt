idf_component_register(
    SRCS "Display.cpp" "Screens.cpp"
    INCLUDE_DIRS "include"
    REQUIRES board_toughc5 esp_lcd lvgl__lvgl
    PRIV_REQUIRES esp_driver_spi esp_app_format espressif__esp_lcd_ili9341 espressif__esp_lvgl_port
)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
