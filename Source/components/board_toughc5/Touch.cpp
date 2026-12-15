//
//  CHSC6540 touch controller.  See Touch.hpp.
//
#include "Touch.hpp"

#include "Board.hpp"
#include "esp_check.h"
#include "esp_log.h"

#include <cstdint>

static const char *TAG = "Touch";

//
//  400 kHz as M5GFX uses; i2c_master switches speed per device on the shared bus.
//
static constexpr uint32_t TOUCH_SPEED_HZ = 400000;

//
//  A finite timeout, so that a stuck bus cannot block the LVGL task for ever.
//
static constexpr int TOUCH_TIMEOUT_MS = 20;

static constexpr uint8_t REG_TOUCH_COUNT = 0x02;
static constexpr uint8_t COORDINATE_MASK = 0x0F;
static constexpr uint8_t BITS_PER_BYTE = 8;

esp_err_t Board::Touch::Initialise(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t config = {};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = TOUCH_ADDRESS;
    config.scl_speed_hz = TOUCH_SPEED_HZ;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &config, &_device), TAG, "add device");

    //
    //  Switch the interrupt output to "level while touched" mode, as M5GFX does.  The
    //  controller ignores the command when it is already in that mode.
    //
    static constexpr uint8_t IRQ_MODE_COMMAND[] = {0x5A, 0x5A};
    esp_err_t result = i2c_master_transmit(_device, IRQ_MODE_COMMAND, sizeof(IRQ_MODE_COMMAND), TOUCH_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        ESP_LOGW(TAG, "IRQ mode command failed: %s", esp_err_to_name(result));
    }
    ESP_LOGI(TAG, "CHSC6540 on 0x%02X", TOUCH_ADDRESS);
    return ESP_OK;
}

esp_err_t Board::Touch::Read(Point &point)
{
    point.pressed = false;
    if (_device == nullptr)
    {
        return ESP_ERR_INVALID_STATE;
    }

    //
    //  The count, then the first point's X and Y (4 bytes).
    //
    uint8_t data[5] = {};
    const esp_err_t result = i2c_master_transmit_receive(_device, &REG_TOUCH_COUNT, 1, data, sizeof(data), TOUCH_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    if (data[0] == 0)
    {
        return ESP_OK;
    }

    const auto x = static_cast<uint16_t>(((data[1] & COORDINATE_MASK) << BITS_PER_BYTE) | data[2]);
    const auto y = static_cast<uint16_t>(((data[3] & COORDINATE_MASK) << BITS_PER_BYTE) | data[4]);
    if ((x >= LCD_WIDTH) || (y >= LCD_HEIGHT))
    {
        return ESP_OK;
    }
    point.pressed = true;
    point.x = x;
    point.y = y;
    return ESP_OK;
}

void Board::Touch::Release()
{
    if (_device != nullptr)
    {
        (void) i2c_master_bus_rm_device(_device);
        _device = nullptr;
    }
}
