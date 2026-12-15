//
//  CHSC6540 capacitive touch controller on the ToughC5's shared I2C bus (0x2E).
//
//  Its interrupt goes to the M5PM1, not to the ESP32-C5, so the controller is polled.  The
//  protocol follows M5GFX's Touch_CHSC6540: register 0x02 holds the number of touch points,
//  then 6 bytes per point (X high nibble, X low, Y high nibble, Y low, ...).  Coordinates are
//  already in panel space (0-319, 0-239) for the panel's native landscape orientation.
//
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#include <cstdint>

namespace Board
{

    class Touch
    {
    public:
        struct Point
        {
            bool pressed = false;
            uint16_t x = 0;
            uint16_t y = 0;
        };

        //
        //  Add the controller to the bus and put it in polling mode.  Call after
        //  ToughC5::DisplayPowerOn(), which releases its reset.
        //
        esp_err_t Initialise(i2c_master_bus_handle_t bus);

        //
        //  Read the first touch point.  On an I2C error the point reads as not pressed.
        //
        esp_err_t Read(Point &point);

        //
        //  Remove the device from the bus (before the controller is powered down).
        //
        void Release();

    private:
        i2c_master_dev_handle_t _device = nullptr;
    };

} // namespace Board
