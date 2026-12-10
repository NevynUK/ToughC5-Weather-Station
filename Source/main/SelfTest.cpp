//
//  Phase 0 (bring-up) self-test.  See SelfTest.h.
//
#include "SelfTest.h"

#include "Board.h"
#include "Sensors.h"
#include "ads111x.h"
#include "bmp280.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sht3x.h"
#include "tsl2591.h"

#include <algorithm>
#include <cinttypes>
#include <cstdint>

static const char *TAG = "SelfTest";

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
    {.address = BMP280_I2C_ADDRESS_0, .name = "BME280 (SDO low)"},
    {.address = BMP280_I2C_ADDRESS_1, .name = "BME280 (SDO high)"},
};

static const char *DeviceName(uint16_t address)
{
    for (const KnownDevice &device: INTERNAL_DEVICES)
    {
        if (device.address == address)
        {
            return device.name;
        }
    }
    for (const KnownDevice &device: EXTERNAL_DEVICES)
    {
        if (device.address == address)
        {
            return device.name;
        }
    }
    return "unknown";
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
    for (const KnownDevice &device: INTERNAL_DEVICES)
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
    if ((board.PowerManager().getDeviceId(&pmId) == M5PM1_OK) && (board.PowerManager().readVbat(&vbatMv) == M5PM1_OK) && (board.PowerManager().readVin(&vinMv) == M5PM1_OK))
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
//  SHT31-D on the M5-Bus header.  It shows that i2cdev reuses the existing bus and that the M5
//  drivers still work afterwards.
//
static bool CheckSht3x(i2c_master_bus_handle_t bus)
{
    Sensors::Sht3xReading reading;
    if (Sensors::ReadSht3x(bus, reading) != ESP_OK)
    {
        return false;
    }
    ESP_LOGI(TAG, "SHT3x at 0x%02" PRIX8 ": %.2f C, %.1f %%RH", reading.address, reading.temperature, reading.humidity);
    return true;
}

static bool CheckBme280(i2c_master_bus_handle_t bus)
{
    Sensors::Bme280Reading reading;
    if (Sensors::ReadBme280(bus, reading) != ESP_OK)
    {
        return false;
    }
    ESP_LOGI(TAG, "BME280 at 0x%02" PRIX8 ": %.2f C, %.2f hPa, %.1f %%RH", reading.address, reading.temperature, reading.pressure, reading.humidity);
    return true;
}

static bool CheckTsl2591(i2c_master_bus_handle_t bus)
{
    Sensors::Tsl2591Reading reading;
    if (Sensors::ReadTsl2591(bus, reading) != ESP_OK)
    {
        return false;
    }
    ESP_LOGI(TAG, "TSL2591 at 0x%02" PRIX8 ": %.1f lux (full %" PRIu16 ", IR %" PRIu16 ")", static_cast<uint8_t>(TSL2591_I2C_ADDR), reading.lux, reading.full, reading.infrared);
    return true;
}

//
//  Only the conversions are checked, not the values.
//
static bool CheckAds1115(i2c_master_bus_handle_t bus)
{
    Sensors::Ads1115Reading reading;
    if (Sensors::ReadAds1115(bus, reading) != ESP_OK)
    {
        return false;
    }
    for (uint32_t channel = 0; channel < Sensors::ADS1115_INPUTS; channel++)
    {
        if (channel == Sensors::ADS1115_ML8511_INPUT)
        {
            ESP_LOGI(TAG, "ADS1115 at 0x%02" PRIX8 ": A%" PRIu32 " = %" PRId16 " (%.3f V), ML8511 UV about %.2f mW/cm2", reading.address, channel, reading.raw[channel], reading.volts[channel], reading.uv);
        }
        else
        {
            ESP_LOGI(TAG, "ADS1115 at 0x%02" PRIX8 ": A%" PRIu32 " = %" PRId16 " (%.3f V, not wired)", reading.address, channel, reading.raw[channel], reading.volts[channel]);
        }
    }
    return true;
}

//
//  Is any external sensor answering?
//
static bool AnyExternalAnswers(i2c_master_bus_handle_t bus)
{
    return std::ranges::any_of(EXTERNAL_DEVICES, [bus](const KnownDevice &device) { return Sensors::Answers(bus, device.address); });
}

namespace SelfTest
{

    void Run()
    {
        static Board::ToughC5 board;
        esp_err_t result = board.Initialise();
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "FAIL: board initialisation: %s", esp_err_to_name(result));
            return;
        }

        //
        //  The board starts with the external power off, so the sensors must be cut off from
        //  the bus until it is switched on.
        //
        //  If the power was on before the reset, Initialise() has only just switched it off
        //  and the rail takes a while to discharge, so wait for the sensors to go.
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
        ESP_LOGI(TAG, "%s: external sensors cut off while external power is off (after %" PRIu32 " ms)", isolatedOk ? "PASS" : "FAIL", waitedMs);

        result = board.ExternalPowerOn();
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "FAIL: external power on: %s", esp_err_to_name(result));
            return;
        }

        bool scanOk = ScanBus(board.I2cBus());
        ESP_LOGI(TAG, "%s: all internal I2C devices respond", scanOk ? "PASS" : "FAIL");

        bool sensorOk = CheckSht3x(board.I2cBus());
        ESP_LOGI(TAG, "%s: SHT31-D reads", sensorOk ? "PASS" : "FAIL");

        sensorOk = CheckBme280(board.I2cBus());
        ESP_LOGI(TAG, "%s: BME280 reads", sensorOk ? "PASS" : "FAIL");

        sensorOk = CheckTsl2591(board.I2cBus());
        ESP_LOGI(TAG, "%s: TSL2591 reads", sensorOk ? "PASS" : "FAIL");

        sensorOk = CheckAds1115(board.I2cBus());
        ESP_LOGI(TAG, "%s: ADS1115 converts", sensorOk ? "PASS" : "FAIL");

        bool chipsOk = ReadBoardChips(board);
        ESP_LOGI(TAG, "%s: M5PM1, M5IOE1 and the sensor drivers share one i2c_master bus", chipsOk ? "PASS" : "FAIL");

        result = board.ExternalPowerOff();
        ESP_LOGI(TAG, "%s: external power off", (result == ESP_OK) ? "PASS" : "FAIL");
    }

} // namespace SelfTest
