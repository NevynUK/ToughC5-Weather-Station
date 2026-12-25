# ESP32 Test Runner: Initial Plan

Status: started. The simulator firmware builds, and runs with the station firmware in an emulator (§9). Nothing has been tested on hardware. Last updated: 2026-12-25.

The test runner replays `Tests/Data/readings.csv` to the ToughC5 through an ESP32 that pretends to be the station's sensors, then compares what the station reports with what it was given. It is the sensor simulator of [Plan.md](Plan.md) §5.2, with the I2C sensor emulation (stage 2 there, "optional, later") brought forward to be the main path.

## 1. Main findings

| Question | Answer |
|---|---|
| Can one ESP32 be several I2C devices? | **Not with its I2C hardware.** The station needs four addresses. The ESP32-C5 and C6 have one I2C controller that can be a target, with one address and no address mask; ESP-IDF 6.1.1 rejects target mode on their second (LP) controller. The plan is a target written in software on one board, with one board per address as the fallback (§3). |
| Is the wind direction a problem? | **No.** The station reads the vane through the ADS1115, which is an I2C device. Emulating the ADS1115 makes the direction a number in a register, with no analog signal. |
| Can PWM provide an analog output? | **Yes**, with an RC filter, to test a real ADS1115. The C5 and C6 have no DAC. This is an optional extra (§5). |
| Can CSV readings become real sensor data? | **Yes.** A prototype of the BME280 inverse calculation came back to within 0.01 °C, 0.001 hPa and 0.01 %RH (§4). |
| Can time be compressed? | **Yes, except for wind.** Wind speed *is* a pulse rate, so speeding up the pulses changes the reading. Everything else can be replayed as fast as the station can read it (§7). |

## 2. Test data

### 2.1 What `readings.csv` contains

10,439 rows from 2026-12-23 19:33:34 to 2026-12-24 10:34:04 UTC (15 hours). Rows are 5–6 s apart, with no gap over 10 s and no blank values.

| Column | Range | Goes to |
|---|---|---|
| `temperature_c` | 21.2–24.6 | SHT31-D and BME280 |
| `humidity_percent` | 34.5–39.0 | SHT31-D and BME280 |
| `pressure_mbar` | 1030.4–1042.7 | BME280 |
| `light_lux` | 0–183.3 | TSL2591 |

The ranges are narrow: no frost, high humidity, low pressure or daylight. The CSV is a good realistic baseline, but separate synthetic scenarios must cover the extremes (§8).

### 2.2 What must be synthesised

Wind speed, wind direction and rain, as expected. **UV is missing too**: the ML8511 is on ADS1115 input A1, with the 3.3 V reference on A2.

| Signal | Model |
|---|---|
| Wind speed | A slowly varying mean, plus correlated turbulence, plus **gusts**. Gusts arrive at random, rise in 1–3 s, hold for 3–10 s and decay, peaking at 1.3–2 times the mean. Generated at 1 Hz. Includes calm periods with no pulses. |
| Wind direction | A slow veer plus noise that shrinks as the wind rises, wrapped at 360° and rounded to the vane's 16 positions. Holds its position in a calm. |
| Rain | Showers with a start, a duration and a rate that rises and falls, converted to tip times at 0.2794 mm per tip. |
| UV | A daylight curve from the timestamp, reduced by cloud. Near zero for most of this overnight file, so a separate UV sweep is needed. |

Conversions follow Plan.md §4.2: 1 Hz = 2.4 km/h, so 60 km/h is 25 Hz.

The generator takes a **fixed random seed**, so the same scenario always gives the same data. It also writes the expected values (mean, gust, direction, tip count) for the comparison.

## 3. Emulating the I2C sensors

### 3.1 Addresses

| Address | Sensor | What the mock must do |
|---|---|---|
| 0x29 | TSL2591 | ID 0x50; enable, control and persistence registers; "valid" flag set after the integration time; two channel counts |
| 0x44 | SHT31-D | 16-bit commands (clear status, single-shot measure); six data bytes with CRC-8; NACK while measuring |
| 0x48 | ADS1115 | Config and conversion registers; result follows the selected input and gain; busy bit |
| 0x77 | BME280 | ID 0x60; soft reset; calibration block; forced mode with busy status; 8-byte data burst |

The mock must not answer 0x2E, 0x32, 0x4F or 0x6E. These belong to the ToughC5's internal devices, whose traffic also reaches Port A.

### 3.2 Options

| Option | For | Against |
|---|---|---|
| **A. Software target on one board (recommended, spike first)** | One board, one clock, all four sensors in step. Full control of faults such as NACKs and stuck lines. | Timing-critical code to write and prove. |
| **B. Hardware target, one board per address (fallback)** | Uses Espressif's driver. | Four C5/C6 boards, or two with two controllers each (ESP32, S3, H2). They must be kept in step. |

**Why A looks feasible.** At 100 kHz a bit lasts 10 µs, which is 1,600 CPU cycles on a C6 at 160 MHz or 2,400 on a C5 at 240 MHz. The mock can also hold SCL low while it prepares a byte (clock stretching); the station's I2C driver waits about 2.5 ms by default before giving up.

**Rules for the software target:**
- Interrupt code and its data stay in internal RAM, at the highest usable priority. No flash writes during a test, because they stall code that runs from flash.
- Only stretch the clock after one of the four addresses has matched, never for internal devices.
- The sensor models sit behind a small interface (`onWrite`, `onRead`), so options A and B share them.

**Spike pass criterion:** 10,000 complete four-sensor read cycles at 100 kHz through Port A, with no I2C errors on the station, no disturbance to the internal devices, and stretches under 500 µs. If it fails, use option B.

## 4. Converting readings to data packets

The conversion runs **on the simulator** when the station reads, because the right answer depends on settings the station has written, such as the ADS1115 input and gain.

| Sensor | Conversion | Accuracy |
|---|---|---|
| SHT31-D | Raw T = (T + 45) / 175 × 65535; raw RH = RH / 100 × 65535; CRC-8 with polynomial 0x31, initial value 0xFF | 0.002 °C |
| BME280 | Fixed calibration constants. Search for the raw temperature, then use it to search for raw pressure and humidity, since both depend on it. | 0.01 °C, 0.001 hPa, 0.01 %RH |
| TSL2591 | Invert the driver's lux formula for the current gain and integration time | At the default low gain and 100 ms, one count is about 4 lux if the infrared channel is 0. Choosing both channels together gives finer steps. |
| ADS1115 | Volts / full scale × 32768 for the selected input | 0.125 mV at ±4.096 V |

The BME280 figures come from a prototype run over 337 points: a sample of the CSV, plus −20 to 45 °C, 950 to 1045 hPa and 5 to 98 %RH.

**Avoiding a shared mistake.** If the simulator and the checks used the same wrong formula, tests would still pass. So check the encoders against datasheet examples and register dumps from the real sensors. The station decodes with the independent esp-idf-lib drivers.

## 5. Wind direction

**Main path: emulated ADS1115.** Input A0 returns 3.3 V × R / (R + 10 kΩ) for the current vane position. Open and short circuits, and voltages between positions, are just other numbers.

**Optional path: PWM into a real ADS1115**, to test the converter and wiring:
- LEDC PWM at about 19.5 kHz with 12 bits (0.8 mV steps), through 10 kΩ and 1 µF into A0.
- Worst-case ripple is about 4 mV and settling takes about 100 ms.
- The vane is the SparkFun one. With its published resistor values and a 10 kΩ divider, the closest two positions are **30 mV** apart, so this is accurate enough.
- The PWM voltage follows the simulator's 3.3 V supply, not the station's. Measure both, or calibrate.
- Switch the emulated ADS1115 off for this test, since both use 0x48.

This avoids buying the MCP4728 DAC in Plan.md §5.2, unless a precise UV voltage for a real ADS1115 is wanted later.

## 6. Hardware

### 6.1 Boards

Use one **ESP32-C5** for option A (decided 2026-12-25). It has a faster core than the C6: 240 MHz against 160 MHz. The firmware should also build for the C6, as a spare and for option B.

### 6.2 Connections

| Signal | Simulator pin (proposed) | ToughC5 |
|---|---|---|
| SDA, SCL | GPIO8, GPIO9 | Port A SDA, SCL |
| Wind pulses | GPIO4, open drain | Anemometer input (G4 proposed in Plan.md) |
| Rain pulses | GPIO5, open drain | Rain input (G5 proposed in Plan.md) |
| Rail sense | GPIO10, through 10 kΩ | M5-Bus 3V3 |
| Vane PWM (optional) | GPIO6, through the RC filter | Real ADS1115 A0 |
| Ground | GND | GND |

These are for the ESP32-C5, whose GPIO16–22 are used by the flash. The I2C and rail pins can be changed in menuconfig. Check them against the board used, avoiding its strapping and USB pins.

- **Remove the real sensors first**: they have the same addresses.
- **Pull SDA and SCL up to the ToughC5's M5-Bus 3V3**, not to the simulator's supply. Otherwise the simulator feeds current into the station when its sensor power is off.
- **The simulator only answers while the rail is on.** This also proves that the firmware powers its sensors.
- Reed switches close to ground, so open-drain outputs match them. The pull-up is on the station's side.
- A hardware timer generates the pulses, with an interrupt for each edge, and can add contact bounce. The RMT peripheral was the first choice, but its symbols are too short for the many seconds between pulses in a light wind.

## 7. Time compression

Two clocks are kept apart: **data time** (the CSV timestamps) and **real time**.

| Mode | How it advances | Use |
|---|---|---|
| **Real time** | Data time = real time | Wind and gusts, deep sleep, soak tests |
| **Scaled** (×N) | Data time runs N times faster. The row is fixed when the rail switches on, so one wake never mixes two rows. | The complete sleep and wake cycle, faster |
| **Lockstep** | The host sets a row, asks the station to read, collects the result, then moves on | Fastest, and repeatable |

**What compression does to each signal:**
- **Temperature, humidity, pressure, light, UV, direction:** no effect.
- **Wind speed:** pulses always run at their true rate. In scaled mode the gusts are generated in real time, so a 3 s gust still lasts 3 s.
- **Wind resolution:** counting for W seconds gives steps of 2.4 / W km/h: 0.8 km/h over 3 s, but 8 km/h over 0.3 s. Lockstep therefore does not check wind speed unless a row is held for at least 3 s.
- **Rain:** the number of tips is kept, so the total is right. The apparent rate rises N times, so the host divides it by N. Tips are never closer than a set minimum (200 ms to start with); any excess is queued and reported.

**Estimated run times for the 15-hour file.** Reading the four sensors took 304 ms in the power tests; sleep and wake adds about 2 s per cycle.

| Run | All 10,439 rows | One row per minute (about 900) |
|---|---|---|
| Lockstep, station awake | about 1 hour | about 5 minutes |
| Deep sleep, 1 s sleep time | about 6 hours | about 30–40 minutes |

One row per minute in lockstep is the everyday test. The time per cycle is limited by the station's own sensor waits, not by the simulator.

## 8. Software

```
Tests/
├── Data/readings.csv           recorded readings
├── Simulator/                  ESP-IDF 6.1.1 project (C++), targets esp32c5 and esp32c6
│   ├── components/i2c_target/  software target (A), hardware target (B)
│   ├── components/sensors/     SHT31, BME280, TSL2591 and ADS1115 models; no hardware code
│   ├── components/pulses/      wind and rain from a hardware timer
│   └── main/                   scenario store, clock, command protocol
└── Runner/                     Python
    ├── scenario.py             CSV + synthesis → scenario and expected values
    ├── simulator.py            serial link to the simulator
    ├── station.py              reset the ToughC5, collect its output
    ├── run.py                  run one scenario from the command line
    ├── report.py               compare, summarise, plot
    └── test_*.py               pytest
```

**Scenario storage.** The host uploads the scenario to the simulator's RAM over USB, with a CRC. Packed at about 12 bytes a row, plus the 1 Hz wind track, the whole file needs roughly 180–240 KB. This keeps USB delays out of the replay and needs no flash writes.

**Simulator commands** (text lines over USB serial, each answered with `OK` or `ERR`):

| Command | Action |
|---|---|
| `load <bytes> <crc>` | Upload a scenario |
| `reset` | Back to row 0; clear clock, counters and faults; stop the pulses |
| `mode realtime`, `mode scaled <N>`, `mode lockstep` | Choose how time advances |
| `start`, `stop`, `row <n>` | Run control |
| `wind <km/h>`, `tips <count> [ms]`, `bounce <count> <us>` | Pulses by hand (built) |
| `track clear`, `track wind ...`, `track rain ...`, `track play`, `track stop` | Upload and play wind speeds, one a second, and rain tip times (built) |
| `set <signal> <value>` | Override one value by hand |
| `fault <sensor> <type>` | `nack`, `crc`, `stuck`, `badid`, `range`, `off` |
| `status` | Row, pulses and tips sent, I2C transactions and errors |

The simulator logs the row used for each station read, so the host can match results without relying on the two clocks agreeing.

**Changes to the station firmware.** A fourth application in `Kconfig.projbuild`, "Sensor replay test", which:
- reads all the sensors with the existing `Sensors::Read...` functions, and counts the wind and rain pulses;
- prints one JSON line per reading, prefixed `READING `, with a sequence number, every value and any error codes;
- stays awake, and reads when it receives `read` or at the interval set with `every <ms>`. Sleeping between readings is still to be added.

The normal firmware is not changed for the test. Once the Phase 2 LP-core counter exists, this application uses it; until then it counts with a GPIO interrupt while awake (PCNT's glitch filter is too short for contact bounce), so wind and rain across deep sleep **cannot be tested yet**.

**Sequence of a run:**
1. Build the scenario and expected values.
2. `reset` the simulator, load the scenario and set the mode.
3. Reset the ToughC5 over its USB port and wait for its ready line.
4. `start`, then collect station output and simulator log, reopening the station's port whenever deep sleep closes it.
5. Compare, then write `results.csv`, the raw logs, a summary and plots to `Tests/Runner/Results/` (not committed).
6. Exit with a non-zero code on failure, for CI or a script.

**Starting tolerances** (simulator to station): 0.02 °C, 0.05 %RH, 0.02 hPa, lux within one count at the current gain, exact vane position, wind within one pulse per window, exact rain tip count.

**Scenarios:** the CSV baseline; environmental extremes; all 16 vane positions; a wind sweep up to 50 Hz (120 km/h); gusts; heavy rain; contact bounce; each fault on each sensor.

## 9. Running in the emulator

`esp-emu` 1.6 can run both firmwares on the Mac, with no hardware attached:

```
station firmware  ──I2C──►  Tests/Runner/emulate.py  ──UART1──►  simulator firmware
(esp-emu, ESP32-C5)                (bridge)                     (esp-emu, ESP32-C5)
```

The emulator has no I2C target, so two chips cannot share an emulated bus. Instead, the bridge receives each I2C transaction from the station's emulator and passes it to the simulator over a serial link. The simulator is built with that link in place of its I2C pins (menuconfig, Sensor simulator).

```bash
source ~/.espressif/tools/activate_idf_v6.1.1.sh
Tests/Runner/build_emulated.sh
Tests/Runner/emulate.py            # The station reads the simulated sensors
Tests/Runner/emulate_pulses.py     # Wind and rain pulses, timed at the simulator's pins
Tests/Runner/emulate_replay.py     # A scenario, from readings.csv to the station's JSON
```

`emulate_replay.py` plays part of a scenario to the station's replay application and checks every sensor value, the pulse and tip counts, and the mean and gust speeds. It holds both chips' clocks, keeps the simulator just ahead, and puts each edge of its wind and rain pins on the station's at the right time. The default is 300 s with a reading every 10 s.

In `emulate.py`, each set of conditions resets the station, runs its unmodified self-test and compares what it reads with what the simulator was set to. The default is ten rows of `readings.csv` and two extremes.

| Covered | Not covered |
|---|---|
| Sensor models and data packets, read by the station's real drivers | I2C timing, clock stretching and the TXS0102 |
| Measurement delays, on the station's clock | The software I2C target's interrupt |
| Sensors silent while the station's external power is off | Real M5PM1 and M5IOE1 behaviour: the bridge stands in for them with plain registers |
| Wind, gust, rain and bounce timing at the simulator's pins, and the station counting them while awake | Counting in deep sleep: the LP core counter is not written yet |
| Simulator commands | Deep sleep, which `esp-emu` does not emulate on the ESP32-C5 |

The software I2C target's logic is tested separately on the Mac (`Tests/Simulator/HostTests`), by a simulated controller that moves SCL and SDA. **Only hardware can show whether its interrupt is fast enough**, so the §3.2 spike is still needed.

## 10. Steps

**Progress (2026-12-25):**
- Step 1: the software target is written and builds, but is untested on hardware.
- Step 2: done in the emulator. Comparing with register dumps from the real sensors remains.
- Step 3: done (`Tests/Runner/scenario.py`). The wind and rain can be uploaded; the CSV rows are still set one at a time.
- Step 4: `set`, `reset` and `status` work. Scenario upload, the modes, `run.py` and running on hardware remain. The station's replay application is done, and passes in the emulator with the runner setting each row.
- Step 5: the simulator's side is done in the emulator: over 10 minutes of gusts, the pulses were never more than 1.2 out. The station counts them, with contact bounce, to within 1.5 pulses of the scenario and with no rain tip lost. The oscilloscope check remains.

Each step ends with something that can be checked.

1. **I2C spike.** Software target answering at 0x44 only, then at all four addresses with fixed values. *Done when:* the §3.2 criterion passes, or option B is chosen.
2. **Sensor models.** The four models and encoders, with unit tests on the Mac. *Done when:* tests match datasheet examples, and the unmodified Phase 0 self-test passes against the simulator.
3. **Scenario generator.** CSV import, synthesis, expected values and plots. *Done when:* the same seed gives an identical file, and the gusts look right.
4. **Lockstep replay.** Simulator commands, the station's replay application and `run.py`. *Done when:* the one-row-per-minute CSV passes from a single command.
5. **Pulses.** Wind, rain and bounce, checked with an oscilloscope or PCNT loopback, then against the station. *Done when:* counts match over a 10-minute gust scenario.
6. **Real-time and scaled modes**, including deep sleep and reconnecting to the port. *Done when:* a scaled run completes with no lost readings.
7. **Faults and pytest suite.** *Done when:* every fault gives the expected error on the station, and it recovers.
8. **Optional:** PWM into a real ADS1115; move the runner to the Raspberry Pi; build the simulator in CI.

Steps 2 and 3 do not depend on the spike and can be done alongside it. Afterwards, update Plan.md §5.2 and its shopping list to match.

## 11. Risks

| Risk | Mitigation |
|---|---|
| The software target misses edges | Spike first, on the faster C5; clock stretching; option B |
| Port A's TXS0102 level shifter handles clock stretching badly | Test through Port A in the spike, not on a direct connection |
| The emulator gives false confidence | Treat it as a test of logic and data only; repeat the same checks on hardware |
| Wind and rain inputs cannot be reached on the ToughC5 (Plan.md risk R2) | Confirm G4 and G5 before step 5; steps 1–4 do not need them |
| The mock behaves better than the real sensors | Emulate busy times and NACKs; compare with register dumps; keep a self-test run with real sensors |

`Tests/Signals/awg.py` stays useful as an independent pulse source to check the simulator against.

## 12. Decisions

| Question | Decision (2026-12-25) |
|---|---|
| Simulator board | ESP32-C5 |
| Wind vane | SparkFun, read against a 10 kΩ divider (Plan.md §4.2) |
| Test data | `readings.csv` lives in `Tests/Data/` and is committed |
| Test host | The Mac first; nothing should prevent a later move to the Raspberry Pi |
