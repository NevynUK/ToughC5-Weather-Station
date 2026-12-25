#
#   Unit tests of the simulator's hardware-independent code, run on the development machine:
#
#       cmake -S Tests/Simulator/HostTests -B Tests/Simulator/build-host
#       cmake --build Tests/Simulator/build-host
#       ctest --test-dir Tests/Simulator/build-host --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(SimulatorTests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(COMPONENTS ${CMAKE_CURRENT_LIST_DIR}/../components)

add_executable(SimulatorTests
    SimulatorTests.cpp
    ${COMPONENTS}/sensors/SensorBus.cpp
    ${COMPONENTS}/sensors/Sht31Model.cpp
    ${COMPONENTS}/sensors/Bme280Model.cpp
    ${COMPONENTS}/sensors/Tsl2591Model.cpp
    ${COMPONENTS}/sensors/Ads1115Model.cpp
    ${COMPONENTS}/i2c_target/BitMachine.cpp
    ${COMPONENTS}/i2c_target/LinkProtocol.cpp
)
target_include_directories(SimulatorTests PRIVATE ${COMPONENTS}/sensors/include ${COMPONENTS}/i2c_target/include)

add_executable(PulseTests PulseTests.cpp ${COMPONENTS}/pulses/ReedSwitch.cpp)
target_include_directories(PulseTests PRIVATE ${COMPONENTS}/pulses/include)

enable_testing()
foreach(test SimulatorTests PulseTests)
    target_compile_options(${test} PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
    target_link_options(${test} PRIVATE -fsanitize=address,undefined)
    add_test(NAME ${test} COMMAND ${test})
endforeach()
