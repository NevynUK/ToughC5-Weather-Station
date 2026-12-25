//
//  Counts the anemometer and rain gauge reed switches while the main core is awake.
//
//  Used by the replay test until the LP core counter exists (Plan.md Phase 2), which will also
//  count in deep sleep.  A GPIO interrupt with software debounce, not the PCNT peripheral: its
//  glitch filter only covers microseconds, and contact bounce lasts milliseconds.
//
#pragma once

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include <array>
#include <cstddef>
#include <cstdint>

class PulseCounter
{
public:
    //
    //  Typical SparkFun weather meter conversions (Plan.md section 4.2).
    //
    //  cppcheck does not see uses in other files (false positive).
    // cppcheck-suppress unusedStructMember
    static constexpr float KMH_PER_HZ = 2.4F;
    // cppcheck-suppress unusedStructMember
    static constexpr float MM_PER_TIP = 0.2794F;

    struct Counts
    {
        int64_t timeUs = 0;      //  When they were taken, since boot.
        uint32_t windPulses = 0; //  Since Start().
        uint32_t rainTips = 0;   //  Since Start().
        uint32_t gustPulses = 0; //  The most in any 3 s since the last Take().
    };

    static constexpr uint32_t GUST_SECONDS = 3;

    PulseCounter(gpio_num_t wind, gpio_num_t rain) : _wind {.pin = wind}, _rain {.pin = rain}
    {
    }

    esp_err_t Start();

    //
    //  Read the counts and start a new gust period.
    //
    Counts Take();

private:
    struct Contact
    {
        gpio_num_t pin;
        int64_t lastEdgeUs = 0;
        uint32_t count = 0;
    };

    static void OnEdge(void *argument);
    static void OnSecond(void *argument);
    static void Count(Contact &contact, uint32_t status, int64_t nowUs);

    Contact _wind;
    Contact _rain;
    portMUX_TYPE _lock = portMUX_INITIALIZER_UNLOCKED;
    esp_timer_handle_t _timer = nullptr;
    //  The wind count at each of the last few seconds, oldest first from _oldest.
    // cppcheck-suppress unusedStructMember
    std::array<uint32_t, GUST_SECONDS> _history = {};
    size_t _oldest = 0;
    uint32_t _gustPulses = 0;
};
