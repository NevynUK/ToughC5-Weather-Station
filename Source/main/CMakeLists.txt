idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/WarningsAsErrors.cmake)
weather_station_warnings_as_errors(${COMPONENT_LIB})
