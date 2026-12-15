//
//  ToughC5 display and LVGL set-up.  See Display.hpp.
//
#include "Display.hpp"

#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_ili9341.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"

#include <cinttypes>
#include <cstdint>

static const char *TAG = "Display";

static constexpr spi_host_device_t LCD_SPI_HOST = SPI2_HOST;
static constexpr uint32_t LCD_PIXEL_CLOCK_HZ = 40000000;
static constexpr int LCD_COMMAND_BITS = 8;
static constexpr int LCD_PARAMETER_BITS = 8;
static constexpr size_t LCD_TRANSACTION_QUEUE_DEPTH = 10;
static constexpr uint32_t LCD_BITS_PER_PIXEL = 16;

//
//  Two partial draw buffers of 24 lines each (15 KB) in DMA-capable internal RAM, rather
//  than a 150 KB full frame (Plan.md §5.3).
//
static constexpr uint32_t DRAW_BUFFER_LINES = 24;
static constexpr uint32_t DRAW_BUFFER_PIXELS = Board::LCD_WIDTH * DRAW_BUFFER_LINES;
static constexpr int SPI_MAX_TRANSFER_BYTES = static_cast<int>(DRAW_BUFFER_PIXELS * sizeof(uint16_t));

esp_err_t Ui::Display::Start(Board::ToughC5 &board)
{
    _board = &board;
    ESP_RETURN_ON_ERROR(board.DisplayPowerOn(), TAG, "display power");

    spi_bus_config_t bus = {};
    bus.mosi_io_num = Board::LCD_MOSI_PIN;
    bus.miso_io_num = Board::LCD_MISO_PIN;
    bus.sclk_io_num = Board::LCD_SCK_PIN;
    bus.quadwp_io_num = GPIO_NUM_NC;
    bus.quadhd_io_num = GPIO_NUM_NC;
    bus.max_transfer_sz = SPI_MAX_TRANSFER_BYTES;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    esp_lcd_panel_io_spi_config_t ioConfig = {};
    ioConfig.cs_gpio_num = Board::LCD_CS_PIN;
    ioConfig.dc_gpio_num = Board::LCD_DC_PIN;
    ioConfig.spi_mode = 0;
    ioConfig.pclk_hz = LCD_PIXEL_CLOCK_HZ;
    ioConfig.trans_queue_depth = LCD_TRANSACTION_QUEUE_DEPTH;
    ioConfig.lcd_cmd_bits = LCD_COMMAND_BITS;
    ioConfig.lcd_param_bits = LCD_PARAMETER_BITS;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(LCD_SPI_HOST), &ioConfig, &_panelIo), TAG, "panel IO");

    //
    //  The ILI9342C is natively 320 x 240 (landscape); it needs inverted colours and BGR
    //  order.  The reset line is on the M5IOE1 and was pulsed by DisplayPowerOn().
    //
    esp_lcd_panel_dev_config_t panelConfig = {};
    panelConfig.reset_gpio_num = GPIO_NUM_NC;
    panelConfig.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR;
    panelConfig.bits_per_pixel = LCD_BITS_PER_PIXEL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ili9341(_panelIo, &panelConfig, &_panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(_panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(_panel), TAG, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(_panel, true), TAG, "panel invert");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(_panel, true), TAG, "panel on");

    const lvgl_port_cfg_t portConfig = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&portConfig), TAG, "LVGL port");

    lvgl_port_display_cfg_t displayConfig = {};
    displayConfig.io_handle = _panelIo;
    displayConfig.panel_handle = _panel;
    displayConfig.buffer_size = DRAW_BUFFER_PIXELS;
    displayConfig.double_buffer = true;
    displayConfig.hres = Board::LCD_WIDTH;
    displayConfig.vres = Board::LCD_HEIGHT;
    displayConfig.monochrome = false;
    displayConfig.color_format = LV_COLOR_FORMAT_RGB565;
    displayConfig.flags.buff_dma = true;
    displayConfig.flags.swap_bytes = true;
    _display = lvgl_port_add_disp(&displayConfig);
    if (_display == nullptr)
    {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return ESP_FAIL;
    }

    ESP_RETURN_ON_ERROR(_touch.Initialise(board.I2cBus()), TAG, "touch");
    if (!Lock())
    {
        return ESP_ERR_TIMEOUT;
    }
    _indev = lv_indev_create();
    lv_indev_set_type(_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(_indev, ReadTouch);
    lv_indev_set_user_data(_indev, this);
    lv_indev_set_display(_indev, _display);
    Unlock();

    ESP_LOGI(TAG, "Display started: %" PRIu16 " x %" PRIu16 ", LVGL %d.%d.%d", Board::LCD_WIDTH, Board::LCD_HEIGHT, LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    return ESP_OK;
}

void Ui::Display::Sleep()
{
    if (!_awake)
    {
        return;
    }
    _awake = false;
    _wakeRequested = false;
    (void) _board->SetBacklight(0);
    (void) esp_lcd_panel_disp_on_off(_panel, false);
    (void) esp_lcd_panel_disp_sleep(_panel, true);
    ESP_LOGI(TAG, "Display asleep");
}

void Ui::Display::Wake()
{
    _wakeRequested = false;
    if (_awake)
    {
        return;
    }
    (void) esp_lcd_panel_disp_sleep(_panel, false);
    (void) esp_lcd_panel_disp_on_off(_panel, true);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(_display);
    (void) _board->SetBacklight(_brightness);
    _awake = true;
    NoteActivity();
    ESP_LOGI(TAG, "Display awake");
}

void Ui::Display::SetBrightness(uint8_t percent)
{
    _brightness = percent;
    if (_awake)
    {
        (void) _board->SetBacklight(percent);
    }
}

uint32_t Ui::Display::InactiveMs() const
{
    return lv_display_get_inactive_time(_display);
}

void Ui::Display::NoteActivity()
{
    lv_display_trigger_activity(_display);
}

bool Ui::Display::Lock()
{
    return lvgl_port_lock(0);
}

void Ui::Display::Unlock()
{
    lvgl_port_unlock();
}

void Ui::Display::ReadTouch(lv_indev_t *indev, lv_indev_data_t *data)
{
    auto *self = static_cast<Display *>(lv_indev_get_user_data(indev));
    Board::Touch::Point point;
    (void) self->_touch.Read(point);

    data->state = LV_INDEV_STATE_RELEASED;
    if (!self->_awake)
    {
        if (point.pressed)
        {
            self->_wakeRequested = true;
            self->_ignoreUntilRelease = true;
        }
        return;
    }
    if (self->_ignoreUntilRelease)
    {
        self->_ignoreUntilRelease = point.pressed;
        return;
    }
    if (point.pressed)
    {
        data->point.x = static_cast<int32_t>(point.x);
        data->point.y = static_cast<int32_t>(point.y);
        data->state = LV_INDEV_STATE_PRESSED;
    }
}
