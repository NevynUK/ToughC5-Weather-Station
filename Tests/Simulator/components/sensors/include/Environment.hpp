//
//  The conditions the simulated sensors report, in physical units.
//
#pragma once

namespace Simulator
{

    struct Environment
    {
        float temperatureC = 20.0F;
        float humidityPercent = 50.0F;
        float pressureHpa = 1013.25F;
        float lightLux = 100.0F;
        float uvMwPerCm2 = 0.0F;
        float vaneVolts = 2.533F; //  ADS1115 A0.
        float supplyVolts = 3.3F; //  ADS1115 A2, the 3V3 reference.
    };

} // namespace Simulator
