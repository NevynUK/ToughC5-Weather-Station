idf_component_register(
    SRCS "ReedSwitch.cpp" "PulseOutputs.cpp" "PulseTrack.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio esp_driver_gptimer
    LDFRAGMENTS "linker.lf"
)

include(${CMAKE_CURRENT_LIST_DIR}/../../../../Source/cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
