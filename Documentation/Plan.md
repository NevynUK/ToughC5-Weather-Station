# Open Source Weather Station: Implementation Plan

Status: stage 1 (sensor selection and plan), with decisions recorded. Last updated: 2026-12-07.

## 1. Goals and constraints

| Item | Requirement |
|---|---|
| Controller | M5Stack ToughC5 (ESP32-C5HR8: 240 MHz RISC-V core plus a 40 MHz LP RISC-V core, 16 MB flash, 8 MB PSRAM, dual-band Wi-Fi 6, BLE 5, 802.15.4) |
| Measurements | Temperature, humidity, air pressure, UV, ambient light, wind speed (pulse), wind direction (analog), rain (pulse) |
| Power | One 18650 Li-ion cell with solar charging. The firmware is built around deep sleep. |
| Reporting | MQTT over Wi-Fi for v1. LoRa is added later, behind the same transport interface. |
| Offline backup | Readings are logged to the microSD card whenever Wi-Fi (or later LoRa) is unavailable, then re-sent when the link returns. |
| Licence | MIT, for the whole project (firmware, documentation and hardware files). |

## 2. ToughC5 facts that shape the design

Sources: [M5Stack ToughC5 docs](https://docs.m5stack.com/en/core/ToughC5) and the [CNX Software write-up](https://www.cnx-software.com/2026/10/10/m5stack-toughc5-weatherproof-esp32-c5-iot-controller-offers-dual-band-wi-fi-6-ble-5-and-zigbee-thread/).

- **One shared I2C bus (G2 = SDA, G3 = SCL).** The internal touch controller (0x2E), the M5IOE1 I/O expander (0x4F), the M5PM1 power management IC (0x6E) and the RX8130CE RTC all sit on the bus that is also brought out to the external I2C port (Port A). External sensors share it with them.
- **Power.** The board takes a 3.7 V Li-ion cell on an MX1.25-2P connector, 5 V from USB, or 6–24 V through the RS485 port's power input. Charging is controlled by M5IOE1 (180 mA by default, 650 mA as an option). Measured draw is 10.41 µA when shut down and 320 mA at full load, both at 4.2 V.
- **Wake sources.** The RTC interrupt and the touch interrupt both go to the M5PM1, which can power the system back up. The board also has a CR2032 backup cell for the RTC, so **the DS3231 and DS3234 modules in the inventory are not needed.**
- **The LCD, backlight and microSD slot are powered through M5IOE1.** All three must be switched off before sleep.
- **Expansion.** The internal board has four HY2.0-4P ports (RS485, I2C, GPIO and UART), which leave the case through two M12 cable glands. RS485 uses G23 (RX) and G24 (TX). The M5-Bus pin map also lists G0, G1, G4, G5, G6, G27 and G28.
- **Enclosure.** UV-stabilised PC+ABS, splash-resistant, **no IP rating and not designed for immersion.** Mount it under cover or inside a secondary enclosure.

**Confirmed on the hardware (2026-12-07):**
- The USB-C port inside the case is the ESP32-C5's **built-in USB-Serial/JTAG** (Espressif USB ID 303a:1001). One cable gives flashing, the serial console and JTAG debugging; no external probe is needed.
- OpenOCD (`board/esp32c5-builtin.cfg`) connects and examines the core.
- esptool reports an **ESP32-C5HR8 revision v1.0** with **16 MB flash** and **8 MB embedded PSRAM** (reported as `AP_3v3`: an AP Memory 3.3 V part inside the ESP32-C5 package). The M5Stack docs say Quad and some retailers say Octal; confirm the mode when PSRAM is enabled in `sdkconfig.defaults`.
- The USB-Serial/JTAG disconnects whenever the chip is in deep sleep, so debugging and the console need sleep disabled.

**ESP32-C5 constraints (from the datasheet; check against the board in Phase 0):**
- Only the LP GPIOs (GPIO0–6) work while the main core is in deep sleep. The ADC is on GPIO1–6.
- G27 and G28 are therefore **not** usable for counting pulses during deep sleep.
- The wind and rain pulse inputs should use G0, G1, G4, G5 or G6, if those pins can be reached on the internal expansion board.

## 3. Sensor selection

### 3.1 Driver availability in the Espressif Component Registry

Every environmental sensor in `Sensors.ods`, plus the support parts that matter to this project, was checked against the [registry](https://components.espressif.com) on 2026-12-07.

| Inventory part | Qty | Measures | Registry component(s) | Notes |
|---|---|---|---|---|
| BME280 (Adafruit ×3, SparkFun ×2) | 5 | T, RH, P | `esp-idf-lib/bmp280` 1.0.9 (MIT; handles BMP280 and BME280), `espressif/bme280` 0.1.1, `k0i05/esp_bmp280` 1.2.7 | The esp-idf-lib driver is actively maintained (Nov 2026) |
| SHT31-D (Adafruit) | 1 | T, RH | `esp-idf-lib/sht3x` 1.0.9 (BSD-3), `espressif/sht3x` 0.3.0, `hpbare/sht3x` 2.0.0, `achimpieters/esp32-sht3x` | Most used: about 8k downloads |
| SI7021 (SparkFun) | 1 | T, RH | `esp-idf-lib/si7021` 1.0.9 | The same driver covers Si7013, Si7020, Si7021, HTU2xD and SHT2x |
| SI7020 (Tessel) | 1 | T, RH | `esp-idf-lib/si7021` | |
| HTU21D (Adafruit) | 1 | T, RH | `esp-idf-lib/si7021` | |
| HIH6130 (SparkFun) | 1 | T, RH | **None** | |
| MPL3115A2 (Adafruit, SparkFun) | 2 | T, P | **None** | |
| MPL115A2 (Adafruit) | 1 | T, P | **None** | Low accuracy anyway (±1 kPa) |
| TMP102 (SparkFun) | 1 | T | `whysaputro/tmp102` 1.0.0 | Small single-author component |
| TMP35/36/37, LM35 | 17 | T (analog) | Not applicable (ADC) | Analog, so ADC accuracy limits them |
| TSL2591 (Adafruit) | 1 | Light | `esp-idf-lib/tsl2591` 1.0.9 (MIT) | |
| TSL2561 (Adafruit, SparkFun) | 4 | Light | `esp-idf-lib/tsl2561` 1.0.8 | |
| SI1145 (Adafruit) | 1 | "UV index", IR, visible | **None** | |
| ML8511 (SparkFun) | 2 | UV (analog) | Not applicable (ADC) | Read through the ADS1115 |
| ADS1115 | 2 | 16-bit ADC | `esp-idf-lib/ads111x` 1.2.2, `espp/ads1x15`, `bammer187/ads1115` | |
| INA219 (Adafruit) | 1 | Current and power | `esp-idf-lib/ina219` 1.0.8, `zorxx/ina219` | Used as a bench tool for the power budget |
| DS3231 | 1 | RTC | `esp-idf-lib/ds3231` 1.1.9 | Not needed (RTC on board) |
| PCF8574 (Adafruit) | 3 | I/O expander | `esp-idf-lib/pcf8574` 1.0.11 | Spare, if GPIOs run short |
| RFM95 Feather (Adafruit) | 2 | LoRa radio | `jgromes/radiolib` 8.0.0, `dernasherbrezon/sx127x` 5.0.3 | SPI. Assumes the RFM95; check the module type |
| Grove LoRa-E5 (Seeed) | 2 | LoRaWAN modem | None needed: it is driven with UART AT commands | |
| ToughC5 PMIC and I/O expander | n/a | Board | `m5stack/m5pm1` 1.0.7, `m5stack/m5ioe1` 1.0.9, `m5stack/m5unified` 0.3.1 (lists M5ToughC5 as supported) | |

### 3.2 Recommended selection

| Measurement | Primary sensor | Driver | Why | Fallback |
|---|---|---|---|---|
| **Temperature** | **SHT31-D** | `esp-idf-lib/sht3x` | ±0.2–0.3 °C, which is the best in the inventory. Very low self-heating in single-shot mode. On-chip heater to recover from condensation. | BME280 temperature, or Si7021 |
| **Humidity** | **SHT31-D** | `esp-idf-lib/sht3x` | ±2 %RH with good long-term stability in high humidity (BME280: ±3 %RH). | Si7021, which also has a heater |
| **Air pressure** | **BME280** | `esp-idf-lib/bmp280` | ±1 hPa absolute and ±0.12 hPa relative. Use forced mode (about 0.1 µA in sleep). Five are in stock. Its T and RH readings serve as a cross-check. | MPL3115A2, but it would need a custom driver |
| **UV** | **ML8511** through **ADS1115** | `esp-idf-lib/ads111x` | A true UV-A/B photodiode (280–390 nm). The SI1145 has no UV photodiode: it *estimates* UV index from visible and IR light, and it has no registry driver. The ADS1115 also serves the wind vane. | SI1145 with a ported driver (not recommended) |
| **Ambient light** | **TSL2591** | `esp-idf-lib/tsl2591` | 600M:1 dynamic range and up to about 88 klux. The TSL2561 saturates at about 40 klux, far below direct sunlight (about 100 klux). | TSL2561 (fine at dawn and dusk, saturates at midday) |
| Wind speed | Anemometer (reed switch, pulses) | Own code (LP core counter) | | |
| Wind direction | Vane (resistor ladder, analog) | Through the ADS1115 | | |
| Rain | Tipping bucket (reed switch, pulses) | Own code (LP core counter) | | |
| Enclosure monitor (optional) | Second BME280 inside the enclosure, at the alternate address | `esp-idf-lib/bmp280` | Catches condensation or overheating in the box. Spare parts are available. | |

Notes:
- **TSL2591 in full sun.** Above about 88 klux it saturates. It needs a PTFE diffuser for cosine response anyway, and the diffuser attenuates the light. Calibrate the attenuation factor against a reference lux meter.
- **ML8511 accuracy.** Expect ±10–20 % on UV index after calibration, not instrument grade. A future upgrade path is the LTR390 (`k0i05/esp_ltr390uv`), which is not in the inventory.
- **Why esp-idf-lib.** One family of drivers (`esp-idf-lib/*`) covers every chosen I2C part. They all share `i2cdev` (2.3.0), which uses the modern `i2c_master` driver on ESP-IDF 5.3 or later and can hand its bus handle to other components. This matters because the bus is shared (see risk R1).

### 3.3 I2C address map (shared bus G2/G3)

| Addr | Device | Location |
|---|---|---|
| 0x29 | TSL2591 (fixed) | Sensor head |
| 0x2E | CHSC6540 touch | Internal |
| 0x32 | RX8130CE RTC | Internal |
| 0x40 | INA219 | Bench only |
| 0x44 | SHT31-D | Sensor head |
| 0x48 | ADS1115 (ADDR to GND) | Sensor head or junction box |
| 0x4F | M5IOE1 | Internal |
| 0x6E | M5PM1 | Internal |
| 0x76 | BME280 #2 (enclosure, optional) | Internal |
| 0x77 | BME280 (Adafruit default) | Sensor head |

There are no conflicts. Note that the SparkFun BME280 defaults to 0x77 and needs its jumper cut to move to 0x76.

**Cable length.** The sensor head sits in a radiation shield, typically 1–3 m from the controller. Run the bus at 100 kHz. If the edges are poor, add one of the two **LTC4311 active I2C terminators** from the inventory at the far end.

## 4. System architecture

```
                 ┌──────────── Radiation shield (louvred) ─────────────┐
                 │  SHT31-D   BME280                                   │
                 └───────────────┬─────────────────────────────────────┘
 Top-facing PTFE window:         │ I2C (4-wire cable, M12 gland)
  TSL2591, ML8511 ───────────────┤
                                 │
 Wind vane (analog) ──┐   ┌──────┴──────┐
 ML8511 OUT ──────────┼──►│  ADS1115    │── I2C
 3V3 reference ───────┘   └─────────────┘
                                 │
 Anemometer (reed) ──── LP GPIO ─┤        ┌─────────────────────────────┐
 Rain bucket (reed) ─── LP GPIO ─┼───────►│  M5Stack ToughC5 (ESP32-C5) │── Wi-Fi ──► MQTT broker
 Sensor power switch ◄─── GPIO ──┘        │  M5PM1 / M5IOE1 / RX8130CE  │── UART ──► Grove LoRa-E5 ──► LoRaWAN (later)
                                          │  microSD: offline backup    │
                                          └──────────────┬──────────────┘
                                         18650 Li-ion (MX1.25) ◄── solar charger
```

### 4.1 Pin allocation (proposed; to be confirmed in Phase 0)

| Function | Pin | Requirement |
|---|---|---|
| I2C SDA / SCL | G2 / G3 | Fixed by the board |
| Anemometer pulse | LP GPIO, for example G4 | Must be LP-capable (GPIO0–6) |
| Rain pulse | LP GPIO, for example G5 | Must be LP-capable; also a deep-sleep wake source |
| Sensor power enable (vane divider, ML8511 EN) | G6, or G27 or G28 | Any GPIO, held low in sleep |
| LoRa-E5 UART TX / RX | UART port on the HY2.0 board | Pins to be confirmed on the expansion board |
| Spare ADC | G1 | Battery or solar voltage, if the M5PM1 ADC is not enough |

### 4.2 Wind and rain counting during sleep (the key design problem)

Both counters must keep running while the main core sleeps. Waking the main core on every anemometer pulse (up to about 30 Hz in a gale) would empty the battery.

**Option A, recommended: the ESP32-C5 LP core.** The LP RISC-V core keeps running in deep sleep.
- It counts edges on two LP GPIOs, with interrupts and software debounce.
- An LP timer tick every 1 s (or 3 s) computes wind counts per window, tracking the **maximum, which gives the gust**, and the running total, which gives the average.
- The rain total accumulates in LP memory.
- The main core reads and clears these values at each wake.
- Starting point: ESP-IDF's `system/ulp/lp_core/gpio_intr_pulse_counter` example. Check that it supports the ESP32-C5.

**Option B, fallback: sampling.** If no LP GPIOs are reachable:
- Wake on each rain tip with a GPIO wake. Tips are rare, so this is cheap.
- Measure wind only in a 3–10 s window at each scheduled wake, using the PCNT peripheral.
- This sacrifices true interval averages and gusts.

**Signal conditioning (both options):**
- Use a 100 kΩ pull-up rather than 10 kΩ. A reed switch can rest closed, which costs 33 µA instead of 330 µA.
- Add a 100 nF RC filter (debounce).
- Add ESD/TVS protection on every line that leaves the enclosure.

Typical conversions (SparkFun/Argent weather meters; check against your own sensors):
- Wind: 1 Hz = 2.4 km/h.
- Rain: 1 tip = 0.2794 mm.
- Vane: 8 or 16 resistor positions read against a 10 kΩ divider. Power the divider only while reading; otherwise it draws up to about 330 µA continuously.

### 4.3 Duty cycle

```
deep sleep (LP core counting) ──► wake (LP timer or RTC) ──► power sensors ──► read I2C sensors and ADC
  ──► read and reset LP counters ──► append to buffer in RTC/LP RAM
  ──► every Nth wake: Wi-Fi connect ──► publish the batch over MQTT ──► NTP sync ──► Wi-Fi off
        └─ if the connection or publish fails: write the batch to microSD (see §4.4)
  ──► sensors off, display off ──► deep sleep
```

- **Sample and transmit intervals: to be determined (decision D4).** Both are configuration values, stored in NVS and changeable without reflashing. Phase 3 power measurements will inform the defaults.
- The radio dominates the energy budget, so sending batches rather than single readings is the main power lever.
- **Wind average:** WMO practice is a 10-min mean wind with 3-s gusts. The LP core makes this possible.
- **Display:** off by default. A touch wake (through the M5PM1) shows current readings for 30 s.
- **Time:** the RX8130CE RTC, disciplined by NTP after each Wi-Fi session.

### 4.4 Offline backup to microSD

When Wi-Fi (or, later, LoRa) is unavailable, readings are kept on the ToughC5's microSD card so nothing is lost.

- **When it writes.** Readings are always buffered in RTC/LP RAM first. If a publish fails, or the RAM buffer is close to full, the buffer is appended to the card in one write. An option (off by default) logs every reading to the card as a permanent archive.
- **Format.** One CSV file per day (`/wx/YYYY-MM-DD.csv`), with a header row. CSV can be opened directly on a PC if the card is pulled from a station that has been offline for a long time.
- **Back-fill.** A small index file records the position of the last reading confirmed as sent. When the link returns, unsent readings are re-published oldest first with their original timestamps, on a separate MQTT topic (for example `…/backfill`). A reading only counts as sent after the broker acknowledges it (MQTT QoS 1). Back-fill is limited per wake so that a long outage does not drain the battery in one session.
- **Power.** The card is powered through M5IOE1 (`PYG6`, `PYB_TF_EN`) and switched on only while writing. Card insertion is detected on `PYG14` (`PYB_TF_DET`), and a missing card is reported in the status data.
- **Shared SPI bus.** The card shares SPI pins G7, G8 and G9 with the LCD; its chip select is G10. The display is normally off, so there is little contention, but both drivers must use one SPI bus handle.
- **Robustness.** Writes are append-only and followed by a sync, so a brown-out loses at most the last batch. The card's free space is reported, and the oldest files that have already been sent are deleted when space runs low.
- **Without a card.** If no card is present, readings fall back to a smaller ring buffer in flash.

### 4.5 Power budget (estimate, to be replaced by measurements)

| State | Current | Time per day | mAh per day |
|---|---|---|---|
| Deep sleep with the LP core counting (board total, unmeasured) | 50–150 µA (estimate) | ~24 h | 1.2–3.6 |
| Sensor wake, every 1 min (~0.3 s at ~30 mA) | | 1440 × 0.3 s | ~3.6 |
| Wi-Fi publish, every 10 min (~3 s at ~130 mA) | | 144 × 3 s | ~15.6 |
| **Total** | | | **about 20–25 mAh per day** |

The 1-minute and 10-minute intervals above are only illustrative, because the real intervals are still to be decided (D4).

On those estimates a 3000 mAh 18650 cell lasts about 4 months without sun, and a 1–2 W solar panel keeps it topped up indefinitely. Use the **INA219** from the inventory to measure the real figures in Phase 3.

**Cold-weather caution.** Li-ion must not charge below 0 °C. Find out whether the ToughC5 charger has an NTC input or temperature cut-off. If it has none, choose a solar charger with a battery-temperature cut-off, and put the 18650 where it is sheltered from the worst cold.

## 5. Firmware architecture

- **Framework:** ESP-IDF 6.1.1, in C++ (matching the Meadow-ESP32 conventions, `.clang-format` and `.clang-tidy`), built with CMake and the component manager. Editor, build and debug set-up: [DevelopmentEnvironment.md](DevelopmentEnvironment.md).
- **Arduino and M5Unified:** not used in the production firmware. They could be used for quick bench tests.

The ESP-IDF project lives in the `Source/` directory at the repository root.

```
Source/
├── main/                       app_main: state machine for wake → sample → (publish) → sleep
├── components/
│   ├── board_toughc5/          I2C bus creation, M5PM1/M5IOE1 setup, LCD/SD power off, pin map, battery reading
│   ├── sensors/                common sensor_t interface + adapters for sht3x, bmp280, tsl2591, ads111x (vane, ML8511)
│   ├── lp_counter/             LP-core program (wind and rain counting, gust) + HP-side API
│   ├── wx_calc/                unit conversion, vane lookup, UV index, dew point, MSL pressure, 10-min mean and gust
│   ├── store/                  RTC/LP RAM buffer; microSD offline backup and back-fill index (§4.4); flash fallback; NVS config
│   ├── transport/              transport_if; wifi_mqtt (Wi-Fi plus MQTT/TLS, v1); lorawan_e5 (AT over UART, Phase 7)
│   ├── provisioning/           first-boot setup: SoftAP or BLE provisioning, plus a touch UI for settings
│   └── ota/                    OTA updates over Wi-Fi, with rollback
└── idf_component.yml           esp-idf-lib/{sht3x,bmp280,tsl2591,ads111x,i2cdev}, m5stack/{m5pm1,m5ioe1}
```

**Data model.** Each record has a timestamp plus:
`temp_c, rh_pct, pressure_hpa (station and MSL), dew_point_c, lux, uv_index, wind_avg_kmh, wind_gust_kmh, wind_dir_deg, rain_mm (interval), battery_v, charge_state, rssi`

**Transports:**
- **Wi-Fi with MQTT (v1):** MQTT over TLS at QoS 1, with one JSON message per batch. Optionally add Home Assistant MQTT discovery messages, which make the station appear in Home Assistant with no manual setup.
- **LoRaWAN (later, Phase 7):** the LoRa-E5 in OTAA mode, sending a compact binary payload of about 20 bytes (or CayenneLPP) to The Things Network or ChirpStack. A payload decoder for the network server is published in the repo.
- Both transports implement the same `transport_if`, so the choice is a build-time or runtime setting.

## 6. Implementation phases

### Phase 0: bring-up and risk spikes (1–2 weeks)
1. ~~Set up ESP-IDF 6.1.1, the build and flash scripts, and CLion and VSCode; prove USB-JTAG and USB-serial access to the board.~~ Done 2026-12-07. Next: an I2C-scan project.
2. Confirm all four internal I2C devices respond.
3. **Spike R1 (shared I2C bus).** The M5PM1 and M5IOE1 libraries use `espressif/i2c_bus`, and the sensors use `esp-idf-lib/i2cdev`. Prove that they share **one** `i2c_master` bus handle: either i2cdev creates the bus and hands the handle to i2c_bus, or the reverse. Also prove that nothing pulls in the legacy `driver/i2c.h`.
4. **Spike R2 (LP GPIO access).** Find out which of G0, G1 and G4–G6 can physically be reached on the internal expansion board, and the pinout of its GPIO and UART HY2.0 ports.
5. **Spike R3 (sleep current).** Turn off the LCD, backlight and SD through M5IOE1, enter deep sleep, and measure the current with the INA219. Compare this with the M5PM1 shutdown mode (10 µA) using an RTC alarm wake.
6. Add a README and CI (GitHub Actions: `./build.sh` for esp32c5). The git repository, MIT licence and build scripts are already in place.

**Exit criteria:** the sensors and PMIC share the bus, LP pins are identified, and baseline sleep current is known.

### Phase 1: sensors on the bench (1–2 weeks)
1. Add the SHT31-D, BME280 and TSL2591 drivers through `idf_component.yml`, behind the `sensors/` interface.
2. Add the ADS1115: channel A0 = vane, A1 = ML8511, A2 = 3V3 reference (ratiometric UV reading), A3 = spare.
3. Add the switched sensor power rail (vane divider and ML8511 EN).
4. Write `wx_calc` with unit tests on the host: vane lookup table, dew point, MSL reduction, UV index.
5. Add a serial console command that prints all readings.

### Phase 2: wind and rain (1–2 weeks)
1. Port the LP-core GPIO pulse counter. Add the windowed gust and the total.
2. Add debounce hardware, and validate it with a signal generator up to 50 Hz and by turning the anemometer by hand.
3. Calibrate the rain gauge by pouring a known volume.
4. Implement fallback Option B behind a Kconfig switch.

### Phase 3: power management (1 week)
1. Build the full duty-cycle state machine, with the RTC/LP-RAM buffer.
2. Measure energy per wake, per publish and per microSD write with the INA219, and recompute the budget table in §4.5.
3. Use the measurements to choose default sample and transmit intervals (D4).
4. Add battery monitoring (M5PM1), a low-battery policy (longer intervals, then logging to microSD only) and brown-out-safe behaviour.

### Phase 4: Wi-Fi, MQTT and microSD backup (2 weeks)
1. Build provisioning (SoftAP or BLE) and store the Wi-Fi credentials, broker address and intervals in NVS.
2. Add MQTT over TLS with batch publishing at QoS 1. Try 5 GHz against 2.4 GHz to see which connects faster.
3. Add the microSD backup (§4.4): daily CSV files, a sent-position index, card-present detection and space management.
4. Add back-fill: re-publish unsent readings from the card when the link returns. Test it by turning the broker or access point off for a day.
5. Add Home Assistant discovery and a sample InfluxDB/Grafana or Home Assistant dashboard.
6. Add OTA updates with rollback.

### Phase 5: field hardware (2–3 weeks, can overlap phases 3–4)
1. Build the sensor head: a louvred radiation shield (3D-printed ASA, or a commercial one) holding the SHT31-D and BME280.
2. Build the light and UV window: a top-facing PTFE diffuser over the TSL2591 and ML8511, with the ML8511 behind a UV-transparent window (glass blocks UV-B).
3. Add cable glands and M12 connectors, and put ESD/TVS on external lines.
4. Fit the 18650 cell and solar charger, and a mounting mast. Mount the ToughC5 under a cover.
5. Publish the hardware docs: wiring diagram, bill of materials (inventory parts first) and 3D-print files.

### Phase 6: validation and v1.0 release (ongoing)
1. Run for two weeks side by side with a reference (a nearby official station, or a calibrated handheld).
2. Calibrate the offsets: lux attenuation, UV scale and the vane's north offset.
3. Do a 30-day unattended battery and solar run, including at least one deliberate Wi-Fi outage to prove the microSD backup and back-fill.
4. Release v1.0 (Wi-Fi and MQTT) with build instructions, documentation, a changelog and the hardware files.

### Phase 7: LoRa (after v1.0)
1. Wire the Grove LoRa-E5 to the UART port. Write a small AT-command driver covering join, uplink, low-power mode and ADR.
2. Choose the region and network (TTN or ChirpStack). Write the payload codec, with a decoder in JS for TTN.
3. Measure range from the intended site, and energy per uplink against Wi-Fi.
4. Decide how LoRa is used: as a fallback when Wi-Fi fails, or as the only link at sites without Wi-Fi. In both cases the microSD backup still applies.

## 7. Risks

| ID | Risk | Mitigation |
|---|---|---|
| R1 | The PMIC/IO-expander libraries (`i2c_bus`) and the sensor drivers (`i2cdev`) each try to create the I2C bus, or one of them uses the legacy driver. | Phase 0 spike. i2cdev 2.3 supports sharing its `i2c_master` bus handle. As a last resort, write thin register-level drivers for M5PM1 and M5IOE1 on i2cdev. |
| R2 | LP-capable GPIOs (0–6) cannot be reached from outside the case. | Option B sampling, or route signals through an M5-Bus header inside the case. |
| R3 | Board deep-sleep current is much higher than the SoC alone, because of PMIC rails. | Measure in Phase 0. Consider the M5PM1 shutdown mode with RTC wake, plus an external low-power counter (for example a small MCU or counter IC) for wind and rain. |
| R4 | The ToughC5 case is only splash-resistant. | Mount it in a ventilated secondary IP65 box or under an eave. Desiccant and conformal coating are optional. |
| R5 | Li-ion charging below 0 °C. | Use a solar charger with a battery-temperature cut-off, and shelter the 18650. |
| R8 | The microSD card fails or fills up, or is written during a brown-out. | Append-only writes with sync, free-space reporting, deletion of files already sent, and a flash ring buffer if there is no card. Use an industrial-grade card for long deployments. |
| R6 | The light and UV sensors saturate or drift under real sunlight. | Use a diffuser plus calibration. Upgrade to an LTR390 later. |
| R7 | I2C over a long cable. | 100 kHz, twisted pairs, the LTC4311 terminator, and a short cable to the shield. |

## 8. Decisions

| ID | Decision | Outcome | Status |
|---|---|---|---|
| D1 | LoRa | **Wi-Fi first, LoRa later** (Phase 7, after v1.0). Keep `transport_if` open for it. Use the **Grove LoRa-E5** (LoRaWAN stack on board, UART only) rather than the RFM95 Feather, which would need SPI pins plus a LoRaWAN stack on the ESP32. | Decided |
| D2 | Where readings go | **MQTT.** Bridges to other systems (Home Assistant, InfluxDB, public weather networks) are built on the broker side. | Decided |
| D3 | Battery and power | **One 18650 Li-ion cell plus solar charging.** | Decided |
| D4 | Sample and transmit intervals | **To be determined.** Configurable in NVS. Defaults will be chosen from the Phase 3 power measurements. | Open |
| D5 | Licence | **MIT**, for the whole project. | Decided |
| D6 | Offline backup | **microSD card** holds readings whenever Wi-Fi (or later LoRa) is unavailable, and they are back-filled when the link returns (§4.4). | Decided |

## 9. Bill of materials from inventory

| Part | Use | Qty used / held |
|---|---|---|
| M5Stack ToughC5 | Controller | 1 |
| Adafruit SHT31-D | Temperature and humidity | 1 / 1 |
| BME280 (Adafruit) | Pressure, plus an optional enclosure monitor | 1–2 / 5 |
| Adafruit TSL2591 | Ambient light | 1 / 1 |
| SparkFun ML8511 | UV | 1 / 2 |
| ADS1115 | ADC for the wind vane and UV | 1 / 2 |
| Adafruit LTC4311 | I2C terminator, if the cable needs it | 0–1 / 2 |
| Adafruit INA219 | Power measurement (bench) | 1 / 1 |
| Seeed Grove LoRa-E5 | LoRaWAN, in Phase 7 (D1) | 0–1 / 2 |
| Anemometer, vane, rain gauge | Wind and rain | Held |

**Still to buy:** 18650 Li-ion cell (protected, with an MX1.25 lead or holder), solar panel and charger with battery-temperature cut-off, a microSD card (industrial grade for long deployments), radiation shield, PTFE diffuser and UV window, cable glands and M12 cable, TVS diodes, and the 100 kΩ resistors and 100 nF capacitors for debounce.
