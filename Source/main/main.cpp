//
//  Weather station firmware entry point.
//
//  Phase 0 (bring-up) self-test, see Documentation/Plan.md Phase 0:
//    - step 2: scan the ToughC5's shared I2C bus and check the four internal devices answer;
//    - spike R1: the M5PM1 and M5IOE1 drivers and the esp-idf-lib sensor drivers (sht3x,
//      bmp280, tsl2591, ads111x) all work on the one i2c_master bus that i2cdev owns.
//
//  Results are logged as PASS/FAIL lines so that a test script can check them.
//
#include "Board.h"
#include "ads111x.h"
#include "bmp280.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sht3x.h"
#include "tsl2591.h"

#include <cinttypes>
#include <cstddef>
#include <cstdint>

static const char *TAG = "WeatherStation";

static constexpr int I2C_PROBE_TIMEOUT_MS = 50;
static constexpr uint32_t SENSOR_OFF_TIMEOUT_MS = 2000;
static constexpr uint32_t SENSOR_OFF_POLL_MS = 10;
static constexpr uint32_t BME280_MEASURE_TIMEOUT_MS = 200;
static constexpr uint32_t ADS1115_CONVERSION_TIMEOUT_MS = 50;
static constexpr float ADS1115_FULL_SCALE_V = 4.096F;
static constexpr float ADS1115_COUNTS = 32768.0F;
//
//  ML8511 typical response (datasheet): about 1.0 V with no UV, rising linearly to about
//  2.8 V at 15 mW/cm2.  Uncalibrated, and not yet ratiometric to the 3V3 rail (Plan.md
//  Phase 1 step 2), so it is only a sanity check.
//
static constexpr float ML8511_ZERO_V = 1.0F;
static constexpr float ML8511_FULL_V = 2.8F;
static constexpr float ML8511_FULL_MW_PER_CM2 = 15.0F;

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

//
//  The external sensors, all powered from the switched external rail (Plan.md section 2).
//
static constexpr KnownDevice EXTERNAL_DEVICES[] = {
    {.address = TSL2591_I2C_ADDR, .name = "TSL2591 light sensor"},
    {.address = SHT3X_I2C_ADDR_GND, .name = "SHT31-D temperature and humidity"},
    {.address = SHT3X_I2C_ADDR_VDD, .name = "SHT31-D temperature and humidity (ADR high)"},
    {.address = ADS111X_ADDR_GND, .name = "ADS1115 ADC"},
    {.address = ADS111X_ADDR_VCC, .name = "ADS1115 ADC (ADDR to VCC)"},
    {.address = ADS111X_ADDR_SDA, .name = "ADS1115 ADC (ADDR to SDA)"},
    {.address = ADS111X_ADDR_SCL, .name = "ADS1115 ADC (ADDR to SCL)"},
    {.address = BMP280_I2C_ADDRESS_0, .name = "BME280/BMP280 (SDO low)"},
    {.address = BMP280_I2C_ADDRESS_1, .name = "BME280/BMP280 (SDO high)"},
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
    for (const KnownDevice &device : EXTERNAL_DEVICES)
    {
        if (device.address == address)
        {
            return device.name;
        }
    }
    return "unknown";
}

static bool Answers(i2c_master_bus_handle_t bus, uint16_t address)
{
    return i2c_master_probe(bus, address, I2C_PROBE_TIMEOUT_MS) == ESP_OK;
}

//
//  Return the first of the candidate addresses that answers, or 0 if none does.
//
template <size_t N>
static uint8_t FirstAnswering(i2c_master_bus_handle_t bus, const uint8_t (&candidates)[N])
{
    for (uint8_t candidate : candidates)
    {
        if (Answers(bus, candidate))
        {
            return candidate;
        }
    }
    return 0;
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
    static constexpr uint8_t SHT3X_ADDRESSES[] = {SHT3X_I2C_ADDR_GND, SHT3X_I2C_ADDR_VDD};
    const uint8_t address = FirstAnswering(bus, SHT3X_ADDRESSES);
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
//  BME280 or BMP280 at 0x77 (Adafruit default) or 0x76, in forced mode as the station will
//  use it.  The station only needs pressure from this chip (the SHT31-D gives humidity), so a
//  BMP280, which has no humidity sensor, will do; the chip ID says which one it is.
//
static bool ProbeBme280(i2c_master_bus_handle_t bus)
{
    static constexpr uint8_t BME280_ADDRESSES[] = {BMP280_I2C_ADDRESS_1, BMP280_I2C_ADDRESS_0};
    const uint8_t address = FirstAnswering(bus, BME280_ADDRESSES);
    if (address == 0)
    {
        ESP_LOGW(TAG, "BME280/BMP280: no answer at 0x76 or 0x77");
        return false;
    }

    bmp280_t sensor = {};
    if (bmp280_init_desc(&sensor, address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN) != ESP_OK)
    {
        ESP_LOGE(TAG, "bmp280_init_desc failed");
        return false;
    }
    sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

    bmp280_params_t params = {};
    bmp280_init_default_params(&params);
    params.mode = BMP280_MODE_FORCED;

    float temperature = 0.0F;
    float pressure = 0.0F;
    float humidity = 0.0F;
    esp_err_t result = bmp280_init(&sensor, &params);
    if (result == ESP_OK)
    {
        result = bmp280_force_measurement(&sensor);
    }
    if (result == ESP_OK)
    {
        bool busy = true;
        uint32_t waitedMs = 0;
        while ((result == ESP_OK) && busy && (waitedMs < BME280_MEASURE_TIMEOUT_MS))
        {
            vTaskDelay(1);
            waitedMs += portTICK_PERIOD_MS;
            result = bmp280_is_measuring(&sensor, &busy);
        }
        if ((result == ESP_OK) && busy)
        {
            result = ESP_ERR_TIMEOUT;
        }
    }
    if (result == ESP_OK)
    {
        result = bmp280_read_float(&sensor, &temperature, &pressure, &humidity);
    }
    const bool isBme280 = (sensor.id == BME280_CHIP_ID);
    const char *chip = isBme280 ? "BME280" : "BMP280";
    if ((result == ESP_OK) && isBme280)
    {
        ESP_LOGI(TAG, "%s at 0x%02" PRIX8 ": %.2f C, %.2f hPa, %.1f %%RH", chip, address, temperature,
                 pressure / 100.0F, humidity);
    }
    else if (result == ESP_OK)
    {
        ESP_LOGI(TAG, "%s at 0x%02" PRIX8 ": %.2f C, %.2f hPa (no humidity sensor)", chip, address, temperature,
                 pressure / 100.0F);
    }
    else
    {
        ESP_LOGE(TAG, "BMx280 at 0x%02" PRIX8 " (chip ID 0x%02" PRIX8 "): %s", address, sensor.id,
                 esp_err_to_name(result));
    }
    bmp280_free_desc(&sensor);
    return result == ESP_OK;
}

//
//  TSL2591 at its fixed address 0x29.  tsl2591_init() powers it up and waits for the first
//  integration cycle (100 ms by default), so the first reading is valid.
//
static bool ProbeTsl2591(i2c_master_bus_handle_t bus)
{
    if (!Answers(bus, TSL2591_I2C_ADDR))
    {
        ESP_LOGW(TAG, "TSL2591: no answer at 0x29");
        return false;
    }

    tsl2591_t sensor = {};
    if (tsl2591_init_desc(&sensor, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN) != ESP_OK)
    {
        ESP_LOGE(TAG, "tsl2591_init_desc failed");
        return false;
    }
    sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

    uint16_t channel0 = 0;
    uint16_t channel1 = 0;
    float lux = 0.0F;
    esp_err_t result = tsl2591_init(&sensor);
    if (result == ESP_OK)
    {
        result = tsl2591_get_channel_data(&sensor, &channel0, &channel1);
    }
    if (result == ESP_OK)
    {
        result = tsl2591_calculate_lux(&sensor, channel0, channel1, &lux);
    }
    if (result == ESP_OK)
    {
        ESP_LOGI(TAG, "TSL2591 at 0x%02" PRIX8 ": %.1f lux (full %" PRIu16 ", IR %" PRIu16 ")",
                 static_cast<uint8_t>(TSL2591_I2C_ADDR), lux, channel0, channel1);
    }
    else
    {
        ESP_LOGE(TAG, "TSL2591 at 0x%02" PRIX8 ": %s", static_cast<uint8_t>(TSL2591_I2C_ADDR),
                 esp_err_to_name(result));
    }
    tsl2591_set_power_status(&sensor, TSL2591_POWER_OFF);
    tsl2591_free_desc(&sensor);
    return result == ESP_OK;
}

//
//  ADS1115: one single-shot conversion of each input against GND at +-4.096 V.  A0 has the
//  ML8511 UV sensor; A1 to A3 are not wired yet.  Only the conversions are checked, not the
//  values.
//
static bool ProbeAds1115(i2c_master_bus_handle_t bus)
{
    static constexpr uint8_t ADS1115_ADDRESSES[] = {ADS111X_ADDR_GND, ADS111X_ADDR_VCC, ADS111X_ADDR_SDA,
                                                    ADS111X_ADDR_SCL};
    const uint8_t address = FirstAnswering(bus, ADS1115_ADDRESSES);
    if (address == 0)
    {
        ESP_LOGW(TAG, "ADS1115: no answer at 0x48 to 0x4B");
        return false;
    }

    i2c_dev_t device = {};
    device.cfg.master.clk_speed = Board::I2C_SPEED_HZ;
    if (ads111x_init_desc(&device, address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN) != ESP_OK)
    {
        ESP_LOGE(TAG, "ads111x_init_desc failed");
        return false;
    }

    esp_err_t result = ads111x_set_mode(&device, ADS111X_MODE_SINGLE_SHOT);
    if (result == ESP_OK)
    {
        result = ads111x_set_data_rate(&device, ADS111X_DATA_RATE_128);
    }
    if (result == ESP_OK)
    {
        result = ads111x_set_gain(&device, ADS111X_GAIN_4V096);
    }

    static constexpr ads111x_mux_t INPUTS[] = {ADS111X_MUX_0_GND, ADS111X_MUX_1_GND, ADS111X_MUX_2_GND,
                                               ADS111X_MUX_3_GND};
    uint32_t channel = 0;
    for (ads111x_mux_t input : INPUTS)
    {
        int16_t raw = 0;
        if (result == ESP_OK)
        {
            result = ads111x_set_input_mux(&device, input);
        }
        if (result == ESP_OK)
        {
            result = ads111x_start_conversion(&device);
        }
        if (result == ESP_OK)
        {
            result = ads111x_wait_conversion(&device, ADS1115_CONVERSION_TIMEOUT_MS);
        }
        if (result == ESP_OK)
        {
            result = ads111x_get_value(&device, &raw);
        }
        if (result != ESP_OK)
        {
            break;
        }
        const float volts = static_cast<float>(raw) * ADS1115_FULL_SCALE_V / ADS1115_COUNTS;
        if (input == ADS111X_MUX_0_GND)
        {
            float uv = (volts - ML8511_ZERO_V) * ML8511_FULL_MW_PER_CM2 / (ML8511_FULL_V - ML8511_ZERO_V);
            if (uv < 0.0F)
            {
                uv = 0.0F;
            }
            ESP_LOGI(TAG, "ADS1115 at 0x%02" PRIX8 ": A0 = %" PRId16 " (%.3f V), ML8511 UV about %.2f mW/cm2",
                     address, raw, volts, uv);
        }
        else
        {
            ESP_LOGI(TAG, "ADS1115 at 0x%02" PRIX8 ": A%" PRIu32 " = %" PRId16 " (%.3f V, not wired)", address,
                     channel, raw, volts);
        }
        channel++;
    }
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "ADS1115 at 0x%02" PRIX8 ", A%" PRIu32 ": %s", address, channel, esp_err_to_name(result));
    }
    ads111x_free_desc(&device);
    return result == ESP_OK;
}

//
//  Is any external sensor answering?
//
static bool AnyExternalAnswers(i2c_master_bus_handle_t bus)
{
    for (const KnownDevice &device : EXTERNAL_DEVICES)
    {
        if (Answers(bus, device.address))
        {
            return true;
        }
    }
    return false;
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
    //  The board starts with the external power off, so the sensors must be cut off from the
    //  bus until it is switched on.
    //
    //  If the power was on before the reset, Initialise() has only just switched it off and
    //  the rail takes a while to discharge, so wait for the sensors to go.
    //
    bool isolatedOk = false;
    uint32_t waitedMs = 0;
    for (; waitedMs <= SENSOR_OFF_TIMEOUT_MS; waitedMs += SENSOR_OFF_POLL_MS)
    {
        if (!AnyExternalAnswers(board.I2cBus()))
        {
            isolatedOk = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(SENSOR_OFF_POLL_MS));
    }
    ESP_LOGI(TAG, "%s: external sensors cut off while external power is off (after %" PRIu32 " ms)",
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

    sensorOk = ProbeBme280(board.I2cBus());
    ESP_LOGI(TAG, "%s: BME280/BMP280 reads", sensorOk ? "PASS" : "FAIL");

    sensorOk = ProbeTsl2591(board.I2cBus());
    ESP_LOGI(TAG, "%s: TSL2591 reads", sensorOk ? "PASS" : "FAIL");

    sensorOk = ProbeAds1115(board.I2cBus());
    ESP_LOGI(TAG, "%s: ADS1115 converts", sensorOk ? "PASS" : "FAIL");

    bool chipsOk = ReadBoardChips(board);
    ESP_LOGI(TAG, "%s: M5PM1, M5IOE1 and the sensor drivers share one i2c_master bus", chipsOk ? "PASS" : "FAIL");

    result = board.ExternalPowerOff();
    ESP_LOGI(TAG, "%s: external power off", (result == ESP_OK) ? "PASS" : "FAIL");
}
