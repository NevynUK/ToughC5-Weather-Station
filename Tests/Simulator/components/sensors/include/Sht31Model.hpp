//
//  Simulated SHT31-D temperature and humidity sensor.
//
//  Single-shot measurements without clock stretching, the status commands and soft reset.
//  The heater, periodic modes and alerts are not modelled.
//
#pragma once

#include "SensorModel.hpp"

#include <array>

namespace Simulator
{

    class Sht31Model : public SensorModel
    {
    public:
        explicit Sht31Model(uint8_t address = 0x44);

        void Prepare(const Environment &environment) override;
        void Commit() override;
        void Reset() override;
        bool Addressed(bool read, int64_t nowUs) override;
        void Write(std::span<const uint8_t> data, int64_t nowUs) override;
        void Read(std::span<uint8_t> data, int64_t nowUs) override;

        static uint8_t Crc8(std::span<const uint8_t> data);

    private:
        static constexpr size_t FRAME_BYTES = 6;

        void StartMeasurement(int64_t nowUs, int64_t durationUs);

        std::array<uint8_t, FRAME_BYTES> _prepared = {};
        std::array<uint8_t, FRAME_BYTES> _current = {};
        std::array<uint8_t, FRAME_BYTES> _output = {};
        size_t _outputLength = 0;
        bool _measuring = false;
        int64_t _readyUs = 0;
        uint16_t _status = 0;
    };

} // namespace Simulator
