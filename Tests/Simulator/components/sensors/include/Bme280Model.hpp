//
//  Simulated BME280 temperature, pressure and humidity sensor.
//
//  A fixed set of calibration constants is served, and the raw readings are found by searching
//  the datasheet's own compensation formulas for the values that give the wanted conditions.
//  Forced and sleep modes are modelled; normal mode converts continuously without the standby
//  time, and the filter is ignored.
//
#pragma once

#include "SensorModel.hpp"

#include <array>

namespace Simulator
{

    class Bme280Model : public SensorModel
    {
    public:
        explicit Bme280Model(uint8_t address = 0x77);

        void Prepare(const Environment &environment) override;
        void Commit() override;
        void Reset() override;
        bool Addressed(bool read, int64_t nowUs) override;
        void Write(std::span<const uint8_t> data, int64_t nowUs) override;
        void Read(std::span<uint8_t> data, int64_t nowUs) override;

        //
        //  The datasheet's compensation formulas with this model's constants: hundredths of a
        //  degree C, Pa in 24.8 fixed point and %RH in 22.10 fixed point.
        //
        static int32_t CompensateTemperature(int32_t raw, int32_t &fineTemperature);
        static uint32_t CompensatePressure(int32_t raw, int32_t fineTemperature);
        static uint32_t CompensateHumidity(int32_t raw, int32_t fineTemperature);

    private:
        static constexpr size_t DATA_BYTES = 8;

        void Update(int64_t nowUs);
        void WriteRegister(uint8_t reg, uint8_t value, int64_t nowUs);
        [[nodiscard]] uint8_t ReadRegister(uint8_t reg) const;
        [[nodiscard]] int64_t MeasurementTimeUs() const;

        std::array<uint8_t, DATA_BYTES> _prepared = {};
        std::array<uint8_t, DATA_BYTES> _current = {};
        std::array<uint8_t, DATA_BYTES> _data = {};
        uint8_t _pointer = 0;
        uint8_t _controlHumidity = 0;
        uint8_t _activeControlHumidity = 0; //  Takes effect on a write to ctrl_meas.
        uint8_t _controlMeasure = 0;
        uint8_t _config = 0;
        bool _measuring = false;
        bool _starting = false;
        int64_t _measureReadyUs = 0;
        int64_t _startedUs = 0;
    };

} // namespace Simulator
