//
//  Power measurement application.  See PowerTest.h.
//
#include "PowerTest.h"

#include "Board.h"
#include "Sensors.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <cinttypes>
#include <cstdint>
#include <cstdio>

static const char *TAG = "PowerTest";

#if CONFIG_WEATHER_STATION_APP_POWER_TEST
static constexpr uint64_t SLEEP_TIME_US = static_cast<uint64_t>(CONFIG_WEATHER_STATION_POWER_TEST_SLEEP_S) * 1000000ULL;
#else
static constexpr uint64_t SLEEP_TIME_US = 60ULL * 1000000ULL;
#endif

#if CONFIG_WEATHER_STATION_POWER_TEST_WAIT_FOR_USB
static constexpr bool WAIT_FOR_USB = true;
#else
static constexpr bool WAIT_FOR_USB = false;
#endif

static constexpr uint32_t USB_CONNECT_TIMEOUT_MS = 3000;
static constexpr uint32_t USB_CONNECT_POLL_MS = 10;
static constexpr TickType_t USB_CONNECT_SETTLE_TICKS = 3;
static constexpr uint32_t USB_HOST_SETTLE_MS = 1000;
static constexpr uint32_t USB_FLUSH_MS = 100;
static constexpr uint32_t UART_FLUSH_MS = 10;
//
//  Vin (M5PM1) at or above this means USB (or the RS485 input) powers the board; on the
//  battery alone it reads low.
//
static constexpr uint16_t USB_POWER_MIN_MV = 4500;
static constexpr int64_t US_PER_MS = 1000;
//
//  A wake takes about 0.9 s on battery and up to about 4.5 s with the USB wait.  The M5PM1
//  driver waits for ever on an I2C transfer (timeout -1), and a transfer corrupted by the
//  BOOST_EN inrush once hung the board awake; the task watchdog turns that into a reset.
//
static constexpr uint32_t WAKE_WATCHDOG_MS = 10000;

//
//  Counts the wakes since the last power-on or reset; kept in RTC memory through deep sleep.
//
static RTC_DATA_ATTR uint32_t s_cycle = 0;

static int64_t ElapsedMs(int64_t sinceUs)
{
    return (esp_timer_get_time() - sinceUs) / US_PER_MS;
}

//
//  The USB-Serial/JTAG drops off the bus in deep sleep, and anything logged before the host
//  has enumerated it again and reopened the port is lost.  Wait for the host's start-of-frame
//  packets, then give it time to reopen the port.
//
static void WaitForUsbHost()
{
    //
    //  The driver reports "connected" until its tick hook has seen a tick with no
    //  start-of-frame, so let a few ticks pass before believing it.
    //
    vTaskDelay(USB_CONNECT_SETTLE_TICKS);
    uint32_t waitedMs = 0;
    while (!usb_serial_jtag_is_connected() && (waitedMs < USB_CONNECT_TIMEOUT_MS))
    {
        vTaskDelay(pdMS_TO_TICKS(USB_CONNECT_POLL_MS));
        waitedMs += USB_CONNECT_POLL_MS;
    }
    if (usb_serial_jtag_is_connected())
    {
        vTaskDelay(pdMS_TO_TICKS(USB_HOST_SETTLE_MS));
    }
}

//
//  Why the firmware started: a deep sleep wake (and its source) or a reset.
//
static const char *WakeSource()
{
    switch (esp_reset_reason())
    {
        case ESP_RST_DEEPSLEEP:
            return ((esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER)) != 0) ? "deep sleep timer" : "deep sleep, not the timer";
        case ESP_RST_POWERON:
            return "power-on";
        case ESP_RST_BROWNOUT:
            return "brownout";
        case ESP_RST_PWR_GLITCH:
            return "power glitch";
        case ESP_RST_PANIC:
            return "panic";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return "watchdog";
        case ESP_RST_CPU_LOCKUP:
            return "CPU lock-up";
        default:
            return "reset (software, USB or external)";
    }
}

//
//  Read every sensor and log one line each.  A sensor that fails has already logged why.
//
static void Measure(Board::ToughC5 &board)
{
    i2c_master_bus_handle_t bus = board.I2cBus();

    Sensors::Sht3xReading sht3x;
    if (Sensors::ReadSht3x(bus, sht3x) == ESP_OK)
    {
        ESP_LOGI(TAG, "SHT31-D: %.2f C, %.1f %%RH", sht3x.temperature, sht3x.humidity);
    }

    Sensors::Bme280Reading bme280;
    if (Sensors::ReadBme280(bus, bme280) == ESP_OK)
    {
        ESP_LOGI(TAG, "BME280: %.2f C, %.2f hPa, %.1f %%RH", bme280.temperature, bme280.pressure, bme280.humidity);
    }

    Sensors::Tsl2591Reading tsl2591;
    if (Sensors::ReadTsl2591(bus, tsl2591) == ESP_OK)
    {
        ESP_LOGI(TAG, "TSL2591: %.1f lux (full %" PRIu16 ", IR %" PRIu16 ")", tsl2591.lux, tsl2591.full, tsl2591.infrared);
    }

    Sensors::Ads1115Reading ads1115;
    if (Sensors::ReadAds1115(bus, ads1115) == ESP_OK)
    {
        const uint32_t uvInput = Sensors::ADS1115_ML8511_INPUT;
        ESP_LOGI(TAG, "ML8511: %.3f V, UV about %.2f mW/cm2", ads1115.volts[uvInput], ads1115.uv);
    }

    uint16_t vbatMv = 0;
    uint16_t vinMv = 0;
    if ((board.PowerManager().readVbat(&vbatMv) == M5PM1_OK) && (board.PowerManager().readVin(&vinMv) == M5PM1_OK))
    {
        ESP_LOGI(TAG, "M5PM1: Vbat %" PRIu16 " mV, Vin %" PRIu16 " mV", vbatMv, vinMv);
    }
    else
    {
        ESP_LOGE(TAG, "M5PM1: battery and input voltage read failed");
    }
}

namespace PowerTest
{

    void Run()
    {
        const int64_t startUs = esp_timer_get_time();
        s_cycle++;

        const esp_task_wdt_config_t watchdog = {.timeout_ms = WAKE_WATCHDOG_MS, .idle_core_mask = 1U, .trigger_panic = true};
        if ((esp_task_wdt_reconfigure(&watchdog) != ESP_OK) || (esp_task_wdt_add(nullptr) != ESP_OK))
        {
            ESP_LOGW(TAG, "Task watchdog not armed");
        }

        static Board::ToughC5 board;
        esp_err_t result = board.Initialise();
        const bool boardOk = (result == ESP_OK);

        //
        //  Only wait for the USB console when the board is on USB power: on battery there is
        //  no host and the wait would only cost energy.
        //
        uint16_t vinMv = 0;
        const bool usbPowered = boardOk && (board.PowerManager().readVin(&vinMv) == M5PM1_OK) && (vinMv >= USB_POWER_MIN_MV);
        const int64_t usbWaitStartUs = esp_timer_get_time();
        if (WAIT_FOR_USB && usbPowered)
        {
            WaitForUsbHost();
        }
        const int64_t usbWaitMs = ElapsedMs(usbWaitStartUs);
        ESP_LOGI(TAG, "Cycle %" PRIu32 ", started by %s, app start %" PRId64 " ms after boot, Vin %" PRIu16 " mV, USB wait %" PRId64 " ms", s_cycle, WakeSource(), startUs / US_PER_MS, vinMv, usbWaitMs);

        if (boardOk)
        {
            const int64_t powerOnUs = esp_timer_get_time();
            result = board.ExternalPowerOn();
            if (result == ESP_OK)
            {
                const int64_t readUs = esp_timer_get_time();
                Measure(board);
                ESP_LOGI(TAG, "Sensors powered for %" PRId64 " ms (settle %" PRId64 " ms, read %" PRId64 " ms)", ElapsedMs(powerOnUs), (readUs - powerOnUs) / US_PER_MS, ElapsedMs(readUs));
            }
            else
            {
                ESP_LOGE(TAG, "External power on failed: %s", esp_err_to_name(result));
            }
        }
        else
        {
            ESP_LOGE(TAG, "Board initialisation failed: %s", esp_err_to_name(result));
        }

        //
        //  Before sleeping, as the deployed station will: the display and microSD off (the
        //  M5IOE1 keeps driving its pins), then the sensors off (the M5PM1 keeps BOOST_EN
        //  through deep sleep).  Nothing else uses the bus after BOOST_EN is off: while the
        //  rail falls the bus can stick for about 2 s.
        //
        if (boardOk)
        {
            result = board.DisplayAndCardOff();
            if (result != ESP_OK)
            {
                ESP_LOGE(TAG, "Display and microSD off failed: %s", esp_err_to_name(result));
            }
        }
        if (board.IsExternalPowerOn())
        {
            result = board.ExternalPowerOff();
            if (result != ESP_OK)
            {
                ESP_LOGE(TAG, "External power off failed: %s", esp_err_to_name(result));
            }
        }

        ESP_LOGI(TAG, "Awake %" PRId64 " ms, not counting the USB wait; deep sleep for %" PRIu64 " s", ElapsedMs(startUs) - usbWaitMs, SLEEP_TIME_US / 1000000ULL);
        if (WAIT_FOR_USB && usbPowered)
        {
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(USB_FLUSH_MS));
        }
        else
        {
            //
            //  Let the UART console finish the last line.
            //
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(UART_FLUSH_MS));
        }

        esp_sleep_enable_timer_wakeup(SLEEP_TIME_US);
        esp_deep_sleep_start();
    }

} // namespace PowerTest
