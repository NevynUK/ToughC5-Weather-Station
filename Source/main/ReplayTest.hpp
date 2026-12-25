//
//  Sensor replay test application (Documentation/TestRunner.md).
//
//  Reads every sensor, and the wind and rain counts, when told to, and prints the result as one
//  line for the test runner.  Commands arrive on the console UART or the USB port, one per line:
//
//      read            take one reading
//      every <ms>      take a reading at this interval; 0 stops
//      ping            answered with "REPLAY ready", which is also printed at the start
//
//  Each reading is a line starting "READING " followed by JSON.  A sensor that failed has null
//  values and its error in "errors".  The board stays awake throughout.
//
#pragma once

namespace ReplayTest
{

    //
    //  Start the board and pulse counters, then answer commands; does not return.
    //
    [[noreturn]] void Run();

} // namespace ReplayTest
