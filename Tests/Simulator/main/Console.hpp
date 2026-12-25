//
//  Text commands on the console UART, one per line.  Each is answered with a line starting OK
//  or ERR; log lines may come in between.
//
//      set <signal> <value>    temperature (C), humidity (%RH), pressure (hPa), light (lux),
//                              uv (mW/cm2), vane (V), supply (V)
//      wind <km/h>             anemometer pulses at this speed
//      tips <count> [ms]       rain gauge tips, this far apart (at least 200 ms)
//      bounce <count> <us>     contact bounces on both, and the time between changes
//      track clear             forget the wind and rain track
//      track wind <n> ...      add wind speeds in 0.01 km/h, one for each second
//      track rain <ms> ...     add tip times from the start of the track
//      track play, track stop
//      reset                   back to the default conditions, with no wind, rain or track
//      status                  conditions, sensor supply and transaction counts
//
#pragma once

#include "Environment.hpp"
#include "I2cTarget.hpp"
#include "PulseOutputs.hpp"
#include "PulseTrack.hpp"

namespace Simulator
{

    class Console
    {
    public:
        Console(SharedBus &bus, const I2cTarget &target, PulseOutputs &pulses, PulseTrack &track) : _bus(bus), _target(target), _pulses(pulses), _track(track)
        {
        }

        esp_err_t Start();
        [[noreturn]] void Run();

    private:
        void Execute(char *line);
        void Set(const char *name, const char *text);
        void Wind(const char *text);
        void Tips(const char *count, const char *interval);
        void Bounce(const char *count, const char *interval);
        void Track(const char *action, char **rest);
        void Status();
        void Apply();

        SharedBus &_bus;
        const I2cTarget &_target;
        PulseOutputs &_pulses;
        PulseTrack &_track;
        //  cppcheck does not see a member used through its own members (false positive).
        // cppcheck-suppress unusedStructMember
        Environment _environment;
    };

} // namespace Simulator
