//
//  Software I2C target.  See I2cTarget.hpp.
//
#include "BitMachine.hpp"
#include "I2cTarget.hpp"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_intr_alloc.h"
#include "esp_timer.h"
#include "hal/gpio_ll.h"

#include <algorithm>

static const char *TAG = "SoftwareTarget";

namespace
{

    class GpioTarget : public Simulator::I2cTarget
    {
    public:
        GpioTarget(Simulator::SharedBus &bus, gpio_num_t sda, gpio_num_t scl, gpio_num_t rail) : _bus(bus), _machine(bus.sensors), _sda(sda), _scl(scl), _rail(rail)
        {
        }

        esp_err_t Start() override;

        [[nodiscard]] Simulator::TargetStatistics Statistics() const override
        {
            return {.transactions = _machine.Transactions(), .nacks = _machine.Nacks(), .longestInterruptUs = _longestInterruptUs};
        }

    private:
        static void Interrupt(void *argument);
        void OnInterrupt();

        Simulator::SharedBus &_bus;
        Simulator::BitMachine _machine;
        gpio_num_t _sda;
        gpio_num_t _scl;
        gpio_num_t _rail;
        bool _lastScl = true;
        uint32_t _longestInterruptUs = 0;
    };

} // namespace

esp_err_t GpioTarget::Start()
{
    //
    //  No pull-ups: the bus is pulled up to the station's own switched 3.3 V, so that nothing
    //  is fed into the station while its sensor supply is off.
    //
    gpio_config_t lines = {};
    lines.pin_bit_mask = (1ULL << _sda) | (1ULL << _scl);
    lines.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    lines.intr_type = GPIO_INTR_ANYEDGE;
    ESP_RETURN_ON_ERROR(gpio_set_level(_sda, 1), TAG, "SDA release");
    ESP_RETURN_ON_ERROR(gpio_set_level(_scl, 1), TAG, "SCL release");
    ESP_RETURN_ON_ERROR(gpio_config(&lines), TAG, "SDA and SCL");

    gpio_config_t rail = {};
    rail.pin_bit_mask = 1ULL << _rail;
    rail.mode = GPIO_MODE_INPUT;
    rail.pull_down_en = GPIO_PULLDOWN_ENABLE;
    rail.intr_type = GPIO_INTR_ANYEDGE;
    ESP_RETURN_ON_ERROR(gpio_config(&rail), TAG, "rail sense");

    portENTER_CRITICAL(&_bus.lock);
    _bus.sensors.SetPower(gpio_get_level(_rail) != 0);
    portEXIT_CRITICAL(&_bus.lock);
    return gpio_isr_register(Interrupt, this, ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM, nullptr);
}

void IRAM_ATTR GpioTarget::Interrupt(void *argument)
{
    static_cast<GpioTarget *>(argument)->OnInterrupt();
}

//
//  Runs on every edge of SDA, SCL and the rail.  The machine ignores a repeated level, so an
//  interrupt caused by our own output does no harm.
//
void IRAM_ATTR GpioTarget::OnInterrupt()
{
    const int64_t startUs = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&_bus.lock);

    uint32_t status = 0;
    gpio_ll_get_intr_status(&GPIO, 0, &status);
    gpio_ll_clear_intr_status(&GPIO, status);

    if ((status & (1UL << _rail)) != 0)
    {
        _bus.sensors.SetPower(gpio_ll_get_level(&GPIO, _rail) != 0);
    }

    const bool scl = gpio_ll_get_level(&GPIO, _scl) != 0;
    const bool sda = gpio_ll_get_level(&GPIO, _sda) != 0;
    const bool hold = _lastScl && !scl && _machine.WantsHold();
    _lastScl = scl;
    if (hold)
    {
        gpio_ll_set_level(&GPIO, _scl, 0);
    }
    _machine.OnChange(scl, sda, startUs);
    gpio_ll_set_level(&GPIO, _sda, _machine.SdaLow() ? 0 : 1);
    if (hold)
    {
        gpio_ll_set_level(&GPIO, _scl, 1);
    }

    portEXIT_CRITICAL_ISR(&_bus.lock);
    _longestInterruptUs = std::max(_longestInterruptUs, static_cast<uint32_t>(esp_timer_get_time() - startUs));
}

Simulator::I2cTarget &Simulator::SoftwareTarget(SharedBus &bus, gpio_num_t sda, gpio_num_t scl, gpio_num_t rail)
{
    static GpioTarget target(bus, sda, scl, rail);
    return target;
}
