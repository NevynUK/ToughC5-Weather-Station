//
//  Simulated TSL2591 light sensor.
//
//  The two channel counts are chosen so that the esp-idf-lib driver's lux formula gives the
//  wanted light level at the current gain and integration time.  Interrupts are not modelled.
//
#pragma once

#include "SensorModel.hpp"

#include <array>

namespace Simulator
{

    class Tsl2591Model : public SensorModel
    {
    public:
        static constexpr size_t GAINS = 4;
        static constexpr size_t INTEGRATION_TIMES = 6;

        struct Counts
        {
            uint16_t full = 0;
            uint16_t infrared = 0;
        };

        Tsl2591Model();

        void Prepare(const Environment &environment) override;
        void Commit() override;
        void Reset() override;
        bool Addressed(bool read, int64_t nowUs) override;
        void Write(std::span<const uint8_t> data, int64_t nowUs) override;
        void Read(std::span<uint8_t> data, int64_t nowUs) override;

        static Counts CountsFor(float lux, size_t gain, size_t integrationTime);

    private:
        using Table = std::array<std::array<Counts, INTEGRATION_TIMES>, GAINS>;

        void WriteRegister(uint8_t reg, uint8_t value, int64_t nowUs);
        [[nodiscard]] uint8_t ReadRegister(uint8_t reg) const;

        Table _prepared = {};
        Table _current = {};
        //  cppcheck does not see a member used through its own members (false positive).
        // cppcheck-suppress unusedStructMember
        Counts _data;
        uint8_t _pointer = 0;
        uint8_t _enable = 0;
        uint8_t _control = 0;
        uint8_t _persist = 0;
        bool _valid = false;
        int64_t _nextCycleUs = 0;
    };

} // namespace Simulator
