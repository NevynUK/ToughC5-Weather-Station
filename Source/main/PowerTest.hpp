//
//  Power measurement application, Plan.md Phase 0 spike R3.
//
//  Each wake: switch on the external power, read every sensor, log the readings, switch the
//  power off again and deep sleep for CONFIG_WEATHER_STATION_POWER_TEST_SLEEP_S seconds.  Waking from
//  deep sleep restarts the firmware, so the cycle repeats.
//
#pragma once

namespace PowerTest
{

    //
    //  Run one measurement cycle and enter deep sleep; does not return.
    //
    [[noreturn]] void Run();

} // namespace PowerTest
