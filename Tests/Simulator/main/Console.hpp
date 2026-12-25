//
//  Text commands on the console UART, one per line.  Each is answered with a line starting OK
//  or ERR; log lines may come in between.
//
//      set <signal> <value>    temperature (C), humidity (%RH), pressure (hPa), light (lux),
//                              uv (mW/cm2), vane (V), supply (V)
//      reset                   back to the default conditions
//      status                  conditions, sensor supply and transaction counts
//
#pragma once

#include "Environment.hpp"
#include "I2cTarget.hpp"

namespace Simulator
{

    class Console
    {
    public:
        Console(SharedBus &bus, const I2cTarget &target) : _bus(bus), _target(target)
        {
        }

        esp_err_t Start();
        [[noreturn]] void Run();

    private:
        void Execute(char *line);
        void Set(const char *name, const char *text);
        void Status();
        void Apply();

        SharedBus &_bus;
        const I2cTarget &_target;
        //  cppcheck does not see a member used through its own members (false positive).
        // cppcheck-suppress unusedStructMember
        Environment _environment;
    };

} // namespace Simulator
