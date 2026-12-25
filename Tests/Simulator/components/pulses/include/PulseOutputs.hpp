//
//  The anemometer and rain gauge outputs: open drain, low when the contact is closed.
//
//  One hardware timer interrupts for each edge.  Not the RMT peripheral, whose symbols are too
//  short for the many seconds between pulses in a light wind.
//
#pragma once

#include "ReedSwitch.hpp"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#include <cstdint>

namespace Simulator
{

    class PulseOutputs
    {
    public:
        //
        //  Anemometer: 1 Hz is 2.4 km/h (Plan.md section 4.2).  Speeds are in 0.01 km/h.
        //
        //  cppcheck does not see uses in other files (false positive).
        // cppcheck-suppress unusedStructMember
        static constexpr uint32_t MAX_SPEED = 20000;

        //
        //  Rain tips are never closer than this; extra ones wait their turn.
        //
        static constexpr uint32_t MIN_TIP_INTERVAL_US = 200000;

        PulseOutputs(gpio_num_t wind, gpio_num_t rain) : _windPin(wind), _rainPin(rain)
        {
        }

        esp_err_t Start();
        void SetWind(uint32_t speed);
        void AddTips(uint32_t count, uint32_t intervalUs = MIN_TIP_INTERVAL_US);
        void SetBounce(uint32_t count, uint32_t intervalUs);
        void Stop();

        [[nodiscard]] uint32_t WindPulses();
        [[nodiscard]] uint32_t Tips();

    private:
        static bool OnAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *argument);
        [[nodiscard]] int64_t NowUs() const;
        void Update(int64_t nowUs);

        gpio_num_t _windPin;
        gpio_num_t _rainPin;
        gptimer_handle_t _timer = nullptr;
        portMUX_TYPE _lock = portMUX_INITIALIZER_UNLOCKED;
        // cppcheck-suppress unusedStructMember
        ReedSwitch _wind;
        // cppcheck-suppress unusedStructMember
        ReedSwitch _rain;
    };

} // namespace Simulator
