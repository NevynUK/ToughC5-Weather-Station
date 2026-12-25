//
//  Anemometer and rain gauge outputs.  See PulseOutputs.hpp.
//
#include "PulseOutputs.hpp"

#include "esp_attr.h"
#include "esp_check.h"

#include <algorithm>

static const char *TAG = "PulseOutputs";

static constexpr uint32_t TIMER_HZ = 1000000;

//
//  An alarm set for a time that has just passed would not fire, so leave time to set it.
//
static constexpr int64_t ALARM_MARGIN_US = 20;

esp_err_t Simulator::PulseOutputs::Start()
{
    ESP_RETURN_ON_ERROR(gpio_set_level(_windPin, 1), TAG, "wind pin");
    ESP_RETURN_ON_ERROR(gpio_set_level(_rainPin, 1), TAG, "rain pin");
    gpio_config_t pins = {};
    pins.pin_bit_mask = (1ULL << _windPin) | (1ULL << _rainPin);
    pins.mode = GPIO_MODE_OUTPUT_OD; //  The pull-up is on the station's side.
    ESP_RETURN_ON_ERROR(gpio_config(&pins), TAG, "pulse pins");

    gptimer_config_t config = {};
    config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    config.direction = GPTIMER_COUNT_UP;
    config.resolution_hz = TIMER_HZ;
    ESP_RETURN_ON_ERROR(gptimer_new_timer(&config, &_timer), TAG, "timer");
    gptimer_event_callbacks_t callbacks = {};
    callbacks.on_alarm = OnAlarm;
    ESP_RETURN_ON_ERROR(gptimer_register_event_callbacks(_timer, &callbacks, this), TAG, "timer callback");
    ESP_RETURN_ON_ERROR(gptimer_enable(_timer), TAG, "timer enable");
    return gptimer_start(_timer);
}

void Simulator::PulseOutputs::SetWind(uint32_t speed)
{
    //
    //  mHz = speed / 100 / 2.4 * 1000.
    //
    const uint32_t milliHertz = (std::min(speed, MAX_SPEED) * 25) / 6;
    portENTER_CRITICAL(&_lock);
    const int64_t nowUs = NowUs();
    _wind.SetFrequency(milliHertz, nowUs);
    Update(nowUs);
    portEXIT_CRITICAL(&_lock);
}

void Simulator::PulseOutputs::AddTips(uint32_t count, uint32_t intervalUs)
{
    portENTER_CRITICAL(&_lock);
    const int64_t nowUs = NowUs();
    _rain.AddPulses(count, std::max(intervalUs, MIN_TIP_INTERVAL_US), nowUs);
    Update(nowUs);
    portEXIT_CRITICAL(&_lock);
}

void Simulator::PulseOutputs::SetBounce(uint32_t count, uint32_t intervalUs)
{
    portENTER_CRITICAL(&_lock);
    _wind.SetBounce(count, intervalUs);
    _rain.SetBounce(count, intervalUs);
    portEXIT_CRITICAL(&_lock);
}

void Simulator::PulseOutputs::Stop()
{
    portENTER_CRITICAL(&_lock);
    _wind.Stop();
    _rain.Stop();
    Update(NowUs());
    portEXIT_CRITICAL(&_lock);
}

uint32_t Simulator::PulseOutputs::WindPulses()
{
    portENTER_CRITICAL(&_lock);
    const uint32_t pulses = _wind.Pulses();
    portEXIT_CRITICAL(&_lock);
    return pulses;
}

uint32_t Simulator::PulseOutputs::Tips()
{
    portENTER_CRITICAL(&_lock);
    const uint32_t tips = _rain.Pulses();
    portEXIT_CRITICAL(&_lock);
    return tips;
}

bool IRAM_ATTR Simulator::PulseOutputs::OnAlarm(gptimer_handle_t /* timer */, const gptimer_alarm_event_data_t * /* event */, void *argument)
{
    auto *outputs = static_cast<PulseOutputs *>(argument);
    portENTER_CRITICAL_ISR(&outputs->_lock);
    outputs->Update(outputs->NowUs());
    portEXIT_CRITICAL_ISR(&outputs->_lock);
    return false;
}

int64_t IRAM_ATTR Simulator::PulseOutputs::NowUs() const
{
    uint64_t count = 0;
    gptimer_get_raw_count(_timer, &count);
    return static_cast<int64_t>(count);
}

//
//  Set both pins for this moment and the alarm for the next edge.  Call with the lock held.
//
void IRAM_ATTR Simulator::PulseOutputs::Update(int64_t nowUs)
{
    gpio_set_level(_windPin, _wind.Advance(nowUs) ? 0 : 1);
    gpio_set_level(_rainPin, _rain.Advance(nowUs) ? 0 : 1);
    const int64_t nextUs = std::min(_wind.NextUs(), _rain.NextUs());
    if (nextUs == ReedSwitch::NEVER)
    {
        gptimer_set_alarm_action(_timer, nullptr);
        return;
    }
    gptimer_alarm_config_t alarm = {};
    alarm.alarm_count = static_cast<uint64_t>(std::max(nextUs, NowUs() + ALARM_MARGIN_US));
    gptimer_set_alarm_action(_timer, &alarm);
}
