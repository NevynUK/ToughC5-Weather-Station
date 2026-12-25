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
static constexpr int RECEIVE_BUFFER_BYTES = 1024;
static constexpr size_t LINE_BYTES = 512;
static constexpr const char *SEPARATORS = " \t\r\n";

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

//
//  A whole number from the text, no greater than the maximum.
//
static bool ParseNumber(const char *text, uint32_t maximum, uint32_t &value)
{
    if ((text == nullptr) || (*text < '0') || (*text > '9'))
    {
        return false;
    }
    char *end = nullptr;
    const unsigned long long parsed = std::strtoull(text, &end, 10);
    if ((*end != '\0') || (parsed > maximum))
    {
        return false;
    }
    value = static_cast<uint32_t>(parsed);
    return true;
}

static void Answer(bool ok, const char *error)
{
    if (ok)
    {
        std::printf("OK\n");
    }
    else
    {
        std::printf("ERR %s\n", error);
    }
}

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
    else if (std::strcmp(command, "wind") == 0)
    {
        Wind(strtok_r(nullptr, SEPARATORS, &rest));
    }
    else if (std::strcmp(command, "tips") == 0)
    {
        const char *count = strtok_r(nullptr, SEPARATORS, &rest);
        Tips(count, strtok_r(nullptr, SEPARATORS, &rest));
    }
    else if (std::strcmp(command, "bounce") == 0)
    {
        const char *count = strtok_r(nullptr, SEPARATORS, &rest);
        Bounce(count, strtok_r(nullptr, SEPARATORS, &rest));
    }
    else if (std::strcmp(command, "track") == 0)
    {
        const char *action = strtok_r(nullptr, SEPARATORS, &rest);
        Track(action, &rest);
    }
    else if (std::strcmp(command, "reset") == 0)
    {
        _track.Stop();
        _track.Clear();
        _pulses.Stop();
        _pulses.SetBounce(0, 0);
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

void Simulator::Console::Wind(const char *text)
{
    static constexpr float MAX_KMH = static_cast<float>(PulseOutputs::MAX_SPEED) / 100.0F;
    char *end = nullptr;
    const float speed = (text == nullptr) ? -1.0F : std::strtof(text, &end);
    const bool ok = (end != nullptr) && (end != text) && (*end == '\0') && (speed >= 0.0F) && (speed <= MAX_KMH);
    if (ok)
    {
        _pulses.SetWind(static_cast<uint32_t>(std::lround(speed * 100.0F)));
    }
    Answer(ok, "usage: wind <0 to 200 km/h>");
}

void Simulator::Console::Tips(const char *count, const char *interval)
{
    static constexpr uint32_t MAX_COUNT = 10000;
    static constexpr uint32_t MAX_INTERVAL_MS = 3600000;
    uint32_t tips = 0;
    uint32_t intervalMs = PulseOutputs::MIN_TIP_INTERVAL_US / 1000;
    const bool ok = ParseNumber(count, MAX_COUNT, tips) && ((interval == nullptr) || ParseNumber(interval, MAX_INTERVAL_MS, intervalMs));
    if (ok)
    {
        _pulses.AddTips(tips, intervalMs * 1000);
    }
    Answer(ok, "usage: tips <count> [interval in ms]");
}

void Simulator::Console::Bounce(const char *count, const char *interval)
{
    static constexpr uint32_t MAX_COUNT = 50;
    static constexpr uint32_t MAX_INTERVAL_US = 10000;
    static constexpr uint32_t MIN_INTERVAL_US = 50;
    uint32_t bounces = 0;
    uint32_t intervalUs = 0;
    const bool ok = ParseNumber(count, MAX_COUNT, bounces) && ParseNumber(interval, MAX_INTERVAL_US, intervalUs) && ((bounces == 0) || (intervalUs >= MIN_INTERVAL_US));
    if (ok)
    {
        _pulses.SetBounce(bounces, intervalUs);
    }
    Answer(ok, "usage: bounce <0 to 50> <50 to 10000 us>");
}

void Simulator::Console::Track(const char *action, char **rest)
{
    static constexpr const char *USAGE = "usage: track clear|wind|rain|play|stop";
    if (action == nullptr)
    {
        Answer(false, USAGE);
        return;
    }
    if (std::strcmp(action, "stop") == 0)
    {
        _track.Stop();
        Answer(true, nullptr);
        return;
    }
    if (_track.IsPlaying())
    {
        Answer(false, "the track is playing");
        return;
    }

    const bool wind = std::strcmp(action, "wind") == 0;
    if (wind || (std::strcmp(action, "rain") == 0))
    {
        bool ok = true;
        const char *text = strtok_r(nullptr, SEPARATORS, rest);
        while (ok && (text != nullptr))
        {
            uint32_t value = 0;
            ok = ParseNumber(text, UINT32_MAX, value) && (wind ? _track.AddWind(value) : _track.AddTip(value));
            text = strtok_r(nullptr, SEPARATORS, rest);
        }
        Answer(ok, "bad value, or the track is full");
    }
    else if (std::strcmp(action, "clear") == 0)
    {
        _track.Clear();
        Answer(true, nullptr);
    }
    else if (std::strcmp(action, "play") == 0)
    {
        _track.Play();
        Answer(true, nullptr);
    }
    else
    {
        Answer(false, USAGE);
    }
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
    std::printf(" wind_pulses=%" PRIu32 " tips=%" PRIu32 " track_seconds=%zu track_tips=%zu playing=%s", _pulses.WindPulses(), _pulses.Tips(), _track.Seconds(), _track.TipCount(), _track.IsPlaying() ? "yes" : "no");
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
