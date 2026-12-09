//
//  M5Stack ToughC5 board support.  See Board.h.
//
#include "Board.h"

#include "esp_check.h"
#include "esp_log.h"
#include "i2cdev.h"

#include <cinttypes>
#include <cstdint>

static const char *TAG = "Board";

namespace Board
{

esp_err_t ToughC5::Initialise()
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
    ESP_LOGI(TAG, "I2C bus (i2cdev) on SDA=G%" PRId32 " SCL=G%" PRId32 ", handle %p",
             static_cast<int32_t>(I2C_SDA_PIN), static_cast<int32_t>(I2C_SCL_PIN), _bus);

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
    m5ioe1_err_t ioResult =
        _ioExpander.begin(_bus, IO_EXPANDER_ADDRESS, I2C_SPEED_HZ, M5IOE1_INT_MODE_DISABLED);
    if (ioResult != M5IOE1_OK)
    {
        ESP_LOGE(TAG, "M5IOE1 begin failed: %" PRId32, static_cast<int32_t>(ioResult));
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t ToughC5::SetExternalPower(bool enable)
{
    uint8_t before = 0;
    uint8_t after = 0;
    if ((_powerManager.getPowerConfig(&before) != M5PM1_OK) ||
        (_powerManager.setBoostEnable(enable) != M5PM1_OK) ||
        (_powerManager.getPowerConfig(&after) != M5PM1_OK))
    {
        ESP_LOGE(TAG, "M5PM1 power config access failed");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "External 5V %s: PWR_CFG 0x%02" PRIX8 " -> 0x%02" PRIX8, enable ? "on" : "off",
             before, after);
    return ESP_OK;
}

}   // namespace Board
