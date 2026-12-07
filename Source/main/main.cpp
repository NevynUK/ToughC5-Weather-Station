//
//  Weather station firmware entry point.
//
//  Placeholder application for Phase 0 (bring-up): it logs the chip details so that the
//  build, flash and debug set-up can be checked.  See Documentation/Plan.md.
//
#include "esp_chip_info.h"
#include "esp_log.h"

static const char *TAG = "WeatherStation";

extern "C" void app_main(void)
{
    esp_chip_info_t chipInfo;
    esp_chip_info(&chipInfo);
    ESP_LOGI(TAG, "Weather station starting: %s rev %d.%d, %d core(s)", CONFIG_IDF_TARGET,
             chipInfo.revision / 100, chipInfo.revision % 100, chipInfo.cores);
}
