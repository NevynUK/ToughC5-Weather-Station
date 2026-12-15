//
//  Display demonstration: the LVGL screens on the ToughC5 with simulated readings, while
//  no sensors are connected (Documentation/Plan.md Phase 1 step 7, §5.3).
//
//    - splash screen for 15 s after a reset;
//    - readings screen, refreshed every 2 s; the gear button opens the settings screen and
//      its Close button returns;
//    - after 30 s without a touch the display sleeps (backlight off, panel asleep); a touch
//      wakes it on the readings screen.
//
//  The board stays awake: deep sleep with a touch wake through the M5PM1 comes later.
//
#pragma once

namespace DisplayDemo
{

    //
    //  Run the demonstration; does not return.
    //
    void Run();

} // namespace DisplayDemo
