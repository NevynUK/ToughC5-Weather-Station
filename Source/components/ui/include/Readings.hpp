//
//  Snapshot of the latest readings and station status that the screens show.  The UI only
//  reads this; it never talks to the sensors (Documentation/Plan.md §5.3).
//
#pragma once

#include <cstdint>

namespace Ui
{

    enum class PressureTrend : uint8_t
    {
        Falling,
        Steady,
        Rising
    };

    struct Readings
    {
        float temperatureC = 0.0F;
        float feelsLikeC = 0.0F;
        float humidityPercent = 0.0F;
        float dewPointC = 0.0F;
        float pressureHpa = 0.0F;
        PressureTrend pressureTrend = PressureTrend::Steady;
        float windKmh = 0.0F;
        float gustKmh = 0.0F;
        uint16_t windDirectionDegrees = 0;
        float rainTodayMm = 0.0F;
        float rainRateMmPerHour = 0.0F;
        float uvIndex = 0.0F;
        float lightLux = 0.0F;
        uint8_t batteryPercent = 0;
        bool charging = false;
        bool wifiConnected = false;
        bool simulated = false;
        uint32_t uptimeSeconds = 0;
    };

} // namespace Ui
