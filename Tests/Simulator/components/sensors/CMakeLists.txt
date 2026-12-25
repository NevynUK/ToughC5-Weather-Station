idf_component_register(
    SRCS "SensorBus.cpp" "Sht31Model.cpp" "Bme280Model.cpp" "Tsl2591Model.cpp" "Ads1115Model.cpp"
    INCLUDE_DIRS "include"
    LDFRAGMENTS "linker.lf"
)

include(${CMAKE_CURRENT_LIST_DIR}/../../../../Source/cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
