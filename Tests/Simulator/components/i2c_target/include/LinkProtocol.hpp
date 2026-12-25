//
//  Whole I2C transactions carried over a serial line, for running in an emulator.
//
//  esp-emu does not emulate an I2C target, so a bridge on the host (Tests/Runner) takes each
//  transaction from the emulated station and sends it here.  Both directions use the same
//  frame:
//
//      start byte | body length | body | CRC-8 of the body (as the SHT31 uses)
//
//      Request (0xA5):  flags, address, read length, time in us (8 bytes, little endian), then
//                       the bytes written.  Flags: bit 0 = sensor supply on, bit 1 = there is a
//                       transaction (otherwise the frame only sets the supply).
//      Reply (0x5A):    1 for ACK or 0 for NACK, then the bytes read.
//
//  The time is the station's, so that conversion times are measured on its clock.
//
#pragma once

#include "SensorBus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Simulator
{

    class LinkProtocol
    {
    public:
        static constexpr size_t MAX_BODY_BYTES = 255;
        static constexpr size_t MAX_FRAME_BYTES = MAX_BODY_BYTES + 3;

        explicit LinkProtocol(SensorBus &bus) : _bus(bus)
        {
        }

        //
        //  Take one received byte.  Returns true when it completes a valid request, which
        //  Answer() then carries out.
        //
        bool Receive(uint8_t byte);

        //
        //  Carry out the request and return the reply frame, valid until the next call.
        //
        std::span<const uint8_t> Answer();

        [[nodiscard]] uint32_t Transactions() const
        {
            return _transactions;
        }

        [[nodiscard]] uint32_t Nacks() const
        {
            return _nacks;
        }

    private:
        enum class State : uint8_t { Start, Length, Body, Check };

        static bool Transact(SensorModel &sensor, std::span<const uint8_t> write, std::span<uint8_t> read, int64_t nowUs);

        SensorBus &_bus;
        State _state = State::Start;
        std::array<uint8_t, MAX_BODY_BYTES> _request = {};
        std::array<uint8_t, MAX_FRAME_BYTES> _reply = {};
        size_t _length = 0;
        size_t _received = 0;
        uint32_t _transactions = 0;
        uint32_t _nacks = 0;
    };

} // namespace Simulator
