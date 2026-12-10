//
//  Readers for the bench sensors.  See Sensors.h.
//
#include "Sensors.h"

#include "Board.h"
#include "ads111x.h"
#include "bmp280.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sht3x.h"
#include "tsl2591.h"

#include <algorithm>
#include <cinttypes>
#include <cstddef>

static const char *TAG = "Sensors";

static constexpr int I2C_PROBE_TIMEOUT_MS = 50;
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

namespace Sensors
{

    bool Answers(i2c_master_bus_handle_t bus, uint16_t address)
    {
        return i2c_master_probe(bus, address, I2C_PROBE_TIMEOUT_MS) == ESP_OK;
    }

    //
    //  Return the first of the candidate addresses that answers, or 0 if none does.
    //
    template<size_t N> static uint8_t FirstAnswering(i2c_master_bus_handle_t bus, const uint8_t (&candidates)[N])
    {
        for (uint8_t candidate: candidates)
        {
            if (Answers(bus, candidate))
            {
                return candidate;
            }
        }
        return 0;
    }

    //
    //  SHT31-D at 0x44 (ADR low) or 0x45 (ADR high).
    //
    esp_err_t ReadSht3x(i2c_master_bus_handle_t bus, Sht3xReading &reading)
    {
        static constexpr uint8_t SHT3X_ADDRESSES[] = {SHT3X_I2C_ADDR_GND, SHT3X_I2C_ADDR_VDD};
        reading.address = FirstAnswering(bus, SHT3X_ADDRESSES);
        if (reading.address == 0)
        {
            ESP_LOGW(TAG, "SHT3x: no answer at 0x44 or 0x45");
            return ESP_ERR_NOT_FOUND;
        }

        sht3x_t sensor = {};
        esp_err_t result = sht3x_init_desc(&sensor, reading.address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN);
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "sht3x_init_desc failed: %s", esp_err_to_name(result));
            return result;
        }
        //
        //  The driver asks for 1 MHz; the sensors sit on a long cable, so hold them at the bus
        //  speed (Plan.md risk R7).  The descriptor is only read on the first transfer.
        //
        sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

        result = sht3x_init(&sensor);
        if (result == ESP_OK)
        {
            //
            //  sht3x_init() sends Clear Status, and the SHT3x needs at least 1 ms before it
            //  accepts the next command; without the gap sht3x_measure() is NACKed once and
            //  retried by i2cdev.  Two ticks guarantees at least one full tick (10 ms at 100 Hz).
            //
            vTaskDelay(2);
            result = sht3x_measure(&sensor, &reading.temperature, &reading.humidity);
        }
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "SHT3x at 0x%02" PRIX8 ": %s", reading.address, esp_err_to_name(result));
        }
        sht3x_free_desc(&sensor);
        return result;
    }

    //
    //  BME280 at 0x77 (Adafruit default) or 0x76, in forced mode as the station will use it.  The
    //  driver (esp-idf-lib bmp280) also accepts chips without a humidity sensor, so check the
    //  chip ID.
    //
    esp_err_t ReadBme280(i2c_master_bus_handle_t bus, Bme280Reading &reading)
    {
        static constexpr uint8_t BME280_ADDRESSES[] = {BMP280_I2C_ADDRESS_1, BMP280_I2C_ADDRESS_0};
        reading.address = FirstAnswering(bus, BME280_ADDRESSES);
        if (reading.address == 0)
        {
            ESP_LOGW(TAG, "BME280: no answer at 0x76 or 0x77");
            return ESP_ERR_NOT_FOUND;
        }

        bmp280_t sensor = {};
        esp_err_t result = bmp280_init_desc(&sensor, reading.address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN);
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "bmp280_init_desc failed: %s", esp_err_to_name(result));
            return result;
        }
        sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

        bmp280_params_t params = {};
        bmp280_init_default_params(&params);
        params.mode = BMP280_MODE_FORCED;

        result = bmp280_init(&sensor, &params);
        if ((result == ESP_OK) && (sensor.id != BME280_CHIP_ID))
        {
            ESP_LOGE(TAG, "BME280 at 0x%02" PRIX8 ": chip ID 0x%02" PRIX8 ", expected 0x%02" PRIX8, reading.address, sensor.id, static_cast<uint8_t>(BME280_CHIP_ID));
            result = ESP_ERR_NOT_SUPPORTED;
        }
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
        float pressurePa = 0.0F;
        if (result == ESP_OK)
        {
            result = bmp280_read_float(&sensor, &reading.temperature, &pressurePa, &reading.humidity);
        }
        if (result == ESP_OK)
        {
            reading.pressure = pressurePa / 100.0F;
        }
        else
        {
            ESP_LOGE(TAG, "BME280 at 0x%02" PRIX8 ": %s", reading.address, esp_err_to_name(result));
        }
        bmp280_free_desc(&sensor);
        return result;
    }

    //
    //  TSL2591 at its fixed address 0x29.  tsl2591_init() powers it up and waits for the first
    //  integration cycle (100 ms by default), so the first reading is valid.  The sensor is
    //  powered down again afterwards.
    //
    esp_err_t ReadTsl2591(i2c_master_bus_handle_t bus, Tsl2591Reading &reading)
    {
        if (!Answers(bus, TSL2591_I2C_ADDR))
        {
            ESP_LOGW(TAG, "TSL2591: no answer at 0x29");
            return ESP_ERR_NOT_FOUND;
        }

        tsl2591_t sensor = {};
        esp_err_t result = tsl2591_init_desc(&sensor, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN);
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "tsl2591_init_desc failed: %s", esp_err_to_name(result));
            return result;
        }
        sensor.i2c_dev.cfg.master.clk_speed = Board::I2C_SPEED_HZ;

        result = tsl2591_init(&sensor);
        if (result == ESP_OK)
        {
            result = tsl2591_get_channel_data(&sensor, &reading.full, &reading.infrared);
        }
        if (result == ESP_OK)
        {
            result = tsl2591_calculate_lux(&sensor, reading.full, reading.infrared, &reading.lux);
        }
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "TSL2591 at 0x%02" PRIX8 ": %s", static_cast<uint8_t>(TSL2591_I2C_ADDR), esp_err_to_name(result));
        }
        tsl2591_set_power_status(&sensor, TSL2591_POWER_OFF);
        tsl2591_free_desc(&sensor);
        return result;
    }

    //
    //  ADS1115: one single-shot conversion of each input against GND at +-4.096 V, and the
    //  ML8511 UV estimate from A1.
    //
    esp_err_t ReadAds1115(i2c_master_bus_handle_t bus, Ads1115Reading &reading)
    {
        static constexpr uint8_t ADS1115_ADDRESSES[] = {ADS111X_ADDR_GND, ADS111X_ADDR_VCC, ADS111X_ADDR_SDA, ADS111X_ADDR_SCL};
        reading.address = FirstAnswering(bus, ADS1115_ADDRESSES);
        if (reading.address == 0)
        {
            ESP_LOGW(TAG, "ADS1115: no answer at 0x48 to 0x4B");
            return ESP_ERR_NOT_FOUND;
        }

        //
        //  ads111x_init_desc() keeps a speed set before the call (the other drivers overwrite
        //  it).
        //
        i2c_dev_t device = {};
        device.cfg.master.clk_speed = Board::I2C_SPEED_HZ;
        esp_err_t result = ads111x_init_desc(&device, reading.address, Board::I2C_PORT, Board::I2C_SDA_PIN, Board::I2C_SCL_PIN);
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "ads111x_init_desc failed: %s", esp_err_to_name(result));
            return result;
        }

        result = ads111x_set_mode(&device, ADS111X_MODE_SINGLE_SHOT);
        if (result == ESP_OK)
        {
            result = ads111x_set_data_rate(&device, ADS111X_DATA_RATE_128);
        }
        if (result == ESP_OK)
        {
            result = ads111x_set_gain(&device, ADS111X_GAIN_4V096);
        }

        static constexpr ads111x_mux_t INPUTS[ADS1115_INPUTS] = {ADS111X_MUX_0_GND, ADS111X_MUX_1_GND, ADS111X_MUX_2_GND, ADS111X_MUX_3_GND};
        uint32_t channel = 0;
        while ((result == ESP_OK) && (channel < ADS1115_INPUTS))
        {
            result = ads111x_set_input_mux(&device, INPUTS[channel]);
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
                result = ads111x_get_value(&device, &reading.raw[channel]);
            }
            if (result == ESP_OK)
            {
                reading.volts[channel] = static_cast<float>(reading.raw[channel]) * ADS1115_FULL_SCALE_V / ADS1115_COUNTS;
                channel++;
            }
        }
        if (result == ESP_OK)
        {
            const float uv = (reading.volts[ADS1115_ML8511_INPUT] - ML8511_ZERO_V) * ML8511_FULL_MW_PER_CM2 / (ML8511_FULL_V - ML8511_ZERO_V);
            reading.uv = std::max(uv, 0.0F);
        }
        else
        {
            ESP_LOGE(TAG, "ADS1115 at 0x%02" PRIX8 ", A%" PRIu32 ": %s", reading.address, channel, esp_err_to_name(result));
        }
        ads111x_free_desc(&device);
        return result;
    }

} // namespace Sensors
