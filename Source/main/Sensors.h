//
//  Readers for the bench sensors on the shared I2C bus (Plan.md Phase 0 step 3).
//
//  Each reader finds its sensor, starts the esp-idf-lib driver on the bus that i2cdev owns,
//  takes one reading and releases the driver again.  The external power must be on.  A
//  sensor that does not answer gives ESP_ERR_NOT_FOUND; other failures are logged with the
//  detail and returned.
//
//  These become the Phase 1 sensors/ interface.
//
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#include <cstdint>

namespace Sensors
{

    struct Sht3xReading
    {
        uint8_t address = 0;
        float temperature = 0.0F; //  degrees C
        float humidity = 0.0F;    //  %RH
    };

    struct Bme280Reading
    {
        uint8_t address = 0;
        float temperature = 0.0F; //  degrees C
        float pressure = 0.0F;    //  hPa
        float humidity = 0.0F;    //  %RH
    };

    struct Tsl2591Reading
    {
        float lux = 0.0F;
        uint16_t full = 0; //  Channel 0, visible and infrared.
        uint16_t infrared = 0;
    };

    //
    //  ADS1115 inputs: A0 = wind vane, A1 = ML8511 UV sensor, A2 = 3V3 reference, A3 = spare
    //  (Plan.md Phase 1 step 2).  Only A1 is wired so far.
    //
    constexpr uint32_t ADS1115_INPUTS = 4;
    constexpr uint32_t ADS1115_ML8511_INPUT = 1;

    struct Ads1115Reading
    {
        uint8_t address = 0;
        //  cppcheck does not see the arrays used through an index (false positive).
        // cppcheck-suppress unusedStructMember
        int16_t raw[ADS1115_INPUTS] = {};
        // cppcheck-suppress unusedStructMember
        float volts[ADS1115_INPUTS] = {};
        float uv = 0.0F; //  ML8511 estimate, mW/cm2, uncalibrated.
    };

    esp_err_t ReadSht3x(i2c_master_bus_handle_t bus, Sht3xReading &reading);
    esp_err_t ReadBme280(i2c_master_bus_handle_t bus, Bme280Reading &reading);
    esp_err_t ReadTsl2591(i2c_master_bus_handle_t bus, Tsl2591Reading &reading);
    esp_err_t ReadAds1115(i2c_master_bus_handle_t bus, Ads1115Reading &reading);

    //
    //  Does a device answer at this address?
    //
    bool Answers(i2c_master_bus_handle_t bus, uint16_t address);

} // namespace Sensors
