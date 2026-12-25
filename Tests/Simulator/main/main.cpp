//
//  Sensor simulator entry point.
//
//  Stands in for the weather station's I2C sensors, so that tests can choose what they read.
//  See Documentation/TestRunner.md.
//
#include "Console.hpp"
#include "I2cTarget.hpp"
#include "PulseOutputs.hpp"
#include "PulseTrack.hpp"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "Simulator";

extern "C" void app_main(void)
{
    static Simulator::SharedBus bus;
#if CONFIG_SIMULATOR_TARGET_LINK
    Simulator::I2cTarget &target = Simulator::LinkTarget(bus, UART_NUM_1, static_cast<gpio_num_t>(CONFIG_SIMULATOR_LINK_TX_GPIO), static_cast<gpio_num_t>(CONFIG_SIMULATOR_LINK_RX_GPIO));
    ESP_LOGI(TAG, "Sensors on the UART1 link");
#else
    Simulator::I2cTarget &target = Simulator::SoftwareTarget(bus, static_cast<gpio_num_t>(CONFIG_SIMULATOR_SDA_GPIO), static_cast<gpio_num_t>(CONFIG_SIMULATOR_SCL_GPIO), static_cast<gpio_num_t>(CONFIG_SIMULATOR_RAIL_GPIO));
    ESP_LOGI(TAG, "Sensors on I2C, SDA=G%d SCL=G%d", CONFIG_SIMULATOR_SDA_GPIO, CONFIG_SIMULATOR_SCL_GPIO);
#endif

    static Simulator::PulseOutputs pulses(static_cast<gpio_num_t>(CONFIG_SIMULATOR_WIND_GPIO), static_cast<gpio_num_t>(CONFIG_SIMULATOR_RAIN_GPIO));
    static Simulator::PulseTrack track(pulses);
    static Simulator::Console console(bus, target, pulses, track);
    ESP_ERROR_CHECK(pulses.Start());
    ESP_ERROR_CHECK(track.Start());
    ESP_ERROR_CHECK(console.Start());
    ESP_ERROR_CHECK(target.Start());
    console.Run();
}
