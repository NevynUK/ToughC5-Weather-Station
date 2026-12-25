//
//  Weather station firmware entry point.
//
//  Runs the application chosen in menuconfig (Weather station > Application): the Phase 0
//  self-test, the power measurement loop, the display demonstration or the sensor replay test.
//
#include "DisplayDemo.hpp"
#include "PowerTest.hpp"
#include "ReplayTest.hpp"
#include "SelfTest.hpp"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "sdkconfig.h"

#include <cinttypes>
#include <cstdint>

static const char *TAG = "WeatherStation";

extern "C" void app_main(void)
{
    esp_chip_info_t chipInfo;
    esp_chip_info(&chipInfo);
    const uint16_t revisionMajor = chipInfo.revision / 100;
    const uint16_t revisionMinor = chipInfo.revision % 100;
    ESP_LOGI(TAG, "Weather station starting: %s rev %" PRIu16 ".%" PRIu16 ", %" PRIu8 " core(s)", CONFIG_IDF_TARGET, revisionMajor, revisionMinor, chipInfo.cores);
#if CONFIG_WEATHER_STATION_APP_POWER_TEST
    PowerTest::Run();
#elif CONFIG_WEATHER_STATION_APP_DISPLAY_DEMO
    DisplayDemo::Run();
#elif CONFIG_WEATHER_STATION_APP_REPLAY_TEST
    ReplayTest::Run();
#else
    SelfTest::Run();
#endif
}
