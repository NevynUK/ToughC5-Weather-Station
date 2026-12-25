//
//  Interface of a simulated I2C sensor.
//
//  The models have no hardware or RTOS code, so they also build on the development machine
//  (HostTests).  Time is passed in rather than read: on hardware it is the simulator's own
//  clock, and in emulation it is the station's, so conversion times are right on both.
//
//  New conditions arrive in two steps.  Prepare() does the slow conversion to raw register
//  values and may use floating point; Commit() only copies the result.  Commit() and the bus
//  functions may run in an interrupt or with interrupts masked, and must stay short, and the
//  caller must keep them from overlapping.
//
#pragma once

#include "Environment.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Simulator
{

    class SensorModel
    {
    public:
        explicit SensorModel(uint8_t address) : _address(address)
        {
        }

        virtual ~SensorModel() = default;
        SensorModel(const SensorModel &) = delete;
        SensorModel &operator=(const SensorModel &) = delete;
        SensorModel(SensorModel &&) = delete;
        SensorModel &operator=(SensorModel &&) = delete;

        [[nodiscard]] uint8_t Address() const
        {
            return _address;
        }

        virtual void Prepare(const Environment &environment) = 0;
        virtual void Commit() = 0;

        //
        //  Back to the power-on state.
        //
        virtual void Reset() = 0;

        //
        //  The controller has sent the address.  Return false to NACK it.
        //
        virtual bool Addressed(bool read, int64_t nowUs) = 0;

        //
        //  The bytes of one write, up to the STOP or repeated START.
        //
        virtual void Write(std::span<const uint8_t> data, int64_t nowUs) = 0;

        //
        //  Fill the buffer with the bytes the controller would read from here on.
        //
        virtual void Read(std::span<uint8_t> data, int64_t nowUs) = 0;

    private:
        uint8_t _address;
    };

} // namespace Simulator
