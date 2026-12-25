//
//  Reed switch counter.  See PulseCounter.hpp.
//
#include "PulseCounter.hpp"

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_intr_alloc.h"
#include "hal/gpio_ll.h"

#include <algorithm>

static const char *TAG = "PulseCounter";

static constexpr uint64_t SAMPLE_PERIOD_US = 1000000;

//
//  A closure counts only if the contact had been still for this long.  Bounces follow each other
//  faster, and at 120 km/h (50 Hz) the contact is still for 10 ms at a time.
//
static constexpr int64_t DEBOUNCE_US = 3000;

esp_err_t PulseCounter::Start()
{
    //
    //  The reed switches close to ground.  The internal pull-ups are for the bench; the station
    //  will have its own (Plan.md section 4.2).
    //
    gpio_config_t pins = {};
    pins.pin_bit_mask = (1ULL << _wind.pin) | (1ULL << _rain.pin);
    pins.mode = GPIO_MODE_INPUT;
    pins.pull_up_en = GPIO_PULLUP_ENABLE;
    pins.intr_type = GPIO_INTR_ANYEDGE;
    ESP_RETURN_ON_ERROR(gpio_config(&pins), TAG, "pulse pins");
    ESP_RETURN_ON_ERROR(gpio_isr_register(OnEdge, this, ESP_INTR_FLAG_IRAM, nullptr), TAG, "pulse interrupt");

    esp_timer_create_args_t timer = {};
    timer.callback = OnSecond;
    timer.arg = this;
    timer.name = "gust";
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer, &_timer), TAG, "gust timer");
    return esp_timer_start_periodic(_timer, SAMPLE_PERIOD_US);
}

PulseCounter::Counts PulseCounter::Take()
{
    portENTER_CRITICAL(&_lock);
    const Counts counts = {.timeUs = esp_timer_get_time(), .windPulses = _wind.count, .rainTips = _rain.count, .gustPulses = _gustPulses};
    _gustPulses = 0;
    portEXIT_CRITICAL(&_lock);
    return counts;
}

void IRAM_ATTR PulseCounter::OnEdge(void *argument)
{
    auto *counter = static_cast<PulseCounter *>(argument);
    const int64_t nowUs = esp_timer_get_time();
    uint32_t status = 0;
    gpio_ll_get_intr_status(&GPIO, 0, &status);
    gpio_ll_clear_intr_status(&GPIO, status);

    portENTER_CRITICAL_ISR(&counter->_lock);
    Count(counter->_wind, status, nowUs);
    Count(counter->_rain, status, nowUs);
    portEXIT_CRITICAL_ISR(&counter->_lock);
}

void IRAM_ATTR PulseCounter::Count(Contact &contact, uint32_t status, int64_t nowUs)
{
    if ((status & (1UL << contact.pin)) == 0)
    {
        return;
    }
    const bool closed = gpio_ll_get_level(&GPIO, contact.pin) == 0;
    if (closed && ((nowUs - contact.lastEdgeUs) >= DEBOUNCE_US))
    {
        contact.count++;
    }
    contact.lastEdgeUs = nowUs;
}

//
//  Each second: the pulses in the last three, and the most seen.
//
void PulseCounter::OnSecond(void *argument)
{
    auto *counter = static_cast<PulseCounter *>(argument);
    portENTER_CRITICAL(&counter->_lock);
    const uint32_t count = counter->_wind.count;
    counter->_gustPulses = std::max(counter->_gustPulses, count - counter->_history[counter->_oldest]);
    counter->_history[counter->_oldest] = count;
    counter->_oldest = (counter->_oldest + 1) % GUST_SECONDS;
    portEXIT_CRITICAL(&counter->_lock);
}
