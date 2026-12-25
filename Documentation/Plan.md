# Open Source Weather Station: Implementation Plan

Status: stage 1 (sensor selection and plan), with decisions recorded. Last updated: 2026-12-10.

## 1. Goals and constraints

| Item | Requirement |
|---|---|
| Controller | M5Stack ToughC5 (ESP32-C5HR8: 240 MHz RISC-V core plus a 40 MHz LP RISC-V core, 16 MB flash, 8 MB PSRAM, dual-band Wi-Fi 6, BLE 5, 802.15.4) |
| Measurements | Temperature, humidity, air pressure, UV, ambient light, wind speed (pulse), wind direction (analog), rain (pulse) |
| Power | One 18650 Li-ion cell with solar charging. The firmware is built around deep sleep. |
| Reporting | MQTT over Wi-Fi for v1. LoRa is added later, behind the same transport interface. |
| Offline backup | Readings are logged to the internal flash (LittleFS) whenever Wi-Fi (or later LoRa) is unavailable, then re-sent when the link returns. |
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
**External power and Port A (from the ToughC5 schematic, confirmed on the board 2026-12-09):**
- **One switched rail, `5V_INOUT`, feeds everything outside the case.** The M5PM1 `BOOST_EN` bit (`PWR_CFG` bit 3) switches it; the firmware uses `Board::ExternalPowerOn()` and `ExternalPowerOff()`. It supplies:
  - the 5V pin of the HY2.0 ports (Port A: GND, 5V, SDA, SCL);
  - the M5-Bus 3V3 pin (`M5BUS_3V3_L3B`, from a TPAP7343 3.3V regulator, U10);
  - Port A's own 3.3V regulator (`GROVE_3V3_L3B`, U1) and its **TXS0102 level shifter (U2)**. The M5-Bus also has TXS0102s on the same 3.3V rail for its buffered SDA/SCL (U12) and G27/G28 (U13).
- **Port A's SDA and SCL are 3.3V signals.** The TXS0102 translates 3.3V (`3V3_L2`, G2/G3) to 3.3V (`GROVE_3V3_L3B`). It isolates the internal bus; it does not shift to 5V. Port A therefore cannot pull G2/G3 to 5V.
- **With `BOOST_EN` off, Port A is cut off from the bus and the M5-Bus 3V3 pin is unpowered.** The SHT31-D stops answering until the power is switched on (tested).
- **The M5PM1 keeps `BOOST_EN` across resets** (it was seen both on, 0x1F, and off, 0x17, at boot). `Board::Initialise()` therefore switches it off, and the application switches it on when it needs the sensors. `ExternalPowerOn()` waits 50 ms for the rails and shifters to settle; Phase 3 may shorten this.
- **Timing, measured 2026-12-10:**
  - **Re-enable lockout.** The M5PM1 acknowledges a `PWR_CFG` write but ignores `BOOST_EN` = 1 for about 30–40 ms after `BOOST_EN` = 0. `SetExternalPower()` reads the register back and repeats the write every 10 ms (up to 50 times) until the bit matches; the log records the attempt count.
  - **Discharge.** After switching off, the sensor keeps answering for about 160 ms while the rail's capacitors discharge. Do not treat "off" as immediate, for example when power-cycling a sensor to recover it.
- **Sensor wiring:** power 3.3V sensors from the M5-Bus 3V3 pin and connect I2C through Port A (2026-12-09: an SHT31-D wired this way reads correctly at 0x44). A sensor may be powered from Port A's 5V pin only if its module regulates down and pulls SDA/SCL up to 3.3V: a bare SHT31 at 5V needs a logic high of 0.7 × VDD = 3.5V, more than Port A drives.

**ESP32-C5 constraints (from the datasheet; check against the board in Phase 0):**
- Only the LP GPIOs (GPIO0–6) work while the main core is in deep sleep. The ADC is on GPIO1–6.
- G27 and G28 are therefore **not** usable for counting pulses during deep sleep.
- The wind and rain pulse inputs should use G0, G1, G4, G5 or G6, if those pins can be reached on the internal expansion board.

## 3. Sensor selection

### 3.1 Driver availability in the Espressif Component Registry

Every environmental sensor in `Sensors.ods`, plus the support parts that matter to this project, was checked against the [registry](https://components.espressif.com) on 2026-12-07.

| Inventory part | Qty | Measures | Registry component(s) | Notes |
|---|---|---|---|---|
| BME280 (Adafruit ×3, SparkFun ×2) | 5 | T, RH, P | `esp-idf-lib/bmp280` 1.0.9 (MIT; handles the BME280 despite its name), `espressif/bme280` 0.1.1, `k0i05/esp_bmp280` 1.2.7 | The esp-idf-lib driver is actively maintained (Nov 2026) |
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
| INA219 (Adafruit) | 1 | Current and power | `esp-idf-lib/ina219` 1.0.8, `zorxx/ina219` | Not used: power is measured with a Joulescope |
| DS3231 | 1 | RTC | `esp-idf-lib/ds3231` 1.1.9 | Not needed (RTC on board) |
| PCF8574 (Adafruit) | 3 | I/O expander | `esp-idf-lib/pcf8574` 1.0.11 | Spare, if GPIOs run short |
| RFM95 Feather (Adafruit) | 2 | LoRa radio | `jgromes/radiolib` 8.0.0, `dernasherbrezon/sx127x` 5.0.3 | SPI. Assumes the RFM95; check the module type |
| Grove LoRa-E5 (Seeed) | 2 | LoRaWAN modem | None needed: it is driven with UART AT commands | |
| ToughC5 PMIC and I/O expander | n/a | Board | `m5stack/m5pm1` 1.0.7, `m5stack/m5ioe1` 1.0.9 | |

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
- **Why the ADS1115 and not the ESP32-C5's own ADC.**
  - *Pins.* The ESP32-C5's ADC is only on GPIO1–6, the LP GPIOs that the wind and rain counters need during deep sleep (§2), and which of them can be reached is not yet known (risk R2). The ADS1115 puts the analog inputs on the I2C bus instead.
  - *Accuracy.* The ESP32 ADC is nonlinear near the ends of its range, noisy, and off by tens of mV even after calibration. The ADS1115 is 16-bit with a programmable gain amplifier. This matters for the ML8511, whose output only spans about 1.0–2.8 V over its full range, with everyday UV near the bottom.
  - *Ratiometric reading.* The ML8511 and the 3V3 reference (A2) are measured by the same converter, one after the other.
  - *Cabling.* The ADS1115 sits in the sensor head or junction box, so only I2C runs down the cable, not small analog signals.
  - The vane alone would not need it: its 16 positions are far apart and the internal ADC could tell them apart. The internal ADC stays in use for coarse readings such as battery or solar voltage (spare ADC on G1, §4.1).
- **Why esp-idf-lib.** One family of drivers (`esp-idf-lib/*`) covers every chosen I2C part. They all share `i2cdev` (2.3.0), which uses the modern `i2c_master` driver on ESP-IDF 5.3 or later and can hand its bus handle to other components. This matters because the bus is shared (see risk R1).

### 3.3 I2C address map (shared bus G2/G3)

| Addr | Device | Location |
|---|---|---|
| 0x29 | TSL2591 (fixed) | Sensor head |
| 0x2E | CHSC6540 touch | Internal |
| 0x32 | RX8130CE RTC | Internal |
| 0x44 | SHT31-D | Sensor head |
| 0x48 | ADS1115 (ADDR to GND) | Sensor head or junction box |
| 0x4F | M5IOE1 | Internal |
| 0x6E | M5PM1 | Internal |
| 0x76 | BME280 #2 (enclosure, optional) | Internal |
| 0x77 | BME280 (Adafruit default) | Sensor head |

There are no conflicts. Note that the SparkFun BME280 defaults to 0x77 and needs its jumper cut to move to 0x76.

**Cable length.** The sensor head sits in a radiation shield, typically 1–3 m from the controller. Run the bus at 100 kHz. If the edges are poor, add one of the two **LTC4311 active I2C terminators** from the inventory at the far end. Port A's I2C passes through a TXS0102 (§2), whose auto-direction design is sensitive to bus capacitance and to strong external pull-ups. Check it with the full cable, sensor pull-ups and the LTC4311 together before Phase 5.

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
 Sensor power switch ◄ BOOST_EN ─┘        │  M5PM1 / M5IOE1 / RX8130CE  │── UART ──► Grove LoRa-E5 ──► LoRaWAN (later)
                                          │  flash: offline backup      │
                                          └──────────────┬──────────────┘
                                         18650 Li-ion (MX1.25) ◄── solar charger
```

### 4.1 Pin allocation (proposed; to be confirmed in Phase 0)

| Function | Pin | Requirement |
|---|---|---|
| I2C SDA / SCL | G2 / G3 | Fixed by the board |
| Anemometer pulse | LP GPIO, for example G4 | Must be LP-capable (GPIO0–6) |
| Rain pulse | LP GPIO, for example G5 | Must be LP-capable; also a deep-sleep wake source |
| Sensor power (sensor 3V3, vane divider, ML8511) | M5PM1 `BOOST_EN`, no GPIO | Sensors powered from the M5-Bus 3V3 pin are switched with the rest of `5V_INOUT` (§2). Tie ML8511 EN to its supply. G6, G27 or G28 stay free. |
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
        └─ if the connection or publish fails: write the batch to flash (see §4.4)
  ──► sensors off, display off ──► deep sleep
```

- **Sample and transmit intervals: to be determined (decision D4).** Both are configuration values, stored in NVS and changeable without reflashing. Phase 3 power measurements will inform the defaults.
- The radio dominates the energy budget, so sending batches rather than single readings is the main power lever.
- **Wind average:** WMO practice is a 10-min mean wind with 3-s gusts. The LP core makes this possible.
- **Display:** off by default. A touch wake (through the M5PM1) shows current readings for 30 s. The display, touch and LVGL are only started on a touch wake, never on a scheduled sensor wake, so they add nothing to the normal wake energy.
- **Time:** the RX8130CE RTC, disciplined by NTP after each Wi-Fi session.

### 4.4 Offline backup to internal flash (LittleFS)

When Wi-Fi (or, later, LoRa) is unavailable, readings are kept in the `storage` partition of the internal flash (LittleFS, about 7.9 MB; see §5.1) so nothing is lost. The microSD card is not used: there is no card to buy, fail, fill or work loose, and no SPI bus to share with the LCD. The card slot stays powered off through M5IOE1.

- **When it writes.** Readings are always buffered in RTC/LP RAM first. If a publish fails, or the RAM buffer is close to full, the buffer is appended to flash in one write. Batching keeps the number of flash writes, and the wear, low.
- **Format.** Fixed-size binary records (about 64 bytes, with a format version), one file per day (`/wx/YYYYMMDD.bin`). At one reading a minute this is about 90 KB a day, so the partition holds roughly 13 weeks. A console command and a test script export the files as CSV over USB.
- **Back-fill.** A small index file records the position of the last reading confirmed as sent. When the link returns, unsent readings are re-published oldest first with their original timestamps, on a separate MQTT topic (for example `…/backfill`). A reading only counts as sent after the broker acknowledges it (MQTT QoS 1). Back-fill is limited per wake so that a long outage does not drain the battery in one session.
- **Space.** Files whose readings have all been sent are deleted. If the partition fills during a very long outage, the oldest unsent file is deleted to make room, and a count of discarded readings is included in the status data.
- **Robustness.** LittleFS is copy-on-write, so a brown-out during a write loses at most the batch being written and never corrupts the file system. Its wear levelling spreads writes across the whole partition; with batched writes the flash endurance is not a concern.
- **Firmware updates.** OTA writes only the app slots, so stored readings survive an update. A serial flash of the full image (`./flash.sh`) does not erase `storage` either, but a full chip erase does.

### 4.5 Power budget (estimate, to be replaced by measurements)

| State | Current | Time per day | mAh per day |
|---|---|---|---|
| Deep sleep with the LP core counting (board total, unmeasured) | 50–150 µA (estimate) | ~24 h | 1.2–3.6 |
| Sensor wake, every 1 min (~0.3 s at ~30 mA) | | 1440 × 0.3 s | ~3.6 |
| Wi-Fi publish, every 10 min (~3 s at ~130 mA) | | 144 × 3 s | ~15.6 |
| **Total** | | | **about 20–25 mAh per day** |

The 1-minute and 10-minute intervals above are only illustrative, because the real intervals are still to be decided (D4).

On those estimates a 3000 mAh 18650 cell lasts about 4 months without sun, and a 1–2 W solar panel keeps it topped up indefinitely. Measure the real figures with the **Joulescope** in Phase 3.

**Cold-weather caution.** Li-ion must not charge below 0 °C. Find out whether the ToughC5 charger has an NTC input or temperature cut-off. If it has none, choose a solar charger with a battery-temperature cut-off, and put the 18650 where it is sheltered from the worst cold.

**Option under consideration: a 12 V sealed lead-acid battery.** The board's 6–24 V input on the RS485 port (§2) takes a 12 V battery (about 11.5–14.4 V) directly.
- *For:* lead-acid can be charged below 0 °C, at a temperature-compensated voltage, which standard 12 V solar charge controllers handle, so R5 goes away. A 12 V 7 Ah battery holds about 84 Wh against about 11 Wh for a 3000 mAh 18650, which leaves a wide margin while the sleep current is still milliamps (R3). 12 V panels and charge controllers are cheap and common.
- *Battery type:* a sealed AGM or gel deep-cycle battery, such as the 12 V 7 Ah ones in alarms and UPSs. Not a motorbike (starter) battery: it is made for short high-current bursts while kept almost full, and wears out quickly when deeply discharged. Not a flooded battery: it gives off hydrogen while charging and must not be closed in an enclosure.
- *Against:* lead-acid is damaged by being left part-discharged (sulphation), and a flat battery can freeze near 0 °C, against about −50 °C when fully charged, so the low-battery policy (Phase 3) must stop well before it is flat. About 2 kg against 50 g, which affects mounting.
- *To check before choosing:*
  - The standby current of the 6–24 V input's regulator. The 10.41 µA shutdown figure (§2) was measured on the battery connector at 4.2 V. Measure the sleep current on a 12 V input with the Joulescope.
  - Where the switched 5 V sensor rail comes from on the 12 V input. On the cell, `BOOST_EN` boosts to 5 V and causes the inrush glitch resets (Phase 0, R3); on the 12 V input it may come from a step-down regulator instead. Check the schematic.
  - What the M5PM1 reports as Vin and Vbat on the 12 V input. `PowerTest.cpp` takes Vin at or above `USB_POWER_MIN_MV` to mean USB power and waits for a host, and battery monitoring would need to read Vin with lead-acid voltage thresholds.

## 5. Firmware architecture

- **Framework:** ESP-IDF 6.1.1, in C++ (matching the Meadow-ESP32 conventions, `.clang-format` and `.clang-tidy`), built with CMake and the component manager. Editor, build and debug set-up: [DevelopmentEnvironment.md](DevelopmentEnvironment.md).
- **ESP-IDF only.** The Arduino framework and Arduino-based libraries (such as M5Unified) are not used, in the firmware or in bench tests.
- **Display and touch UI: LVGL** (`lvgl/lvgl` v9), connected to ESP-IDF through `espressif/esp_lvgl_port`. See §5.3.

The ESP-IDF project lives in the `Source/` directory at the repository root.

```
Source/
├── main/                       app_main: state machine for wake → sample → (publish) → sleep
├── components/
│   ├── board_toughc5/          I2C bus creation, M5PM1/M5IOE1 setup, LCD/SD power off, pin map, battery reading
│   ├── sensors/                common sensor_t interface + adapters for sht3x, bmp280, tsl2591, ads111x (vane, ML8511)
│   ├── lp_counter/             LP-core program (wind and rain counting, gust) + HP-side API
│   ├── wx_calc/                unit conversion, vane lookup, UV index, dew point, MSL pressure, 10-min mean and gust
│   ├── store/                  RTC/LP RAM buffer; LittleFS offline backup and back-fill index (§4.4, §5.1); NVS config
│   ├── transport/              transport_if; wifi_mqtt (Wi-Fi plus MQTT/TLS, v1); lorawan_e5 (AT over UART, Phase 7)
│   ├── provisioning/           first-boot setup: SoftAP or BLE provisioning; settings entered through the ui/ screens
│   ├── ui/                     LVGL screens: current readings, status (battery, Wi-Fi, backlog), settings (§5.3)
│   └── ota/                    OTA updates over Wi-Fi, with rollback
└── idf_component.yml           esp-idf-lib/{sht3x,bmp280,tsl2591,ads111x,i2cdev}, m5stack/{m5pm1,m5ioe1},
                                lvgl/lvgl, espressif/{esp_lvgl_port,esp_lcd_ili9341}
```

**Data model.** Each record has a timestamp plus:
`temp_c, rh_pct, pressure_hpa (station and MSL), dew_point_c, lux, uv_index, wind_avg_kmh, wind_gust_kmh, wind_dir_deg, rain_mm (interval), battery_v, charge_state, rssi`

**Transports:**
- **Wi-Fi with MQTT (v1):** MQTT over TLS at QoS 1, with one JSON message per batch. Optionally add Home Assistant MQTT discovery messages, which make the station appear in Home Assistant with no manual setup.
- **LoRaWAN (later, Phase 7):** the LoRa-E5 in OTAA mode, sending a compact binary payload of about 20 bytes (or CayenneLPP) to The Things Network or ChirpStack. A payload decoder for the network server is published in the repo.
- Both transports implement the same `transport_if`, so the choice is a build-time or runtime setting.

### 5.1 Flash partitions

The 16 MB flash is split into two OTA application slots, a core dump partition and a LittleFS data partition ([`Source/partitions.csv`](../Source/partitions.csv)):

| Name | Type / subtype | Offset | Size | Purpose |
|---|---|---|---|---|
| (bootloader, partition table) | | 0x0 | 36 KB | Bootloader at 0x2000, partition table at 0x8000 |
| `nvs` | data / nvs | 0x9000 | 20 KB | Wi-Fi credentials, broker settings, intervals, calibration |
| `otadata` | data / ota | 0xE000 | 8 KB | Which OTA slot boots |
| `ota_0` | app / ota_0 | 0x10000 | 4 MB | Application slot A (also the first image flashed) |
| `ota_1` | app / ota_1 | 0x410000 | 4 MB | Application slot B |
| `coredump` | data / coredump | 0x810000 | 64 KB | Core dump after a crash, read back over Wi-Fi or USB |
| `storage` | data / littlefs | 0x820000 | about 7.9 MB | Offline backup of readings (§4.4) |

- **No factory partition.** `ota_0` holds the first image. Rollback is enabled (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`): a new image must mark itself valid (`esp_ota_mark_app_valid_cancel_rollback()`) once it has booted and passed its self-checks, otherwise the bootloader returns to the previous image on the next reset.
- **Headroom.** The application is expected to be about 1.5–2.5 MB with Wi-Fi, MQTT/TLS, BLE provisioning and the touch UI, so 4 MB slots leave about 60 % headroom over the top of that estimate. The slots were cut from 6 MB to 4 MB (2026-12-15) to double the `storage` partition; **the slot size may change once the fully developed application has been measured**, and must be settled before the station is deployed, because OTA updates the application but not the partition table. An OTA download is the size of the image, not the slot.
- **Erasing the slot costs energy.** `esp_ota_begin()` with `OTA_SIZE_UNKNOWN` erases the whole 4 MB slot before writing. Pass the real image size, or use `OTA_WITH_SEQUENTIAL_WRITES`, so that only the space needed is erased.
- **LittleFS, not SPIFFS,** for `storage`: it survives power loss during a write and levels wear, both of which matter on a battery-powered logger. Component: `joltwallet/littlefs`. At about 64 bytes per packed record and one record a minute, 7.9 MB holds roughly 13 weeks of readings. A larger partition also spreads the wear over more blocks. Check with the Joulescope that mounting the larger partition on each wake does not cost noticeably more.
- **OTA is Wi-Fi only.** A 2 MB image cannot realistically be sent over LoRa, so a LoRa-only station needs a site visit or a temporary Wi-Fi link to be updated.

### 5.2 Test rig

Automated tests run on a bench rig controlled by a **Raspberry Pi**, with Python (`pytest`) driving every instrument. The tests themselves are described in Phase 0, step 7.

```
┌─────────────────────────────── Raspberry Pi (test host) ────────────────────────────────┐
│ pytest · esptool / OpenOCD · Joulescope driver · Mosquitto broker · Wi-Fi access point  │
└───────────┬──────────────────────────────┬──────────────────────────────┬───────────────┘
            │ USB                          │ USB (power switchable)       │ USB serial
            ▼                              ▼                              ▼
     ┌──────────────┐  battery   ┌───────────────────────┐  pulses  ┌──────────────────────┐
     │  Joulescope  │───────────►│ M5Stack ToughC5       │◄─────────│ Sensor simulator     │
     │  (in series) │   input    │ (device under test)   │  analog  │ (ESP32)              │
     └──────▲───────┘            │                       │◄─────────│ reed pulses, DAC,    │
            │                    │ Wi-Fi ──► Pi access   │  enable  │ I2C sensor faults    │
   18650 or bench supply         │ point and MQTT broker │─────────►│                      │
                                 └───────────────────────┘          └──────────────────────┘
```

**Raspberry Pi (test host).**
- Flashes the ToughC5 with builds made on the development machine or in CI (`esptool` or OpenOCD over the USB-Serial/JTAG), and captures the console.
- Runs the Joulescope through its Python driver, so power tests are scripted and repeatable. Confirm early that the driver runs on 64-bit Raspberry Pi OS.
- Hosts the **MQTT broker** (Mosquitto) and a **Wi-Fi access point** (hostapd) for the station, so tests can take the broker or the access point away on cue to prove the offline backup and back-fill, and check every published message.
- Talks to the sensor simulator over USB serial.

**Joulescope.**
- Sits in series with the ToughC5's battery input, fed from a real 18650 or a bench supply.
- During power tests no other path may power the board or bypass the measurement. USB power must be off: use a hub with per-port power switching controlled from the Pi (`uhubctl`), or a data-only cable. The USB-Serial/JTAG disconnects in deep sleep anyway.
- If a spare GPIO is free, the firmware toggles it at state changes (wake, sensor read, Wi-Fi connect, publish, flash write). The Joulescope records it on a general-purpose input alongside the current, so energy can be attributed to each state.

**Sensor simulator (second ESP32, proposed).** A second ESP32, running its own small ESP-IDF firmware (`Tests/Simulator/`), produces known inputs so tests are deterministic and can cover cases that are hard to produce with real sensors.
- **Wind and rain pulses.** Open-drain outputs that mimic a reed switch closing to ground against the station's pull-up. They are generated with the RMT peripheral or timers, so frequency, duty cycle, gust profiles, contact bounce and rain tip bursts are exact. This replaces the signal generator in Phase 2 and tests the LP-core counter across deep sleep, which a person turning the anemometer cannot do repeatably.
- **Wind vane and UV (analog).** A 12-bit DAC (for example an MCP4728 quad DAC on the simulator's own I2C bus) drives ADS1115 channels A0 and A1 in place of the vane divider and the ML8511. Tests step through the 16 vane positions, between-position and open or short faults, and UV levels. The simulator watches the station's switched sensor 3V3 rail (M5-Bus 3V3 pin) and only drives the outputs while it is on, which also checks that the firmware powers the sensors.
- **I2C sensors, in two stages.**
  1. Real SHT31-D, BME280 and TSL2591 on the bench, with their supply or bus connection switched by the simulator (an I2C switch such as the TCA9548A, or a load switch). This injects "sensor missing" and "sensor dropped out mid-read" faults.
  2. Optional, later: the simulator emulates the sensors as I2C targets at their addresses, returning scripted values and faults (NACK, bad CRC, stuck or out-of-range readings). This needs a spike first: ESP32 I2C target mode must answer reads quickly enough on the shared bus, and the BME280 emulation must supply calibration data and raw values that compensate to the wanted readings.
- **Control.** A simple line-based command protocol over USB serial (for example `wind 12.5`, `rain tips 10`, `vane 5`, `uv 1.8`, `sensor sht31 off`), wrapped in a Python class used by the tests.

**Why a second ESP32 rather than the Pi's GPIOs.** The Pi is not real-time. Its GPIO timing jitters under Linux, and it has no DAC and no usable I2C target mode. Keeping the timing-critical signal generation on a microcontroller leaves the Pi to orchestrate and record.

### 5.3 Display and touch UI (LVGL)

The ToughC5 has a 2.0" 320 × 240 IPS panel (ILI9342C, SPI) with a CHSC6540 capacitive touch controller on the shared I2C bus. The UI is built with **LVGL v9**.

| Part | Component | Notes |
|---|---|---|
| Graphics library | `lvgl/lvgl` (v9) | Widgets, styles, fonts, input handling |
| ESP-IDF glue | `espressif/esp_lvgl_port` | LVGL task and tick, display and touch registration, buffer handling |
| Panel driver | `espressif/esp_lcd_ili9341` | Drives the ILI9342C at 40 MHz on SPI2 (G7 MOSI, G8 MISO, G9 SCK, G25 CS, G26 DC). Native 320 × 240 landscape, no swap or mirror; BGR colour order and inverted colours |
| Touch driver | `Board::Touch` (`board_toughc5`) | There is no CHSC6540 driver in the registry, so a small polling driver reads it on the shared I2C bus (0x2E, 400 kHz, finite timeout) and feeds an LVGL pointer input directly. The protocol follows M5GFX's `Touch_CHSC6540`. The touch interrupt goes to the M5PM1 (`PMG0`) and **the reset is M5PM1 `GPIO2` (`PM_TP_RST`), not M5IOE1** |

**Screens:**
- **Readings:** temperature, humidity, pressure and trend, wind speed, gust and direction, rain, UV and light.
- **Status:** battery and charge state, Wi-Fi signal, last publish time, readings waiting in the flash backup, firmware version.
- **Settings:** intervals, Wi-Fi and broker details, and calibration offsets, written to NVS. Used during first-boot setup as well as later.

**Power-up** (`Board::ToughC5::DisplayPowerOn()`, following M5GFX's ToughC5 sequence): M5PM1 3.3V LDO on (`PWR_CFG` `LDO_EN`; the panel stays dark without it), touch held in reset, LCD enable (`PYG5`) high, a 2 ms LCD reset pulse on `PYG4`, touch reset released, 120 ms wait. The backlight (`PYG10`) is M5IOE1 PWM channel 4 at 1 kHz, dimmed with a square-law duty curve. While the PWM is enabled it drives `PYG10` whatever the output register says, and the M5IOE1 keeps it across ESP32-C5 resets, so `DisplayAndCardOff()` disables the PWM before it drives the pin low.

**Design rules:**
- **Only on demand.** LVGL, the panel and touch are started only after a touch wake. They are shut down and the LCD and backlight are switched off through M5IOE1 after the 30 s timeout, before deep sleep.
- **Memory.** A full frame is 150 KB at 16-bit colour. Use two partial draw buffers in DMA-capable internal RAM (for example 1/10 of the screen each) rather than full frames. LVGL's own heap can go in PSRAM.
- **Fonts.** Build in only the fonts and sizes used, to keep the image small. LVGL adds roughly 300–500 KB to the app, well inside the 4 MB slots (§5.1).
- **Separation.** `ui/` only reads a snapshot of the latest readings and status, and writes settings through the `store/` NVS API. It never talks to sensors or transports directly, so the screens can also be built and checked on a PC with LVGL's SDL simulator.

## 6. Implementation phases

### Phase 0: bring-up and risk spikes (1–2 weeks)
1. ~~Set up ESP-IDF 6.1.1, the build and flash scripts, and CLion and VSCode; prove USB-JTAG and USB-serial access to the board.~~ Done 2026-12-07.
2. ~~Confirm all four internal I2C devices respond.~~ Done 2026-12-09: touch 0x2E, RTC 0x32, M5IOE1 0x4F and M5PM1 0x6E all answer a probe on G2/G3 at 100 kHz.
3. **Spike R1 (shared I2C bus).** The M5PM1 and M5IOE1 libraries use `espressif/i2c_bus`, and the sensors use `esp-idf-lib/i2cdev`. Prove that they share **one** `i2c_master` bus handle: either i2cdev creates the bus and hands the handle to i2c_bus, or the reverse. Also prove that nothing pulls in the legacy `driver/i2c.h`.
   Done 2026-12-09, in the `board_toughc5` component:
   - **i2cdev creates and owns the bus.** A probe through a temporary `i2c_dev_t` creates it (i2cdev creates buses lazily), then `i2cdev_get_shared_handle()` gives the `i2c_master_bus_handle_t` to `M5PM1::begin(bus, 0x6E)` and `M5IOE1::begin(bus, 0x4F)`. The M5 libraries then use `i2c_master` directly; `espressif/i2c_bus` is pulled in as a dependency but its bus is never created.
   - On the board: M5PM1 reports ID 0x50, SW 'T', Vbat 4152 mV, Vin 5276 mV; M5IOE1 reports UID 0x98C4, firmware 'W'. An `sht3x` descriptor on the same port reuses the bus (no sensor attached, so it answers `ESP_ERR_INVALID_RESPONSE` as expected), and the M5 chips still read correctly afterwards.
   - No object includes `driver/i2c.h` (checked with `ninja -t deps`) and no legacy symbol (`i2c_driver_install`, `i2c_param_config`) is linked. `CONFIG_I2CDEV_USE_LEGACY_DRIVER` and `CONFIG_I2C_BUS_BACKWARD_CONFIG` stay off in `sdkconfig.defaults`.
   - Things to remember: **M5IOE1's library default address is 0x6F**, but it is 0x4F on the ToughC5, so the address must always be passed. Start M5IOE1 with `M5IOE1_INT_MODE_DISABLED`; its default polling mode starts a task. **esp-idf-lib drivers pick their own speed** (sht3x asks for 1 MHz): set `i2c_dev.cfg.master.clk_speed` to 100 kHz after `*_init_desc()` (risk R7).
   - **All the bench sensors on the shared bus** (2026-12-10). The self-test now runs every esp-idf-lib driver the station uses (`sht3x`, `bmp280`, `tsl2591`, `ads111x`) on the i2cdev bus, after the M5 drivers, with the sensors powered from the switched M5-Bus 3V3 rail and I2C through Port A. Every check passed on each of five runs, with no I2C errors or retries:

     | Sensor | Address | Reading (indoors) |
     |---|---|---|
     | SHT31-D | 0x44 | 20.8 °C, 59.6 %RH |
     | BME280 (forced mode) | 0x77 | 21.3 °C, 1006.7 hPa, 52.6 %RH |
     | TSL2591 | 0x29 | 176–192 lux |
     | ADS1115, A1 = ML8511 | 0x48 | 1.012 V (the ML8511's no-UV output) |

     The ADS1115's unwired inputs float at about 0.59 V. All the sensors leave the bus when `BOOST_EN` is switched off (after up to 80 ms here).
   - The self-test checks the BME280's chip ID (0x60), because the driver also accepts chips without a humidity sensor.
   - **The BME280 reads warmer and drier than the SHT31-D.** Straight after it was fitted it read about 1.5 °C warmer (still warm from handling); once settled the gap was 0.45 °C (21.27 °C against 20.83 °C) and the humidity was about 7 %RH lower (52.6 against 59.6 %RH). The temperature gap is within the BME280's ±1 °C. The 0.45 °C accounts for only about 1.5 %RH of the humidity gap, and the rest is beyond the two parts' combined tolerance (±3 and ±2 %RH), so repeat the comparison over a longer period before trusting either part's humidity; a salt-bottle check would settle which one is right. Both results support using the SHT31-D for temperature and humidity, with the BME280 as a cross-check (§3.2).
4. **Spike R2 (LP GPIO access).** Find out which of G0, G1 and G4–G6 can physically be reached on the internal expansion board, and the pinout of its GPIO and UART HY2.0 ports.
5. **Spike R3 (sleep current).** Turn off the LCD, backlight and SD through M5IOE1, enter deep sleep, and measure the current with the Joulescope. Compare this with the M5PM1 shutdown mode (10 µA) using an RTC alarm wake. Also measure the cost of the external rail: `BOOST_EN` on with the sensors idle, and the energy of one power-on, settle and read. On battery the sensors' 3.3V is made by boosting the cell to 5V and regulating it down again.
   - **Power measurement application** (2026-12-10, `Source/main/PowerTest.cpp`, selected in menuconfig). Each wake switches `BOOST_EN` on, reads the SHT31-D, BME280, TSL2591 and ADS1115 (ML8511) and the M5PM1's Vbat and Vin, logs them, switches `BOOST_EN` off and deep sleeps for 60 s on the timer. The sensor reading moved to `Sensors.cpp`, shared with the self-test. Checked over USB: the cycle repeats every 61.9 s, each wake reports a deep sleep timer start, and every sensor reads every time. Timings from the log, not counting the USB wait: the application starts 65 ms after boot and is awake about 510 ms. The sensors are powered for about 360 ms: 54 ms switching on and settling, then 304 ms reading, mostly the TSL2591's 100 ms integration and the BME280's forced measurement. Once one settle took 104 ms, which suggests the M5PM1 needed a second `BOOST_EN` write.
   - The USB-Serial/JTAG drops off the bus in deep sleep and logging before the host reconnects is lost, so the application waits for the host after each wake (an option, to be turned off for the Joulescope).
   - **First Joulescope capture** (2026-12-10, `Tests/Power/capture.py`, JS110 in series with the battery at 3.70 V, USB unplugged, 3 minutes at 10 kHz). The firmware still waited 3 s for USB on each wake and did not yet drive the display and microSD enables:
     - **Deep sleep draws 8.6 mA** (7.8 to 10.2 mA, 1st to 99th percentile), about 32 mW. That is far above the budget in §4.5 and would empty a 3000 mAh cell in about 12 days, so finding where it goes is the main R3 task.
     - A wake lasts 3.94 s at about 35 mA (138 mC, 510 mJ), of which 3 s is the USB wait. The period is 63.9 s.
     - Switching `BOOST_EN` on draws an inrush peak of about 1.75 A for one sample (0.1 ms) while the external rail's capacitors charge.
     - On the battery the M5PM1 reads Vin 0 mV and Vbat about 3.70 V.
     - **30 minutes, same set-up** (28 wakes, no missing samples): the same 8.58 mA sleep current (mean, 31.7 mW), 143 mC and 527 mJ per wake, a 64.0 s period, 10.27 mA average, so about 12 days on 3000 mAh. In one wake out of 28 the `BOOST_EN` inrush (1.91 A, the highest seen; the others were 1.70–1.85 A) **tripped the ESP32-C5's brownout detector**: the chip reset, lost the RTC memory and ran a full second wake. At 10 kHz the Joulescope saw the supply fall from 3.697 V to at least 3.545 V; faster dips are averaged out. Part of the drop may come from the Joulescope's shunt while it changes current range, so repeat at 2 MHz, and with a fixed current range. Either way the external rail needs a softer start before deployment, for example a slower `BOOST_EN` ramp if the M5PM1 has one, more bulk capacitance, or a current-limited load switch.
     - Two of the 28 sensor power-ons took 104 ms to settle instead of 54 ms although the first `BOOST_EN` write applied; the extra 50 ms is not explained yet.
   - **Display and microSD off** (2026-12-10, not yet measured). From the schematic, the LCD (`PYB_LCD_EN`, PYG5, MT9700 switch U9), backlight (`PYB_BL_EN`, PYG10, Q1/Q2) and microSD (`PYB_TF_EN`, PYG6, MT9700) enables are active high with 100k pull-downs. `Board::DisplayAndCardOff()` drives all three low, and the LCD reset (PYG4) too; `Initialise()` and the power test before each sleep call it. The power test now skips the USB wait when Vin is below 4.5 V.
   - **30 minutes with the display-off build** (same set-up):
     - **Sleep current is unchanged at 8.69 mA**, the same as the baseline to within 0.01 mA. The display and microSD were already off because of the pull-downs; `DisplayAndCardOff()` now makes sure of it. It costs about 160–200 ms of I2C per call, so the time awake went up from about 505 ms to 827 ms.
     - The USB wait is skipped on battery (Vin 0 mV).
     - **11 power-glitch resets** (`RTC_PWR_GLITCH`), every one when `BOOST_EN` switched on; the retry then worked. The baseline had 1 brownout in 28 wakes. With the USB wait gone, `BOOST_EN` now switches on about 0.6 s after boot rather than 3.5 s; whether that matters is not known yet.
     - **2 power-on resets during deep sleep** (at 119 s and 338 s). Each time the current fell to about 0 for 10–30 ms, which no firmware state explains, so check the battery and Joulescope leads for a loose contact first. At 119 s the board then drew about 1.3 mA for 830 ms before starting. After the second one the next sleep drew 12.45 mA, with 15 mA, 11 ms blips once a second.
   - **30 minutes after rerouting the battery and Joulescope leads** (same firmware). **No resets and no dropouts** in 28 wakes, so the power-on resets, and probably the power-glitch resets too, came from the leads moving during the previous run. Sleep 8.74 mA (8.73–9.16 mA per second). A normal wake lasts 1.15 s at 40.3 mA (46.3 mC, 171 mJ); the firmware counts 827 ms from the application starting.
     - **Two wakes took 3.2 s.** The display-off call after `BOOST_EN` went off found the I2C bus stuck for 2 s while the external rail fell, then i2c_master warned "GPIO 2/3 is not usable" and recovered. Fixed: the power test now switches the display off before the external power, and nothing uses the bus after that.
     - **One wake hung awake** (cycle 30, from 1704 s to past the end of the capture at about 41 mA, and still hung afterwards). The log stops at "Boost Enabled", inside `SetExternalPower(true)`. The M5PM1 driver calls `i2c_master_transmit` and `i2c_master_transmit_receive` with a timeout of -1 (for ever) when it uses the new driver, so a transfer that the `BOOST_EN` inrush corrupts can block for good. Fixed for now: the power test arms the task watchdog (10 s, panic and reset) for each wake. The real fixes are a finite timeout in the M5PM1 driver (raise it upstream) and a softer start for the external rail.
   - **10 minutes with the watchdog build** (9 wakes): no hangs and no slow 3.2 s wakes. Sleep 8.69 mA, a normal wake 1.15 s and 47.3 mC (175 mJ), period 61.2 s, average 9.30 mA. **But 3 of the 9 wakes were reset by a power glitch** (`RTC_PWR_GLITCH`) when `BOOST_EN` switched on; each retry worked and cost about 30 mC (110 mJ) more. With 0 in 28 wakes in the previous run and 11 in 30 minutes before that, the glitch resets come and go, so the lead resistance may only make them more likely. The `BOOST_EN` inrush is the next problem to solve after the sleep current.
   - Still to do for R3: find where the 8.7 mA goes (whether the ESP32-C5 is really in deep sleep, and what else 3V3_L2 feeds), stop the `BOOST_EN` inrush resets, rule out the leads for the power-on resets, and try the M5PM1 shutdown mode with an RTC wake.
6. ~~Add a README and CI (GitHub Actions: `./build.sh` for esp32c5).~~ Done 2026-12-10: `.github/workflows/build.yml` runs `./build.sh` in the `espressif/idf:v6.1.1` container on every pull request and every push to `main` (and by hand), with warnings as errors. It adds the `idf.py size` report to the job summary and keeps the firmware images, ELF, map and flash arguments as an artifact for 14 days. The image tag must change with the project's ESP-IDF version. `.github/workflows/checks.yml` runs `run-checks.sh` (cppcheck and clang-format) and `clang-tidy.sh` in the same image; any finding fails the job. `.github/workflows/membrowse.yml` (added 2026-12-10) builds in the same image and sends the memory use (from the ELF, the generated `memory.ld` and `sections.ld`, the map file, and the compiled partition table, so that flash is measured against the 4 MB app slot) to [MemBrowse](https://membrowse.com), which comments on pull requests with the change; `membrowse-onboard.yml` fills in the history by hand, using the target in `.github/membrowse-targets.json`. The MemBrowse action needs Python with pip, so the workflows put ESP-IDF's Python environment from the image first on the PATH.
7. **Develop test scripts** (Python, in a `Tests/` directory, run on the Raspberry Pi test rig in §5.2), extended in each later phase:
   - **On-target tests** with `pytest-embedded` (`pytest-embedded-idf`, `pytest-embedded-serial-esp`): flash a build, capture the boot log and console output, and check for expected lines and the absence of errors and panics. A test build can run self-checks (I2C scan, sensor reads, LP counter) and print the results for the script to check.
   - **Host tests** for logic that does not need the hardware, such as `wx_calc` (vane lookup, dew point, MSL reduction, UV index) and the record and payload encoding. Run them in CI.
   - **Power tests** driving the Joulescope through its Python API: record current over a set number of wake cycles, report energy per wake, per publish and per flash write, and compare the results with the budget in §4.5.
   - **End-to-end tests:** an MQTT subscriber that checks the published messages (schema, value ranges, intervals, no gaps), and scripted Wi-Fi or broker outages that prove the flash back-fill.
8. **Set up the Raspberry Pi test host** (§5.2): Python environment, `esptool` and OpenOCD, the Joulescope driver, Mosquitto and the Wi-Fi access point. Prove a scripted flash, boot-log check and Joulescope capture from the Pi.

**Exit criteria:** the sensors and PMIC share the bus, LP pins are identified, and baseline sleep current is known.

### Phase 1: sensors on the bench (1–2 weeks)
1. Put the SHT31-D, BME280 and TSL2591 drivers (already added and proven in the Phase 0 self-test) behind the `sensors/` interface. Things found in Phase 0 for the adapters:
   - Set each `i2c_dev.cfg.master.clk_speed` to 100 kHz after `*_init_desc()`. `ads111x_init_desc()` is the exception: it keeps a speed set before the call and only fills in its 1 MHz default when none is set.
   - Wait at least 1 ms between `sht3x_init()` (which sends Clear Status) and the first measurement, or the SHT3x NACKs the second command.
   - `bmp280_init()` also accepts chips without a humidity sensor and then returns humidity as 0, so the adapter must check that `id` is 0x60 (BME280).
   - `tsl2591_init()` waits for the first integration cycle (100 ms by default), so the first reading is valid. Power the TSL2591 down after reading it.
2. Add the ADS1115: channel A0 = vane, A1 = ML8511, A2 = 3V3 reference (ratiometric UV reading), A3 = spare. The bench ADS1115 is wired this way (ML8511 on A1). The ML8511 reads about 1.0 V with no UV, as the datasheet says.
3. Put the vane divider and ML8511 on the switched M5-Bus 3V3 rail (`BOOST_EN`, §2). Check that the 50 ms settle time is enough for every sensor, and that each one is powered off between wakes.
4. Write `wx_calc` with unit tests on the host: vane lookup table, dew point, MSL reduction, UV index.
5. Add a serial console command that prints all readings.
6. Build the sensor simulator (§5.2): wind and rain pulse outputs, the DAC for the vane and UV, and the command protocol with its Python wrapper. Add the switched I2C sensor connection for fault injection.
7. Bring up the display with LVGL (§5.3): ILI9342C panel, CHSC6540 touch, backlight through M5IOE1, and a first screen showing the live readings. Measure the time and energy from touch wake to first frame.
   Started 2026-12-15, ahead of the sensors, with simulated readings: the `ui` component (`Ui::Display`, `Ui::Screens`, `Ui::Readings`) and the "Display demonstration" application (menuconfig, Weather station > Application; `main/DisplayDemo.cpp`). Checked on the board:
   - **Splash** screen for 15 s after a reset (title, firmware version, progress bar), then the readings screen.
   - **Readings** screen: six tiles (temperature, humidity, pressure and trend, wind, rain, UV and light), Wi-Fi and battery status, a gear button, and an amber "Simulated data" footer. Refreshed every 2 s.
   - **Settings** screen behind the gear button, closed with a Close button: backlight brightness (applied live), sample and send intervals, screen timeout, Wi-Fi state and firmware version. Held in RAM until the `store/` NVS API exists.
   - After **30 s without a touch** the backlight goes off and the panel sleeps; a tap wakes it on the readings screen, and the waking tap is not passed to the widgets. The board does not deep sleep yet.
   - Orientation, colours, touch positions and the brightness control are correct. The image is 750 KB with LVGL and the Montserrat 14, 24 and 32 fonts.
   - Still to do: start the display only on a touch wake through the M5PM1, switch the LCD off before deep sleep, and measure the time and energy from touch wake to first frame.

### Phase 2: wind and rain (1–2 weeks)
1. Port the LP-core GPIO pulse counter. Add the windowed gust and the total.
2. Add debounce hardware, and validate it with the sensor simulator (pulses up to 50 Hz, with contact bounce, across deep sleep) and by turning the anemometer by hand.
3. Calibrate the rain gauge by pouring a known volume.
4. Implement fallback Option B behind a Kconfig switch.

### Phase 3: power management (1 week)
1. Build the full duty-cycle state machine, with the RTC/LP-RAM buffer.
2. Measure energy per wake, per publish and per flash write with the Joulescope, and recompute the budget table in §4.5.
3. Use the measurements to choose default sample and transmit intervals (D4).
4. Add battery monitoring (M5PM1), a low-battery policy (longer intervals, then logging to flash only) and brown-out-safe behaviour.

### Phase 4: Wi-Fi, MQTT and offline backup (2 weeks)
1. Build provisioning (SoftAP or BLE) and store the Wi-Fi credentials, broker address and intervals in NVS. Add the LVGL status and settings screens (§5.3).
2. Add MQTT over TLS with batch publishing at QoS 1. Try 5 GHz against 2.4 GHz to see which connects faster.
3. Add the flash backup (§4.4): LittleFS on the `storage` partition, daily binary files, a sent-position index, space management, and CSV export over USB.
4. Add back-fill: re-publish unsent readings from flash when the link returns. Test it by turning the broker or access point off for a day.
5. Add Home Assistant discovery and a sample InfluxDB/Grafana or Home Assistant dashboard.
6. Add OTA updates with rollback, using the partition layout in §5.1. Test a deliberately bad image to prove the rollback.

### Phase 5: field hardware (2–3 weeks, can overlap phases 3–4)
1. Build the sensor head: a louvred radiation shield (3D-printed ASA, or a commercial one) holding the SHT31-D and BME280.
2. Build the light and UV window: a top-facing PTFE diffuser over the TSL2591 and ML8511, with the ML8511 behind a UV-transparent window (glass blocks UV-B).
3. Add cable glands and M12 connectors, and put ESD/TVS on external lines.
4. Fit the 18650 cell and solar charger, and a mounting mast. Mount the ToughC5 under a cover.
5. Publish the hardware docs: wiring diagram, bill of materials (inventory parts first) and 3D-print files.

### Phase 6: validation and v1.0 release (ongoing)
1. Run for two weeks side by side with a reference (a nearby official station, or a calibrated handheld).
2. Calibrate the offsets: lux attenuation, UV scale and the vane's north offset.
3. Do a 30-day unattended battery and solar run, including at least one deliberate Wi-Fi outage to prove the flash backup and back-fill.
4. Release v1.0 (Wi-Fi and MQTT) with build instructions, documentation, a changelog and the hardware files.

### Phase 7: LoRa (after v1.0)
1. Wire the Grove LoRa-E5 to the UART port. Write a small AT-command driver covering join, uplink, low-power mode and ADR.
2. Choose the region and network (TTN or ChirpStack). Write the payload codec, with a decoder in JS for TTN.
3. Measure range from the intended site, and energy per uplink against Wi-Fi.
4. Decide how LoRa is used: as a fallback when Wi-Fi fails, or as the only link at sites without Wi-Fi. In both cases the flash backup still applies.

## 7. Risks

| ID | Risk | Mitigation |
|---|---|---|
| R1 | The PMIC/IO-expander libraries (`i2c_bus`) and the sensor drivers (`i2cdev`) each try to create the I2C bus, or one of them uses the legacy driver. | **Closed 2026-12-09.** i2cdev owns the bus and hands its `i2c_master` handle to the M5PM1 and M5IOE1 drivers; no legacy driver is built or linked (Phase 0, step 3). |
| R2 | LP-capable GPIOs (0–6) cannot be reached from outside the case. | Option B sampling, or route signals through an M5-Bus header inside the case. |
| R3 | Board deep-sleep current is much higher than the SoC alone, because of PMIC rails. | Measure in Phase 0. Consider the M5PM1 shutdown mode with RTC wake, plus an external low-power counter (for example a small MCU or counter IC) for wind and rain. |
| R4 | The ToughC5 case is only splash-resistant. | Mount it in a ventilated secondary IP65 box or under an eave. Desiccant and conformal coating are optional. |
| R5 | Li-ion charging below 0 °C. | Use a solar charger with a battery-temperature cut-off, and shelter the 18650. Or use a 12 V sealed lead-acid battery, which can be charged below 0 °C (option in §4.5). |
| R8 | The flash backup fills during a long outage, or is written during a brown-out. | LittleFS (power-loss safe), batched writes, deletion of files already sent, and oldest-first discard with a reported count if the partition fills. |
| R6 | The light and UV sensors saturate or drift under real sunlight. | Use a diffuser plus calibration. Upgrade to an LTR390 later. |
| R7 | I2C over a long cable, through Port A's TXS0102 level shifter. | 100 kHz, twisted pairs, the LTC4311 terminator, and a short cable to the shield. Test the TXS0102 with the real cable and pull-ups; if it misbehaves, use the M5-Bus SDA/SCL pair that is wired straight to G2/G3, with no TXS0102 (confirm which pair on the schematic first). |

## 8. Decisions

| ID | Decision | Outcome | Status |
|---|---|---|---|
| D1 | LoRa | **Wi-Fi first, LoRa later** (Phase 7, after v1.0). Keep `transport_if` open for it. Use the **Grove LoRa-E5** (LoRaWAN stack on board, UART only) rather than the RFM95 Feather, which would need SPI pins plus a LoRaWAN stack on the ESP32. | Decided |
| D2 | Where readings go | **MQTT.** Bridges to other systems (Home Assistant, InfluxDB, public weather networks) are built on the broker side. | Decided |
| D3 | Battery and power | **One 18650 Li-ion cell plus solar charging.** A 12 V sealed lead-acid battery on the 6–24 V input is under consideration as an alternative (§4.5). | Decided |
| D4 | Sample and transmit intervals | **To be determined.** Configurable in NVS. Defaults will be chosen from the Phase 3 power measurements. | Open |
| D5 | Licence | **MIT**, for the whole project. | Decided |
| D6 | Offline backup | **Internal flash (LittleFS `storage` partition, about 7.9 MB)** holds readings whenever Wi-Fi (or later LoRa) is unavailable, and they are back-filled when the link returns (§4.4). The microSD card is not used. | Decided |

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
| Seeed Grove LoRa-E5 | LoRaWAN, in Phase 7 (D1) | 0–1 / 2 |
| Anemometer, vane, rain gauge | Wind and rain | Held |

**Test equipment (§5.2):**
- Joulescope for current and energy measurement (Phases 0, 3 and 6), driven by the power test scripts.
- Raspberry Pi as the test host (USB to the ToughC5, the Joulescope and the simulator; MQTT broker and Wi-Fi access point).
- To buy for the sensor simulator: a second ESP32 development board, an MCP4728 quad DAC (or similar), an I2C switch (TCA9548A) or load switch, and a USB hub with per-port power switching supported by `uhubctl`.

**Still to buy:** 18650 Li-ion cell (protected, with an MX1.25 lead or holder), solar panel and charger with battery-temperature cut-off, radiation shield, PTFE diffuser and UV window, cable glands and M12 cable, TVS diodes, and the 100 kΩ resistors and 100 nF capacitors for debounce.
