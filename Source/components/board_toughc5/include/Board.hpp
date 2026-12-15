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
    //  M5IOE1 pins (PYG1 to PYG14 are the driver's M5IOE1_PIN_1 to M5IOE1_PIN_14).  The LCD,
    //  backlight and microSD enables are all active high with 100k pull-downs (MT9700 load
    //  switches U9 and the microSD one, and the Q1/Q2 backlight switch), so they are off while
    //  the M5IOE1 does not drive them.
    //
    constexpr uint8_t LCD_RESET_PIN = M5IOE1_PIN_4;         //  PYG4, PYB_LCD_RST
    constexpr uint8_t LCD_ENABLE_PIN = M5IOE1_PIN_5;        //  PYG5, PYB_LCD_EN: LCD_3V3_L3B
    constexpr uint8_t SD_ENABLE_PIN = M5IOE1_PIN_6;         //  PYG6, PYB_TF_EN: TF_3V3_L3B
    constexpr uint8_t BACKLIGHT_ENABLE_PIN = M5IOE1_PIN_10; //  PYG10, PYB_BL_EN: BL_3V3_L3B

    //
    //  The backlight enable (PYG10) is also M5IOE1 PWM channel 4, which dims it.  1 kHz is
    //  the frequency M5GFX uses on this board.
    //
    constexpr uint8_t BACKLIGHT_PWM_CHANNEL = M5IOE1_PWM_CH4;
    constexpr uint16_t BACKLIGHT_PWM_FREQUENCY_HZ = 1000;

    //
    //  LCD: ILI9342C on SPI (G7 = MOSI, G8 = MISO, G9 = SCK, G25 = CS, G26 = DC).  MOSI, MISO
    //  and SCK are shared with the microSD slot, which stays off.
    //
    constexpr gpio_num_t LCD_MOSI_PIN = GPIO_NUM_7;
    constexpr gpio_num_t LCD_MISO_PIN = GPIO_NUM_8;
    constexpr gpio_num_t LCD_SCK_PIN = GPIO_NUM_9;
    constexpr gpio_num_t LCD_CS_PIN = GPIO_NUM_25;
    constexpr gpio_num_t LCD_DC_PIN = GPIO_NUM_26;
    constexpr uint16_t LCD_WIDTH = 320;
    constexpr uint16_t LCD_HEIGHT = 240;

    //
    //  The CHSC6540 touch reset is M5PM1 GPIO2 (PM_TP_RST), active low, and its interrupt
    //  goes to M5PM1 GPIO0 (PM_TP_INT), so the ESP32-C5 has no touch interrupt pin.
    //
    constexpr m5pm1_gpio_num_t TOUCH_RESET_PIN = M5PM1_GPIO_NUM_2;

    //
    //  Reset pulse and start-up times for the panel and touch controller after power-on.
    //
    constexpr uint32_t LCD_POWER_SETTLE_MS = 10;
    constexpr uint32_t LCD_RESET_PULSE_MS = 2;
    constexpr uint32_t LCD_RESET_RECOVERY_MS = 120;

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
        //  Leaves the external power off, since the M5PM1 keeps BOOST_EN across resets so its
        //  state at boot is not known, and the display and microSD off (DisplayAndCardOff()).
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

        //
        //  Switch off the LCD, its backlight and the microSD slot through the M5IOE1, as before
        //  deep sleep: each enable is driven low, and so is the LCD reset, so that the
        //  unpowered panel is not fed through its reset pin.  The M5IOE1 stays powered and
        //  keeps driving the pins while the ESP32-C5 sleeps.
        //
        esp_err_t DisplayAndCardOff();

        //
        //  Power the LCD and touch controller up and reset them, ready for the panel driver:
        //  the M5PM1 3.3V LDO on, LCD enable high, an LCD reset pulse and the touch reset
        //  released.  The backlight stays off; switch it on with SetBacklight() once the
        //  first frame has been drawn.  Leaves the microSD slot off.
        //
        esp_err_t DisplayPowerOn();

        //
        //  Backlight brightness from 0 (off) to 100 %, through M5IOE1 PWM channel 4.
        //
        esp_err_t SetBacklight(uint8_t percent);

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
