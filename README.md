# ToughC5 Weather Station

[![Build](https://github.com/NevynUK/ToughC5-Weather-Station/actions/workflows/build.yml/badge.svg)](https://github.com/NevynUK/ToughC5-Weather-Station/actions/workflows/build.yml)
[![Checks](https://github.com/NevynUK/ToughC5-Weather-Station/actions/workflows/checks.yml/badge.svg)](https://github.com/NevynUK/ToughC5-Weather-Station/actions/workflows/checks.yml)
[![MemBrowse](https://membrowse.com/badge.svg)](https://membrowse.com/public/NevynUK/ToughC5-Weather-Station)

An open-source, solar-powered weather station built on the
[M5Stack ToughC5](https://docs.m5stack.com/en/core/ToughC5) (ESP32-C5). It runs on a battery, spends most of its
time in deep sleep, and wakes at intervals to read its sensors and publish the readings to an MQTT broker over Wi-Fi.
If the network is not available, readings are stored in the internal flash and sent once the link returns.

> **Status:** early development. Phase 0 of the plan (bring-up) is under way: the board and all the bench sensors work
> on the shared I2C bus, and every pull request is built by CI.

## Measurements

| Measurement | Sensor | Driver |
|---|---|---|
| Temperature and humidity | Sensirion SHT31-D | [`esp-idf-lib/sht3x`](https://components.espressif.com/components/esp-idf-lib/sht3x) |
| Air pressure | Bosch BME280 | [`esp-idf-lib/bmp280`](https://components.espressif.com/components/esp-idf-lib/bmp280) |
| UV | ML8511, read by an ADS1115 ADC | [`esp-idf-lib/ads111x`](https://components.espressif.com/components/esp-idf-lib/ads111x) |
| Ambient light | AMS TSL2591 | [`esp-idf-lib/tsl2591`](https://components.espressif.com/components/esp-idf-lib/tsl2591) |
| Wind speed | Reed-switch anemometer (pulses) | Counted by the ESP32-C5's low-power core during deep sleep |
| Wind direction | Resistor-ladder vane (analog) | Read by the ADS1115 |
| Rainfall | Tipping-bucket gauge (pulses) | Counted by the low-power core during deep sleep |

[Section 3 of the plan](Documentation/Plan.md#3-sensor-selection) explains why each sensor was chosen.

## Key features

- **Low power:** one 18650 Li-ion cell with solar charging. The firmware is designed around deep sleep.
- **Wind and rain are counted continuously:** the ESP32-C5's low-power RISC-V core counts pulses while the main core
  sleeps, so no pulses are missed between readings.
- **MQTT reporting** over Wi-Fi.
- **Touch display** built with [LVGL](https://lvgl.io): readings, status and settings, shown on demand after a touch.
- **Offline backup:** readings are logged to the internal flash (LittleFS) when the network is unavailable and back-filled when it returns.
- **LoRa (planned):** added after v1.0, using the same transport interface as Wi-Fi.

## Repository layout

| Path | Contents |
|---|---|
| [`Documentation/Plan.md`](Documentation/Plan.md) | Implementation plan: hardware, sensors, architecture, power budget, phases, risks and decisions |
| [`Documentation/DevelopmentEnvironment.md`](Documentation/DevelopmentEnvironment.md) | Tool set-up, building, flashing, debugging, and flash backup and restore |
| [`Source/`](Source/README.md) | ESP-IDF 6.1.1 firmware project (C++) |
| `build.sh`, `flash.sh` | Build and flash scripts (serial or JTAG) |
| `run-checks.sh`, `clang-tidy.sh` | Code checks: cppcheck and clang-format, and clang-tidy |
| `tools/` | Wrappers for OpenOCD, GDB and clangd, used by the scripts and the IDEs, and the clang-tidy helpers |
| `.github/workflows/` | CI: builds the firmware, runs the code checks and reports memory use to [MemBrowse](https://membrowse.com) on every pull request and push to `main` |
| `Backups/` | Scripts that back up and restore the board's flash; the images themselves are not committed |
| `.vscode/`, `.idea/` | VSCode and CLion project configuration |
| `Sensors.ods` | Inventory of the available sensors |

## Getting started

You need [ESP-IDF 6.1.1](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c5/get-started/) installed
and on your `PATH`. The ToughC5's USB-C port provides flashing, the serial console and JTAG debugging over a single
cable.

```bash
./build.sh                    # build the firmware
./build.sh --flash --monitor  # build, flash over USB serial, then open the serial monitor
./flash.sh --jtag             # flash over the built-in USB-JTAG
```

Before flashing for the first time, back up the factory firmware:

```bash
Backups/BackupFlash.sh
```

[DevelopmentEnvironment.md](Documentation/DevelopmentEnvironment.md) covers the remaining options, IDE set-up and
debugging.

## Licence

[MIT](LICENSE)
