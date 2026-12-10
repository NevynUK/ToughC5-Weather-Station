//
//  Weather station firmware entry point.
//
//  Phase 0 (bring-up) self-test, see Documentation/Plan.md Phase 0:
//    - step 2: scan the ToughC5's shared I2C bus and check the four internal devices answer;
//    - spike R1: the M5PM1 and M5IOE1 drivers and an esp-idf-lib sensor driver (sht3x)
//      all work on the one i2c_master bus that i2cdev owns.
//
//  Results are logged as PASS/FAIL lines so that a test script can check them.
//
#include "Board.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sht3x.h"

#include <cinttypes>
#include <cstddef>
#include <cstdint>

static const char *TAG = "WeatherStation";

static constexpr int I2C_PROBE_TIMEOUT_MS = 50;
static constexpr uint32_t SENSOR_OFF_TIMEOUT_MS = 2000;
static constexpr uint32_t SENSOR_OFF_POLL_MS = 10;

struct KnownDevice
{
    uint16_t address;
    const char *name;
};

static constexpr KnownDevice INTERNAL_DEVICES[] = {
    {.address = Board::TOUCH_ADDRESS, .name = "CHSC6540 touch controller"},
    {.address = Board::RTC_ADDRESS, .name = "RX8130CE RTC"},
    {.address = Board::IO_EXPANDER_ADDRESS, .name = "M5IOE1 I/O expander"},
    {.address = Board::POWER_MANAGER_ADDRESS, .name = "M5PM1 power management"},
};

static const char *DeviceName(uint16_t address)
{
    for (const KnownDevice &device : INTERNAL_DEVICES)
    {
        if (device.address == address)
        {
            return device.name;
        }
    }
    return "unknown (external?)";
}

//
//  Probe every 7-bit address and report what answers.  Returns true when all the internal
//  devices respond.
//
static bool ScanBus(i2c_master_bus_handle_t bus)
{
    bool found[0x80] = {};
    uint32_t count = 0;
    for (uint16_t address = 0x08; address < 0x78; address++)
    {
        esp_err_t result = i2c_master_probe(bus, address, I2C_PROBE_TIMEOUT_MS);
        if (result == ESP_OK)
        {
            found[address] = true;
            count++;
            ESP_LOGI(TAG, "  0x%02" PRIX16 "  %s", address, DeviceName(address));
        }
        else if (result != ESP_ERR_NOT_FOUND)
        {
            ESP_LOGW(TAG, "  0x%02" PRIX16 "  probe error: %s", address, esp_err_to_name(result));
        }
    }
    ESP_LOGI(TAG, "I2C scan: %" PRIu32 " device(s) found", count);

    bool allFound = true;
    for (const KnownDevice &device : INTERNAL_DEVICES)
    {
        if (!found[device.address])
        {
            ESP_LOGE(TAG, "Internal device missing: 0x%02" PRIX16 " %s", device.address, device.name);
            allFound = false;
        }
    }
    return allFound;
}

//
//  Read something from each M5 chip through its own driver, to show it works on the shared
//  bus handle.
//
static bool ReadBoardChips(Board::ToughC5 &board)
{
    bool ok = true;

    uint8_t pmId = 0;
    uint16_t vbatMv = 0;
    uint16_t vinMv = 0;
    if ((board.PowerManager().getDeviceId(&pmId) == M5PM1_OK) &&
        (board.PowerManager().readVbat(&vbatMv) == M5PM1_OK) &&
        (board.PowerManager().readVin(&vinMv) == M5PM1_OK))
    {
        ESP_LOGI(TAG, "M5PM1: ID 0x%02" PRIX8 ", Vbat %" PRIu16 " mV, Vin %" PRIu16 " mV", pmId, vbatMv, vinMv);
    }
    else
    {
        ESP_LOGE(TAG, "M5PM1 register read failed");
        ok = false;
    }

    uint8_t ioVersion = 0;
    if (board.IoExpander().getVersion(&ioVersion) == M5IOE1_OK)
    {
        ESP_LOGI(TAG, "M5IOE1: firmware version 0x%02" PRIX8, ioVersion);
    }
    else
    {
        ESP_LOGE(TAG, "M5IOE1 register read failed");
        ok = false;
    }
    return ok;
}

//
//  Start an esp-idf-lib sensor driver on the same port: an SHT31-D on the M5-Bus header
//  (3V3 supply, G2/G3), at 0x44 (ADR low) or 0x45 (ADR high).  It shows that i2cdev reuses
//  the existing bus and that the M5 drivers still work afterwards.  Returns true if a
//  sensor answered and gave a reading.
//
static bool ProbeSht3x(i2c_master_bus_handle_t bus)
{
    uint8_t address = 0;
    static constexpr uint8_t SHT3X_ADDRESSES[] = {SHT3X_I2C_ADDR_GND, SHT3X_I2C_ADDR_VDD};
    for (uint8_t candidate : SHT3X_ADDRESSES)
    {
        if (i2c_master_probe(bus, candidate, I2C_PROBE_TIMEOUT_MS) == ESP_OK)
        {
            address = candidate;
            break;
        }
    }
    if (address == 0)
    {
        ESP_LOGW(TAG, "SHT3x: no answer at 0x44 or 0x45");
        return false;
    }

    sht3x_t sensor = {};
    if (sht3x_init_desc(&sensor, address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN) != ESP_OK)
    {
        ESP_LOGE(TAG, "sht3x_init_desc failed");
        return false;
    }
    //
    //  The driver asks for 1 MHz; the sensors sit on a long cable, so hold them at the bus
    //  speed (Plan.md risk R7).  The descriptor is only read on the first transfer.
    //
    sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

    float temperature = 0.0F;
    float humidity = 0.0F;
    esp_err_t result = sht3x_init(&sensor);
    if (result == ESP_OK)
    {
        //
        //  sht3x_init() sends Clear Status, and the SHT3x needs at least 1 ms before it
        //  accepts the next command; without the gap sht3x_measure() is NACKed once and
        //  retried by i2cdev.  Two ticks guarantees at least one full tick (10 ms at 100 Hz).
        //
        vTaskDelay(2);
        result = sht3x_measure(&sensor, &temperature, &humidity);
    }
    if (result == ESP_OK)
    {
        ESP_LOGI(TAG, "SHT3x at 0x%02" PRIX8 ": %.2f C, %.1f %%RH", address, temperature, humidity);
    }
    else
    {
        ESP_LOGE(TAG, "SHT3x at 0x%02" PRIX8 ": %s", address, esp_err_to_name(result));
    }
    sht3x_free_desc(&sensor);
    return result == ESP_OK;
}

//
//  Is anything answering at the SHT3x addresses?
//
static bool Sht3xAnswers(i2c_master_bus_handle_t bus)
{
    return (i2c_master_probe(bus, SHT3X_I2C_ADDR_GND, I2C_PROBE_TIMEOUT_MS) == ESP_OK) ||
           (i2c_master_probe(bus, SHT3X_I2C_ADDR_VDD, I2C_PROBE_TIMEOUT_MS) == ESP_OK);
}

extern "C" void app_main(void)
{
    esp_chip_info_t chipInfo;
    esp_chip_info(&chipInfo);
    const uint16_t revisionMajor = chipInfo.revision / 100;
    const uint16_t revisionMinor = chipInfo.revision % 100;
    ESP_LOGI(TAG, "Weather station starting: %s rev %" PRIu16 ".%" PRIu16 ", %" PRIu8 " core(s)",
             CONFIG_IDF_TARGET, revisionMajor, revisionMinor, chipInfo.cores);

    static Board::ToughC5 board;
    esp_err_t result = board.Initialise();
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "FAIL: board initialisation: %s", esp_err_to_name(result));
        return;
    }

    //
    //  The board starts with the external power off, so the sensor must be cut off from the
    //  bus until it is switched on.
    //
    //  If the power was on before the reset, Initialise() has only just switched it off and
    //  the rail takes a while to discharge, so wait for the sensor to go.
    //
    bool isolatedOk = false;
    uint32_t waitedMs = 0;
    for (; waitedMs <= SENSOR_OFF_TIMEOUT_MS; waitedMs += SENSOR_OFF_POLL_MS)
    {
        if (!Sht3xAnswers(board.I2cBus()))
        {
            isolatedOk = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(SENSOR_OFF_POLL_MS));
    }
    ESP_LOGI(TAG, "%s: SHT31-D cut off while external power is off (after %" PRIu32 " ms)",
             isolatedOk ? "PASS" : "FAIL", waitedMs);

    result = board.ExternalPowerOn();
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "FAIL: external power on: %s", esp_err_to_name(result));
        return;
    }

    bool scanOk = ScanBus(board.I2cBus());
    ESP_LOGI(TAG, "%s: all internal I2C devices respond", scanOk ? "PASS" : "FAIL");

    bool sensorOk = ProbeSht3x(board.I2cBus());
    ESP_LOGI(TAG, "%s: SHT31-D reads", sensorOk ? "PASS" : "FAIL");

    bool chipsOk = ReadBoardChips(board);
    ESP_LOGI(TAG, "%s: M5PM1, M5IOE1 and sht3x share one i2c_master bus", chipsOk ? "PASS" : "FAIL");

    result = board.ExternalPowerOff();
    ESP_LOGI(TAG, "%s: external power off", (result == ESP_OK) ? "PASS" : "FAIL");
}
