//
//  Wind and rain track.  See PulseTrack.hpp.
//
#include "PulseTrack.hpp"

#include <algorithm>

static constexpr uint32_t TASK_STACK_BYTES = 3072;
static constexpr UBaseType_t TASK_PRIORITY = 12;
static constexpr uint32_t MS_PER_SECOND = 1000;

esp_err_t Simulator::PulseTrack::Start()
{
    return (xTaskCreate(Task, "track", TASK_STACK_BYTES, this, TASK_PRIORITY, &_task) == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

void Simulator::PulseTrack::Clear()
{
    _seconds = 0;
    _tipCount = 0;
}

bool Simulator::PulseTrack::AddWind(uint32_t speed)
{
    if ((_seconds == MAX_SECONDS) || (speed > PulseOutputs::MAX_SPEED))
    {
        return false;
    }
    _speeds[_seconds++] = static_cast<uint16_t>(speed);
    return true;
}

bool Simulator::PulseTrack::AddTip(uint32_t timeMs)
{
    if ((_tipCount == MAX_TIPS) || ((_tipCount > 0) && (timeMs < _tips[_tipCount - 1])))
    {
        return false;
    }
    _tips[_tipCount++] = timeMs;
    return true;
}

void Simulator::PulseTrack::Play()
{
    _stop = false;
    _playing = true;
    xTaskNotifyGive(_task);
}

//
//  Returns once the track has stopped, so that it can be changed.
//
void Simulator::PulseTrack::Stop()
{
    _stop = true;
    xTaskNotifyGive(_task);
    while (_playing)
    {
        vTaskDelay(1);
    }
}

void Simulator::PulseTrack::Task(void *argument)
{
    static_cast<PulseTrack *>(argument)->Run();
}

void Simulator::PulseTrack::Run()
{
    while (true)
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (_playing)
        {
            PlayOnce();
            _playing = false;
        }
    }
}

//
//  Every time is worked out from the start, so delays do not add up.
//
void Simulator::PulseTrack::PlayOnce()
{
    const TickType_t start = xTaskGetTickCount();
    size_t second = 0;
    size_t tip = 0;
    while (!_stop)
    {
        const uint32_t elapsedMs = pdTICKS_TO_MS(xTaskGetTickCount() - start);
        while ((tip < _tipCount) && (_tips[tip] <= elapsedMs))
        {
            _outputs.AddTips(1);
            tip++;
        }
        const size_t current = elapsedMs / MS_PER_SECOND;
        if (current >= second)
        {
            _outputs.SetWind((current < _seconds) ? _speeds[current] : 0);
            second = current + 1;
        }
        if ((current >= _seconds) && (tip == _tipCount))
        {
            return;
        }
        uint32_t nextMs = static_cast<uint32_t>(second) * MS_PER_SECOND;
        if (tip < _tipCount)
        {
            nextMs = std::min(nextMs, _tips[tip]);
        }
        ulTaskNotifyTake(pdTRUE, std::max<TickType_t>(pdMS_TO_TICKS(nextMs - elapsedMs), 1));
    }
    _outputs.Stop();
}
