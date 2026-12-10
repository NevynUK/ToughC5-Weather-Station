//
//  Phase 0 (bring-up) self-test, see Documentation/Plan.md Phase 0:
//    - step 2: scan the ToughC5's shared I2C bus and check the four internal devices answer;
//    - spike R1: the M5PM1 and M5IOE1 drivers and the esp-idf-lib sensor drivers (sht3x,
//      bmp280, tsl2591, ads111x) all work on the one i2c_master bus that i2cdev owns.
//
//  Results are logged as PASS/FAIL lines so that a test script can check them.
//
#pragma once

namespace SelfTest
{

    //
    //  Run the self-test once and return.
    //
    void Run();

} // namespace SelfTest
