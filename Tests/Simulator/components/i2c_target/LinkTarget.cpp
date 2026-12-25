//
//  I2C transactions over a UART, for an emulator.  See LinkProtocol.hpp.
//
#include "I2cTarget.hpp"
#include "LinkProtocol.hpp"
#include "esp_check.h"
#include "freertos/task.h"

static const char *TAG = "LinkTarget";

static constexpr int BAUD_RATE = 921600;
static constexpr int RECEIVE_BUFFER_BYTES = 1024;
static constexpr uint32_t TASK_STACK_BYTES = 4096;
static constexpr UBaseType_t TASK_PRIORITY = 10;

namespace
{

    class UartTarget : public Simulator::I2cTarget
    {
    public:
        UartTarget(Simulator::SharedBus &bus, uart_port_t port, gpio_num_t tx, gpio_num_t rx) : _bus(bus), _protocol(bus.sensors), _port(port), _tx(tx), _rx(rx)
        {
        }

        esp_err_t Start() override;

        [[nodiscard]] Simulator::TargetStatistics Statistics() const override
        {
            return {.transactions = _protocol.Transactions(), .nacks = _protocol.Nacks()};
        }

    private:
        static void Task(void *argument);
        [[noreturn]] void Run();

        Simulator::SharedBus &_bus;
        Simulator::LinkProtocol _protocol;
        uart_port_t _port;
        gpio_num_t _tx;
        gpio_num_t _rx;
    };

} // namespace

esp_err_t UartTarget::Start()
{
    uart_config_t config = {};
    config.baud_rate = BAUD_RATE;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;
    ESP_RETURN_ON_ERROR(uart_driver_install(_port, RECEIVE_BUFFER_BYTES, 0, 0, nullptr, 0), TAG, "UART driver");
    ESP_RETURN_ON_ERROR(uart_param_config(_port, &config), TAG, "UART settings");
    ESP_RETURN_ON_ERROR(uart_set_pin(_port, _tx, _rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), TAG, "UART pins");
    //
    //  Interrupt on every byte rather than after a pause: the station waits for each answer.
    //
    ESP_RETURN_ON_ERROR(uart_set_rx_full_threshold(_port, 1), TAG, "UART threshold");
    return (xTaskCreate(Task, "link", TASK_STACK_BYTES, this, TASK_PRIORITY, nullptr) == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

void UartTarget::Task(void *argument)
{
    static_cast<UartTarget *>(argument)->Run();
}

void UartTarget::Run()
{
    while (true)
    {
        uint8_t byte = 0;
        if ((uart_read_bytes(_port, &byte, 1, portMAX_DELAY) == 1) && _protocol.Receive(byte))
        {
            portENTER_CRITICAL(&_bus.lock);
            const std::span<const uint8_t> reply = _protocol.Answer();
            portEXIT_CRITICAL(&_bus.lock);
            uart_write_bytes(_port, reply.data(), reply.size());
        }
    }
}

Simulator::I2cTarget &Simulator::LinkTarget(SharedBus &bus, uart_port_t port, gpio_num_t tx, gpio_num_t rx)
{
    static UartTarget target(bus, port, tx, rx);
    return target;
}
