//
//  Sensor replay test application.  See ReplayTest.hpp.
//
#include "ReplayTest.hpp"

#include "Board.hpp"
#include "PulseCounter.hpp"
#include "Sensors.hpp"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char *TAG = "ReplayTest";

static constexpr uart_port_t CONSOLE_PORT = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
static constexpr int RECEIVE_BUFFER_BYTES = 256;
static constexpr uint32_t READER_STACK_BYTES = 3072;
static constexpr UBaseType_t READER_PRIORITY = 5;
static constexpr UBaseType_t COMMAND_QUEUE_LENGTH = 4;
static constexpr size_t COMMAND_BYTES = 32;
static constexpr size_t LINE_BYTES = 768;
static constexpr uint32_t MAX_INTERVAL_MS = 3600000;
static constexpr float US_PER_SECOND = 1000000.0F;

using Command = std::array<char, COMMAND_BYTES>;

static QueueHandle_t s_commands = nullptr;

//
//  A line of text built up piece by piece, so that it is written in one go and log lines
//  cannot land in the middle of it.
//
class Line
{
public:
    void Add(const char *format, ...) __attribute__((format(printf, 2, 3)));

    //
    //  A named number, or null when the sensor could not be read.
    //
    void AddValue(const char *name, bool valid, float value, int decimals);

    [[nodiscard]] const char *Text() const
    {
        return _text.data();
    }

private:
    std::array<char, LINE_BYTES> _text = {};
    size_t _length = 0;
};

void Line::Add(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    const int added = std::vsnprintf(_text.data() + _length, _text.size() - _length, format, arguments);
    va_end(arguments);
    if (added > 0)
    {
        _length = std::min(_length + static_cast<size_t>(added), _text.size() - 1);
    }
}

void Line::AddValue(const char *name, bool valid, float value, int decimals)
{
    if (valid)
    {
        Add(",\"%s\":%.*f", name, decimals, static_cast<double>(value));
    }
    else
    {
        Add(",\"%s\":null", name);
    }
}

//
//  Collect characters from one port into lines and queue them as commands.
//
template<typename ReadByte> [[noreturn]] static void CollectCommands(ReadByte readByte)
{
    Command command = {};
    size_t length = 0;
    while (true)
    {
        char character = 0;
        if (!readByte(character))
        {
            continue;
        }
        if ((character == '\n') || (character == '\r'))
        {
            if (length > 0)
            {
                xQueueSend(s_commands, &command, portMAX_DELAY);
            }
            command = {};
            length = 0;
        }
        else if (length < (command.size() - 1))
        {
            command[length++] = character;
        }
    }
}

static void ReadUart(void * /* argument */)
{
    CollectCommands([](char &character) { return uart_read_bytes(CONSOLE_PORT, &character, 1, portMAX_DELAY) == 1; });
}

static void ReadUsb(void * /* argument */)
{
    CollectCommands([](char &character) { return usb_serial_jtag_read_bytes(&character, 1, portMAX_DELAY) == 1; });
}

//
//  The ToughC5's USB port is the ESP32-C5's own USB-Serial/JTAG, which ESP-IDF only uses for
//  output when the console is the UART, so read both.
//
static esp_err_t StartReaders()
{
    s_commands = xQueueCreate(COMMAND_QUEUE_LENGTH, sizeof(Command));
    if (s_commands == nullptr)
    {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t result = uart_driver_install(CONSOLE_PORT, RECEIVE_BUFFER_BYTES, 0, 0, nullptr, 0);
    if (result == ESP_OK)
    {
        usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = RECEIVE_BUFFER_BYTES, .rx_buffer_size = RECEIVE_BUFFER_BYTES};
        result = usb_serial_jtag_driver_install(&usb);
    }
    if ((result == ESP_OK) && ((xTaskCreate(ReadUart, "uartCommands", READER_STACK_BYTES, nullptr, READER_PRIORITY, nullptr) != pdPASS) || (xTaskCreate(ReadUsb, "usbCommands", READER_STACK_BYTES, nullptr, READER_PRIORITY, nullptr) != pdPASS)))
    {
        result = ESP_ERR_NO_MEM;
    }
    return result;
}

//
//  Take one reading and print it.  The pulse counts are taken first, before the time the
//  sensors need.
//
static void TakeReading(Board::ToughC5 &board, PulseCounter &counter)
{
    static uint32_t sequence = 0;
    static PulseCounter::Counts last;

    const PulseCounter::Counts counts = counter.Take();
    const float seconds = static_cast<float>(counts.timeUs - last.timeUs) / US_PER_SECOND;
    const float windKmh = static_cast<float>(counts.windPulses - last.windPulses) * PulseCounter::KMH_PER_HZ / seconds;
    const float gustKmh = static_cast<float>(counts.gustPulses) * PulseCounter::KMH_PER_HZ / static_cast<float>(PulseCounter::GUST_SECONDS);

    Sensors::Sht3xReading sht3x;
    Sensors::Bme280Reading bme280;
    Sensors::Tsl2591Reading tsl2591;
    Sensors::Ads1115Reading ads1115;
    esp_err_t sht3xResult = board.ExternalPowerOn();
    esp_err_t bme280Result = sht3xResult;
    esp_err_t tsl2591Result = sht3xResult;
    esp_err_t ads1115Result = sht3xResult;
    if (sht3xResult == ESP_OK)
    {
        sht3xResult = Sensors::ReadSht3x(board.I2cBus(), sht3x);
        bme280Result = Sensors::ReadBme280(board.I2cBus(), bme280);
        tsl2591Result = Sensors::ReadTsl2591(board.I2cBus(), tsl2591);
        ads1115Result = Sensors::ReadAds1115(board.I2cBus(), ads1115);
    }
    const esp_err_t powerOffResult = board.ExternalPowerOff();

    Line line;
    line.Add("READING {\"sequence\":%" PRIu32 ",\"time_us\":%" PRId64 ",\"interval_us\":%" PRId64, sequence, counts.timeUs, counts.timeUs - last.timeUs);
    line.AddValue("sht31_temperature", sht3xResult == ESP_OK, sht3x.temperature, 3);
    line.AddValue("sht31_humidity", sht3xResult == ESP_OK, sht3x.humidity, 3);
    line.AddValue("bme280_temperature", bme280Result == ESP_OK, bme280.temperature, 2);
    line.AddValue("bme280_pressure", bme280Result == ESP_OK, bme280.pressure, 3);
    line.AddValue("bme280_humidity", bme280Result == ESP_OK, bme280.humidity, 3);
    //
    //  The driver gives NaN for a saturated light sensor, which JSON does not have.
    //
    line.AddValue("light", (tsl2591Result == ESP_OK) && (tsl2591.lux >= 0.0F), tsl2591.lux, 2);
    line.AddValue("uv", ads1115Result == ESP_OK, ads1115.uv, 4);
    line.AddValue("vane_volts", ads1115Result == ESP_OK, ads1115.volts[0], 4);
    line.AddValue("supply_volts", ads1115Result == ESP_OK, ads1115.volts[2], 4);
    line.Add(",\"wind_pulses\":%" PRIu32 ",\"rain_tips\":%" PRIu32, counts.windPulses, counts.rainTips);
    line.AddValue("wind_kmh", true, windKmh, 3);
    line.AddValue("gust_kmh", true, gustKmh, 3);
    line.AddValue("rain_mm", true, static_cast<float>(counts.rainTips - last.rainTips) * PulseCounter::MM_PER_TIP, 4);
    line.Add(",\"errors\":{");
    const char *separator = "";
    const auto addError = [&line, &separator](const char *name, esp_err_t result) {
        if (result != ESP_OK)
        {
            line.Add(R"(%s"%s":"%s")", separator, name, esp_err_to_name(result));
            separator = ",";
        }
    };
    addError("sht31", sht3xResult);
    addError("bme280", bme280Result);
    addError("tsl2591", tsl2591Result);
    addError("ads1115", ads1115Result);
    addError("power_off", powerOffResult);
    line.Add("}}");
    std::printf("%s\n", line.Text());

    last = counts;
    sequence++;
}

void ReplayTest::Run()
{
    static Board::ToughC5 board;
    static PulseCounter counter(static_cast<gpio_num_t>(CONFIG_WEATHER_STATION_WIND_GPIO), static_cast<gpio_num_t>(CONFIG_WEATHER_STATION_RAIN_GPIO));
    ESP_ERROR_CHECK(board.Initialise());
    ESP_ERROR_CHECK(counter.Start());
    ESP_ERROR_CHECK(StartReaders());
    ESP_LOGI(TAG, "Wind on G%d, rain on G%d", CONFIG_WEATHER_STATION_WIND_GPIO, CONFIG_WEATHER_STATION_RAIN_GPIO);
    std::printf("REPLAY ready\n");

    TickType_t interval = 0;
    TickType_t next = 0;
    while (true)
    {
        auto wait = portMAX_DELAY;
        if (interval > 0)
        {
            //
            //  The tick count wraps, so compare by difference.
            //
            const auto remaining = static_cast<int32_t>(next - xTaskGetTickCount());
            wait = (remaining > 0) ? static_cast<TickType_t>(remaining) : 0;
        }
        Command command = {};
        if (xQueueReceive(s_commands, &command, wait) != pdTRUE)
        {
            next += interval;
            TakeReading(board, counter);
        }
        else if (std::strcmp(command.data(), "read") == 0)
        {
            TakeReading(board, counter);
        }
        else if (std::strncmp(command.data(), "every ", 6) == 0)
        {
            const auto requestedMs = static_cast<uint32_t>(std::strtoul(command.data() + 6, nullptr, 10));
            interval = pdMS_TO_TICKS(std::min(requestedMs, MAX_INTERVAL_MS));
            next = xTaskGetTickCount() + interval;
            std::printf("REPLAY every %" PRIu32 " ms\n", static_cast<uint32_t>(pdTICKS_TO_MS(interval)));
        }
        else if (std::strcmp(command.data(), "ping") == 0)
        {
            std::printf("REPLAY ready\n");
        }
        else
        {
            std::printf("REPLAY unknown command\n");
        }
    }
}
