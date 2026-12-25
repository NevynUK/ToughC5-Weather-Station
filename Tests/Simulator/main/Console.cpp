//
//  Text commands.  See Console.hpp.
//
#include "Console.hpp"

#include "driver/uart_vfs.h"
#include "esp_check.h"
#include "sdkconfig.h"

#include <array>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char *TAG = "Console";

static constexpr uart_port_t CONSOLE_PORT = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
static constexpr int RECEIVE_BUFFER_BYTES = 512;
static constexpr size_t LINE_BYTES = 128;

struct Signal
{
    const char *name;
    float Simulator::Environment::*value;
    float minimum;
    float maximum;
};

static constexpr std::array SIGNALS = {
    Signal {.name = "temperature", .value = &Simulator::Environment::temperatureC, .minimum = -40.0F, .maximum = 85.0F},
    Signal {.name = "humidity", .value = &Simulator::Environment::humidityPercent, .minimum = 0.0F, .maximum = 100.0F},
    Signal {.name = "pressure", .value = &Simulator::Environment::pressureHpa, .minimum = 300.0F, .maximum = 1100.0F},
    Signal {.name = "light", .value = &Simulator::Environment::lightLux, .minimum = 0.0F, .maximum = 200000.0F},
    Signal {.name = "uv", .value = &Simulator::Environment::uvMwPerCm2, .minimum = 0.0F, .maximum = 15.0F},
    Signal {.name = "vane", .value = &Simulator::Environment::vaneVolts, .minimum = 0.0F, .maximum = 3.6F},
    Signal {.name = "supply", .value = &Simulator::Environment::supplyVolts, .minimum = 0.0F, .maximum = 3.6F},
};

esp_err_t Simulator::Console::Start()
{
    ESP_RETURN_ON_ERROR(uart_driver_install(CONSOLE_PORT, RECEIVE_BUFFER_BYTES, 0, 0, nullptr, 0), TAG, "UART driver");
    uart_vfs_dev_use_driver(CONSOLE_PORT);
    uart_vfs_dev_port_set_rx_line_endings(CONSOLE_PORT, ESP_LINE_ENDINGS_LF);
    Apply();
    return ESP_OK;
}

void Simulator::Console::Run()
{
    std::printf("OK ready\n");
    while (true)
    {
        std::array<char, LINE_BYTES> line = {};
        if (std::fgets(line.data(), static_cast<int>(line.size()), stdin) != nullptr)
        {
            Execute(line.data());
        }
        else
        {
            std::clearerr(stdin);
        }
    }
}

void Simulator::Console::Execute(char *line)
{
    static constexpr const char *SEPARATORS = " \t\r\n";
    char *rest = nullptr;
    const char *command = strtok_r(line, SEPARATORS, &rest);
    if (command == nullptr)
    {
        return;
    }
    if (std::strcmp(command, "set") == 0)
    {
        const char *name = strtok_r(nullptr, SEPARATORS, &rest);
        const char *value = strtok_r(nullptr, SEPARATORS, &rest);
        Set(name, value);
    }
    else if (std::strcmp(command, "reset") == 0)
    {
        _environment = {};
        Apply();
        std::printf("OK\n");
    }
    else if (std::strcmp(command, "status") == 0)
    {
        Status();
    }
    else
    {
        std::printf("ERR unknown command\n");
    }
}

void Simulator::Console::Set(const char *name, const char *text)
{
    if ((name == nullptr) || (text == nullptr))
    {
        std::printf("ERR usage: set <signal> <value>\n");
        return;
    }
    for (const Signal &signal: SIGNALS)
    {
        if (std::strcmp(signal.name, name) == 0)
        {
            char *end = nullptr;
            const float value = std::strtof(text, &end);
            if ((end == text) || (*end != '\0') || !std::isfinite(value) || (value < signal.minimum) || (value > signal.maximum))
            {
                std::printf("ERR %s must be a number from %g to %g\n", name, static_cast<double>(signal.minimum), static_cast<double>(signal.maximum));
                return;
            }
            _environment.*signal.value = value;
            Apply();
            std::printf("OK\n");
            return;
        }
    }
    std::printf("ERR unknown signal\n");
}

void Simulator::Console::Status()
{
    portENTER_CRITICAL(&_bus.lock);
    const bool powered = _bus.sensors.IsPowered();
    const TargetStatistics statistics = _target.Statistics();
    portEXIT_CRITICAL(&_bus.lock);

    std::printf("OK");
    for (const Signal &signal: SIGNALS)
    {
        std::printf(" %s=%.3f", signal.name, static_cast<double>(_environment.*signal.value));
    }
    std::printf(" power=%s transactions=%" PRIu32 " nacks=%" PRIu32 " longest_interrupt_us=%" PRIu32 "\n", powered ? "on" : "off", statistics.transactions, statistics.nacks, statistics.longestInterruptUs);
}

//
//  The conversion is slow, so only the copy of its result is done under the lock.
//
void Simulator::Console::Apply()
{
    _bus.sensors.Prepare(_environment);
    portENTER_CRITICAL(&_bus.lock);
    _bus.sensors.Commit();
    portEXIT_CRITICAL(&_bus.lock);
}
