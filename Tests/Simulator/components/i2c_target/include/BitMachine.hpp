//
//  The I2C target protocol, worked out from the levels of SCL and SDA.
//
//  Call OnChange() each time either line changes; SdaLow() then says whether to pull SDA low.
//  Answers for every sensor on the bus.  There is no hardware code, so it can be tested on the
//  development machine (HostTests).
//
#pragma once

#include "SensorBus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Simulator
{

    class BitMachine
    {
    public:
        explicit BitMachine(SensorBus &bus) : _bus(bus)
        {
        }

        void OnChange(bool scl, bool sda, int64_t nowUs);

        [[nodiscard]] bool SdaLow() const
        {
            return _sdaLow;
        }

        //
        //  Hold SCL low while the coming falling edge is handled?  Only true once one of our
        //  addresses has matched, so the clock is never stretched for another device.
        //
        [[nodiscard]] bool WantsHold() const;

        //
        //  Transactions addressed to a simulated sensor, and those it NACKed.
        //
        [[nodiscard]] uint32_t Transactions() const
        {
            return _transactions;
        }

        [[nodiscard]] uint32_t Nacks() const
        {
            return _nacks;
        }

    private:
        enum class State : uint8_t { Idle, Address, Write, Read };

        static constexpr size_t BUFFER_BYTES = 32;

        void OnStart(int64_t nowUs);
        void OnClockRise(bool sda);
        void OnClockFall(int64_t nowUs);
        void OnByteReceived(int64_t nowUs);
        void SendNextBit(int64_t nowUs);
        void FinishWrite(int64_t nowUs);
        void GoIdle();

        SensorBus &_bus;
        SensorModel *_sensor = nullptr;
        State _state = State::Idle;
        bool _scl = true;
        bool _sda = true;
        bool _sdaLow = false;
        bool _acknowledge = false; //  In the ninth clock of a byte.
        bool _accepted = false;    //  That byte was acknowledged.
        bool _read = false;
        uint8_t _shift = 0;
        uint8_t _bits = 0;
        std::array<uint8_t, BUFFER_BYTES> _buffer = {};
        size_t _length = 0;
        size_t _position = 0;
        uint32_t _transactions = 0;
        uint32_t _nacks = 0;
    };

} // namespace Simulator
