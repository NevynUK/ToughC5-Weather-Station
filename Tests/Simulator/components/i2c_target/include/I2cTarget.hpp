//
//  Puts the simulated sensors on a bus: real pins, or the serial link used in an emulator.
//
#pragma once

#include "SensorBus.hpp"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#include <cstdint>

namespace Simulator
{

    //
    //  The sensors and the lock that guards them.  The I2C interrupt uses the sensors, so tasks
    //  must hold the lock, and only for short operations.
    //
    struct SharedBus
    {
        SensorBus sensors;
        portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    };

    struct TargetStatistics
    {
        uint32_t transactions = 0;
        uint32_t nacks = 0;
        uint32_t longestInterruptUs = 0; //  Software target only.
    };

    class I2cTarget
    {
    public:
        I2cTarget() = default;
        virtual ~I2cTarget() = default;
        I2cTarget(const I2cTarget &) = delete;
        I2cTarget &operator=(const I2cTarget &) = delete;
        I2cTarget(I2cTarget &&) = delete;
        I2cTarget &operator=(I2cTarget &&) = delete;

        virtual esp_err_t Start() = 0;
        [[nodiscard]] virtual TargetStatistics Statistics() const = 0;
    };

    //
    //  Software I2C target on two GPIOs, answering for all the sensors.  The ESP32-C5 and C6
    //  have only one I2C target controller, with one address (TestRunner.md section 3).  The rail
    //  pin follows the station's switched sensor supply.
    //
    //  NOT YET TESTED ON HARDWARE.
    //
    I2cTarget &SoftwareTarget(SharedBus &bus, gpio_num_t sda, gpio_num_t scl, gpio_num_t rail);

    //
    //  Transactions over a UART.  See LinkProtocol.hpp.
    //
    I2cTarget &LinkTarget(SharedBus &bus, uart_port_t port, gpio_num_t tx, gpio_num_t rx);

} // namespace Simulator
