//
//  A reed switch that closes at a steady rate (the anemometer) or a set number of times (the
//  rain gauge), with optional contact bounce.
//
//  Works out when each edge is due.  There is no hardware code, so it can be tested on the
//  development machine (HostTests).  All times are in microseconds.
//
#pragma once

#include <cstdint>
#include <limits>

namespace Simulator
{

    class ReedSwitch
    {
    public:
        //  cppcheck does not see uses in other files (false positive).
        // cppcheck-suppress unusedStructMember
        static constexpr int64_t NEVER = std::numeric_limits<int64_t>::max();

        //
        //  Close at this rate until told otherwise; 0 stops.  A change of rate keeps the phase,
        //  as an anemometer does, so the number of pulses is right however often it changes.
        //
        void SetFrequency(uint32_t milliHertz, int64_t nowUs);

        //
        //  Close this many more times, at least the interval apart.
        //
        void AddPulses(uint32_t count, uint32_t intervalUs, int64_t nowUs);

        //
        //  Each closure opens and closes again this many times first, changing at this interval.
        //  As many bounces are made as fit in the time the contact is closed.
        //
        void SetBounce(uint32_t count, uint32_t intervalUs);

        //
        //  Open the contact and forget any pulses still to come.
        //
        void Stop();

        //
        //  Carry out every edge that is due and return whether the contact is closed.
        //
        bool Advance(int64_t nowUs);

        //
        //  When the next edge is due, or NEVER.
        //
        [[nodiscard]] int64_t NextUs() const;

        //
        //  Closures started, not counting bounces.
        //
        [[nodiscard]] uint32_t Pulses() const
        {
            return _pulses;
        }

    private:
        void StartClosure();

        bool _closed = false;
        bool _steady = false;       //  Running at a rate, not for a count.
        uint32_t _remaining = 0;    //  Pulses still to come when not steady.
        int64_t _periodUs = 0;      //  0 when stopped.
        int64_t _phase = 1LL << 16; //  Part of a period left before the next closure, in 1/65536.
        int64_t _startUs = -(1LL << 40);
        int64_t _nextStartUs = 0;
        int64_t _closedUs = 0;
        uint32_t _edge = 0; //  Next edge of the closure in progress; 0 when there is none.
        uint32_t _edges = 0;
        uint32_t _bounces = 0;
        uint32_t _bounceUs = 0;
        uint32_t _pulses = 0;
    };

} // namespace Simulator
