# Source

Application firmware for the weather station: an ESP-IDF 6.1.1 project for the M5Stack ToughC5 (ESP32-C5).

| Path | Contents |
|---|---|
| `CMakeLists.txt` | ESP-IDF project file (project `WeatherStation`) |
| `CMakePresets.json` | `Debug-ESP-IDF 6.1.1` preset, used by CLion and by `idf.py` |
| `partitions.csv` | Flash layout: two 6 MB OTA slots, core dump and LittleFS storage ([plan §5.1](../Documentation/Plan.md#51-flash-partitions)) |
| `sdkconfig.defaults` | Shared configuration (`sdkconfig` itself is generated and not committed) |
| `main/` | Application entry point (`app_main`) |
| `components/` | Project components, added as the plan's phases progress |
| `cmake/` | CMake helpers (warnings as errors for our own code) |
| `debug.cfg` | OpenOCD configuration for the built-in USB-JTAG |
| `build/` | Build output, shared by the scripts, CLion and VSCode (not committed) |

Build and flash from the repository root with `./build.sh` and `./flash.sh`. See
[DevelopmentEnvironment.md](../Documentation/DevelopmentEnvironment.md) for the tools and
[§5 of the plan](../Documentation/Plan.md#5-firmware-architecture) for the planned layout.
