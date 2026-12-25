//
//  Plays an uploaded track of wind speeds, one a second, and rain tip times.
//
//  The track always plays in real time, whatever the time compression, because the pulse rate is
//  the wind speed (TestRunner.md section 7).
//
#pragma once

#include "PulseOutputs.hpp"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace Simulator
{

    class PulseTrack
    {
    public:
        static constexpr size_t MAX_SECONDS = 57600; //  16 hours.
        static constexpr size_t MAX_TIPS = 4096;

        explicit PulseTrack(PulseOutputs &outputs) : _outputs(outputs)
        {
        }

        esp_err_t Start();

        //
        //  The track can only be changed while it is not playing.  Add functions return false
        //  when it is full, a speed is out of range or the tip times go backwards.
        //
        void Clear();
        bool AddWind(uint32_t speed);
        bool AddTip(uint32_t timeMs);
        void Play();
        void Stop();

        [[nodiscard]] bool IsPlaying() const
        {
            return _playing;
        }

        [[nodiscard]] size_t Seconds() const
        {
            return _seconds;
        }

        [[nodiscard]] size_t TipCount() const
        {
            return _tipCount;
        }

    private:
        static void Task(void *argument);
        [[noreturn]] void Run();
        void PlayOnce();

        PulseOutputs &_outputs;
        TaskHandle_t _task = nullptr;
        std::atomic<bool> _playing = false;
        std::atomic<bool> _stop = false;
        size_t _seconds = 0;
        size_t _tipCount = 0;
        // cppcheck-suppress unusedStructMember
        std::array<uint16_t, MAX_SECONDS> _speeds = {};
        // cppcheck-suppress unusedStructMember
        std::array<uint32_t, MAX_TIPS> _tips = {};
    };

} // namespace Simulator
