//
//  Simulated ADS1115 ADC.
//
//  A0 is the wind vane, A1 the ML8511 UV sensor, A2 the 3V3 reference and A3 is not wired, as on
//  the station (Plan.md Phase 1 step 2).  The comparator is not modelled.
//
#pragma once

#include "SensorModel.hpp"

#include <array>

namespace Simulator
{

    class Ads1115Model : public SensorModel
    {
    public:
        explicit Ads1115Model(uint8_t address = 0x48);

        void Prepare(const Environment &environment) override;
        void Commit() override;
        void Reset() override;
        bool Addressed(bool read, int64_t nowUs) override;
        void Write(std::span<const uint8_t> data, int64_t nowUs) override;
        void Read(std::span<uint8_t> data, int64_t nowUs) override;

    private:
        static constexpr size_t INPUTS = 4;

        [[nodiscard]] uint16_t Convert() const;
        [[nodiscard]] int64_t ConversionTimeUs() const;

        std::array<int32_t, INPUTS> _preparedMicrovolts = {};
        std::array<int32_t, INPUTS> _microvolts = {};
        uint8_t _pointer = 0;
        uint16_t _conversion = 0;
        uint16_t _config = 0;
        uint16_t _thresholdLow = 0;
        uint16_t _thresholdHigh = 0;
        bool _converting = false;
        int64_t _readyUs = 0;
    };

} // namespace Simulator
