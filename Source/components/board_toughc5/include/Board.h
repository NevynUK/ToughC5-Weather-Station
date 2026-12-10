//
//  M5Stack ToughC5 board support: the shared I2C bus and the on-board M5PM1 (power) and
//  M5IOE1 (I/O expander) chips.
//
//  One I2C bus (G2 = SDA, G3 = SCL) carries the internal devices and the external Port A.
//  esp-idf-lib's i2cdev creates and owns the bus, so the sensor drivers (sht3x, bmp280,
//  tsl2591, ads111x) work unchanged; the M5PM1 and M5IOE1 drivers are handed the same
//  i2c_master bus handle.  See Documentation/Plan.md §2 and risk R1.
//
#pragma once

#include "M5IOE1.h"
#include "M5PM1.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

#include <cstdint>

namespace Board
{

    //
    //  Pin and address map for the ToughC5 internal bus.
    //
    constexpr i2c_port_t I2C_PORT = I2C_NUM_0;
    constexpr gpio_num_t I2C_SDA_PIN = GPIO_NUM_2;
    constexpr gpio_num_t I2C_SCL_PIN = GPIO_NUM_3;
    constexpr uint32_t I2C_SPEED_HZ = 100000;

    constexpr uint8_t TOUCH_ADDRESS = 0x2E;
    constexpr uint8_t RTC_ADDRESS = 0x32;
    constexpr uint8_t IO_EXPANDER_ADDRESS = 0x4F; //  Not the library default (0x6F).
    constexpr uint8_t POWER_MANAGER_ADDRESS = 0x6E;

    //
    //  Time for the external rails and level shifters to come up after ExternalPowerOn():
    //  5V_INOUT, the two TPAP7343 3.3V regulators and the TXS0102 shifters.  50 ms is what has
    //  been tested; Phase 3 power measurements may shorten it.
    //
    constexpr uint32_t EXTERNAL_POWER_SETTLE_MS = 50;

    //
    //  BOOST_EN writes are read back and repeated until the M5PM1 applies them (see
    //  SetExternalPower()): up to 50 attempts, 10 ms apart.
    //
    constexpr uint32_t EXTERNAL_POWER_WRITE_ATTEMPTS = 50;
    constexpr uint32_t EXTERNAL_POWER_RETRY_MS = 10;

    class ToughC5
    {
    public:
        //
        //  Create the shared bus through i2cdev, then start the M5PM1 and M5IOE1 drivers on it.
        //  Leaves the external power off: the M5PM1 keeps BOOST_EN across resets, so its state
        //  at boot is not known.
        //
        esp_err_t Initialise();

        //
        //  External power: the M5PM1 BOOST_EN bit switches 5V_INOUT, which feeds
        //    - the 5V pin of the HY2.0 ports (Port A included);
        //    - the M5-Bus 3V3 pin (M5BUS_3V3_L3B, TPAP7343 regulator);
        //    - the Port A I2C level shifter (TXS0102 on GROVE_3V3_L3B), so with the power off
        //      Port A is cut off from the internal bus.
        //  ExternalPowerOn() waits EXTERNAL_POWER_SETTLE_MS before returning, so the sensors are
        //  ready to use.  The caller decides when; switch off before deep sleep.
        //
        esp_err_t ExternalPowerOn();
        esp_err_t ExternalPowerOff();

        [[nodiscard]] bool IsExternalPowerOn() const
        {
            return _externalPowerOn;
        }

        [[nodiscard]] i2c_master_bus_handle_t I2cBus() const
        {
            return _bus;
        }

        M5PM1 &PowerManager()
        {
            return _powerManager;
        }

        M5IOE1 &IoExpander()
        {
            return _ioExpander;
        }

    private:
        esp_err_t SetExternalPower(bool enable);

        i2c_master_bus_handle_t _bus = nullptr;
        bool _externalPowerOn = false;
        M5PM1 _powerManager;
        M5IOE1 _ioExpander;
    };

} // namespace Board
