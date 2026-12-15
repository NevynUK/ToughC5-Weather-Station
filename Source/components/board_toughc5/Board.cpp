//
//  M5Stack ToughC5 board support.  See Board.hpp.
//
#include "Board.hpp"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2cdev.h"

#include <cinttypes>
#include <cstdint>

static const char *TAG = "Board";

esp_err_t Board::ToughC5::Initialise()
{
    esp_err_t result = i2cdev_init();
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "i2cdev_init failed: %s", esp_err_to_name(result));
        return result;
    }

    //
    //  i2cdev creates the bus lazily, on the first transfer on the port.  A probe of the
    //  M5PM1 through a temporary descriptor creates it with our pins and speed; the probe's
    //  own result does not matter.  Deleting the descriptor afterwards removes its device
    //  handle but leaves the bus, which lives until i2cdev_done().
    //
    i2c_dev_t bootstrap = {};
    bootstrap.port = I2C_PORT;
    bootstrap.addr = POWER_MANAGER_ADDRESS;
    bootstrap.addr_bit_len = I2C_ADDR_BIT_LEN_7;
    bootstrap.cfg.sda_io_num = I2C_SDA_PIN;
    bootstrap.cfg.scl_io_num = I2C_SCL_PIN;
    bootstrap.cfg.sda_pullup_en = 1;
    bootstrap.cfg.scl_pullup_en = 1;
    bootstrap.cfg.master.clk_speed = I2C_SPEED_HZ;
    ESP_RETURN_ON_ERROR(i2c_dev_create_mutex(&bootstrap), TAG, "bootstrap mutex");
    (void) i2c_dev_check_present(&bootstrap);
    i2c_dev_delete_mutex(&bootstrap);

    result = i2cdev_get_shared_handle(I2C_PORT, reinterpret_cast<void **>(&_bus));
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "No shared I2C bus handle from i2cdev: %s", esp_err_to_name(result));
        return result;
    }
    ESP_LOGI(TAG, "I2C bus (i2cdev) on SDA=G%" PRId32 " SCL=G%" PRId32 ", handle %p", static_cast<int32_t>(I2C_SDA_PIN), static_cast<int32_t>(I2C_SCL_PIN), _bus);

    m5pm1_err_t pmResult = _powerManager.begin(_bus, POWER_MANAGER_ADDRESS, I2C_SPEED_HZ);
    if (pmResult != M5PM1_OK)
    {
        ESP_LOGE(TAG, "M5PM1 begin failed: %" PRId32, static_cast<int32_t>(pmResult));
        return ESP_FAIL;
    }

    //
    //  Interrupts disabled: M5IOE1's polling mode starts its own task, which is not wanted
    //  until the firmware uses expander inputs.
    //
    m5ioe1_err_t ioResult = _ioExpander.begin(_bus, IO_EXPANDER_ADDRESS, I2C_SPEED_HZ, M5IOE1_INT_MODE_DISABLED);
    if (ioResult != M5IOE1_OK)
    {
        ESP_LOGE(TAG, "M5IOE1 begin failed: %" PRId32, static_cast<int32_t>(ioResult));
        return ESP_FAIL;
    }

    ESP_RETURN_ON_ERROR(DisplayAndCardOff(), TAG, "display and microSD off");
    return ExternalPowerOff();
}

esp_err_t Board::ToughC5::DisplayAndCardOff()
{
    //
    //  Backlight first, then the panel; the level is set before the pin becomes an output so
    //  that it never drives high.  The backlight PWM is switched off first, since while it is
    //  enabled it drives PYG10 whatever the output register holds; the M5IOE1 keeps it
    //  across ESP32-C5 resets.
    //
    if (_ioExpander.setPwmDuty12bit(BACKLIGHT_PWM_CHANNEL, 0, false, false) != M5IOE1_OK)
    {
        ESP_LOGE(TAG, "M5IOE1 backlight PWM off failed");
        return ESP_FAIL;
    }
    static constexpr uint8_t PINS[] = {BACKLIGHT_ENABLE_PIN, LCD_ENABLE_PIN, LCD_RESET_PIN, SD_ENABLE_PIN};
    for (uint8_t pin: PINS)
    {
        m5ioe1_err_t error = M5IOE1_OK;
        _ioExpander.digitalWriteWithRes(pin, LOW, &error);
        if (error == M5IOE1_OK)
        {
            _ioExpander.pinModeWithRes(pin, OUTPUT, &error);
        }
        if (error == M5IOE1_OK)
        {
            _ioExpander.digitalWriteWithRes(pin, LOW, &error);
        }
        if (error != M5IOE1_OK)
        {
            ESP_LOGE(TAG, "M5IOE1 pin %" PRIu8 " (PYG%" PRIu8 ") low failed: %" PRId32, pin, static_cast<uint8_t>(pin + 1), static_cast<int32_t>(error));
            return ESP_FAIL;
        }
    }
    ESP_LOGI(TAG, "Display, backlight and microSD off");
    return ESP_OK;
}

//
//  The sequence follows M5GFX's ToughC5 start-up (board_detect/m5/pmic_ops.hpp).
//
esp_err_t Board::ToughC5::DisplayPowerOn()
{
    if (_powerManager.setLdoEnable(true) != M5PM1_OK)
    {
        ESP_LOGE(TAG, "M5PM1 3.3V LDO on failed");
        return ESP_FAIL;
    }

    //
    //  Hold the touch controller in reset while the panel comes up.
    //
    if (_powerManager.gpioSet(TOUCH_RESET_PIN, M5PM1_GPIO_MODE_OUTPUT, 0, M5PM1_GPIO_PULL_NONE, M5PM1_GPIO_DRIVE_PUSHPULL) != M5PM1_OK)
    {
        ESP_LOGE(TAG, "M5PM1 touch reset low failed");
        return ESP_FAIL;
    }

    //
    //  LCD enable on with the reset held high, then pulse the reset.
    //
    m5ioe1_err_t error = M5IOE1_OK;
    _ioExpander.digitalWriteWithRes(LCD_RESET_PIN, HIGH, &error);
    if (error == M5IOE1_OK)
    {
        _ioExpander.digitalWriteWithRes(LCD_ENABLE_PIN, HIGH, &error);
    }
    if (error == M5IOE1_OK)
    {
        _ioExpander.pinModeWithRes(LCD_RESET_PIN, OUTPUT, &error);
    }
    if (error == M5IOE1_OK)
    {
        _ioExpander.pinModeWithRes(LCD_ENABLE_PIN, OUTPUT, &error);
    }
    if (error == M5IOE1_OK)
    {
        vTaskDelay(pdMS_TO_TICKS(LCD_POWER_SETTLE_MS));
        _ioExpander.digitalWriteWithRes(LCD_RESET_PIN, LOW, &error);
    }
    if (error == M5IOE1_OK)
    {
        vTaskDelay(pdMS_TO_TICKS(LCD_RESET_PULSE_MS));
        _ioExpander.digitalWriteWithRes(LCD_RESET_PIN, HIGH, &error);
    }
    if (error != M5IOE1_OK)
    {
        ESP_LOGE(TAG, "M5IOE1 LCD enable and reset failed: %" PRId32, static_cast<int32_t>(error));
        return ESP_FAIL;
    }

    if (_powerManager.gpioSetOutput(TOUCH_RESET_PIN, 1) != M5PM1_OK)
    {
        ESP_LOGE(TAG, "M5PM1 touch reset release failed");
        return ESP_FAIL;
    }
    vTaskDelay(pdMS_TO_TICKS(LCD_RESET_RECOVERY_MS));

    //
    //  Backlight pin as an output, ready for the PWM.
    //
    _ioExpander.digitalWriteWithRes(BACKLIGHT_ENABLE_PIN, LOW, &error);
    if (error == M5IOE1_OK)
    {
        _ioExpander.pinModeWithRes(BACKLIGHT_ENABLE_PIN, OUTPUT, &error);
    }
    if ((error != M5IOE1_OK) || (_ioExpander.setPwmFrequency(BACKLIGHT_PWM_FREQUENCY_HZ) != M5IOE1_OK))
    {
        ESP_LOGE(TAG, "M5IOE1 backlight set-up failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Display and touch powered");
    return ESP_OK;
}

esp_err_t Board::ToughC5::SetBacklight(uint8_t percent)
{
    static constexpr uint32_t MAX_PERCENT = 100;
    static constexpr uint32_t MAX_DUTY = 0x0FFF;
    const uint32_t clamped = (percent > MAX_PERCENT) ? MAX_PERCENT : percent;

    //
    //  Square law, so that equal steps look like equal changes in brightness.
    //
    const auto duty = static_cast<uint16_t>((clamped * clamped * MAX_DUTY) / (MAX_PERCENT * MAX_PERCENT));
    if (_ioExpander.setPwmDuty12bit(BACKLIGHT_PWM_CHANNEL, duty, false, clamped > 0) != M5IOE1_OK)
    {
        ESP_LOGE(TAG, "M5IOE1 backlight PWM failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t Board::ToughC5::ExternalPowerOn()
{
    ESP_RETURN_ON_ERROR(SetExternalPower(true), TAG, "external power on");
    vTaskDelay(pdMS_TO_TICKS(EXTERNAL_POWER_SETTLE_MS));
    return ESP_OK;
}

esp_err_t Board::ToughC5::ExternalPowerOff()
{
    return SetExternalPower(false);
}

//
//  The M5PM1 acknowledges a PWR_CFG write but can ignore a BOOST_EN change made shortly
//  after the previous one (seen: off then on 10 ms later left the bit off).  So read the
//  register back and repeat the write until the bit matches.
//
esp_err_t Board::ToughC5::SetExternalPower(bool enable)
{
    uint8_t before = 0;
    if (_powerManager.getPowerConfig(&before) != M5PM1_OK)
    {
        ESP_LOGE(TAG, "M5PM1 PWR_CFG read failed");
        return ESP_FAIL;
    }

    uint8_t after = before;
    for (uint32_t attempt = 1; attempt <= EXTERNAL_POWER_WRITE_ATTEMPTS; attempt++)
    {
        if ((_powerManager.setBoostEnable(enable) != M5PM1_OK) || (_powerManager.getPowerConfig(&after) != M5PM1_OK))
        {
            ESP_LOGE(TAG, "M5PM1 PWR_CFG access failed");
            return ESP_FAIL;
        }
        if (((after & M5PM1_PWR_CFG_BOOST_EN) != 0) == enable)
        {
            _externalPowerOn = enable;
            ESP_LOGI(TAG, "External power %s: PWR_CFG 0x%02" PRIx8 " -> 0x%02" PRIx8 " (attempt %" PRIu32 ")", enable ? "on" : "off", before, after, attempt);
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(EXTERNAL_POWER_RETRY_MS));
    }

    ESP_LOGE(TAG, "External power %s not applied: PWR_CFG 0x%02" PRIx8 " after %" PRIu32 " attempts", enable ? "on" : "off", after, EXTERNAL_POWER_WRITE_ATTEMPTS);
    return ESP_ERR_TIMEOUT;
}
