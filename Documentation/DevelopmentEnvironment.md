# Development environment

The firmware is an ESP-IDF 6.1.1 project in `Source/`. It can be built, flashed and debugged from the command line, CLion or VSCode. All three use the same scripts and the same build directory (`Source/build`), so you can move between them without rebuilding.

The set-up follows the Meadow-ESP32 project: the same `.clang-format` and `.clang-tidy` rules, CLion run configurations, and small wrapper scripts so that no committed file holds a path that only exists on one machine.

## Prerequisites

1. **ESP-IDF 6.1.1**, installed with the Espressif installer (EIM), so that `~/.espressif/tools/activate_idf_v6.1.1.sh` exists. The installation needs the `riscv32-esp-elf` toolchain, `riscv32-esp-elf-gdb`, `openocd-esp32`, `esp-clang` and `esp-clangd` tools.
2. **ESP-IDF active in the environment.** Every script and IDE configuration expects `idf.py`, `openocd`, `riscv32-esp-elf-gdb`, `clangd` and `clang` on the `PATH`, and `IDF_PATH` and `OPENOCD_SCRIPTS` set. In a terminal:

   ```sh
   source ~/.espressif/tools/activate_idf_v6.1.1.sh
   ```

   On macOS, CLion and VSCode take their environment from the login shell when they start. Activate ESP-IDF in the login shell's start-up file (for example `~/.zprofile`), and restart the IDE after changing it.
3. **The board.** Connect the USB-C port inside the ToughC5 case. It is the ESP32-C5's built-in USB-Serial/JTAG (USB ID 303a:1001) and appears as `/dev/cu.usbmodem*`. It provides flashing, the serial console and JTAG debugging over one cable.

## Command line

All scripts are in the repository root and work from any directory.

| Command | What it does |
|---|---|
| `./build.sh` | Build the bootloader, partition table and application |
| `./build.sh --clean` | Clean, then build |
| `./build.sh --fullclean` | Remove `Source/build`, `Source/managed_components` and `Source/sdkconfig`, then build from scratch |
| `./build.sh --configure` | Configure only; writes `Source/build/compile_commands.json` for clangd |
| `./build.sh --menuconfig` | Open the ESP-IDF configuration menu |
| `./build.sh --flash [flash options]` | Build, then run `flash.sh` with the flash options |
| `./flash.sh` | Flash everything over USB serial (esptool) |
| `./flash.sh --app` | Flash the application only |
| `./flash.sh --jtag [--app]` | Flash over USB-JTAG with OpenOCD instead of esptool |
| `./flash.sh --monitor` | Flash, then open the serial monitor (Ctrl-] to leave) |
| `./flash.sh --port=/dev/cu.usbmodem101` | Choose the serial port (default: `ESPPORT`, or auto-detect) |

Both scripts take `--help` and `--dryrun`, which prints the commands without running them.

### Applications

The firmware holds two applications, chosen in `./build.sh --menuconfig` under **Weather station → Application**. Both are always compiled, so CI and the code checks cover them whichever is selected; the choice is kept in `Source/sdkconfig`, which is not committed.

| Application | What it does |
|---|---|
| Phase 0 self-test (default) | Scans the I2C bus, reads every sensor once and logs `PASS`/`FAIL` lines (`SelfTest.cpp`) |
| Power measurement (spike R3) | On each wake: switches the external power on, reads every sensor, logs the readings and timings, switches the power off and deep sleeps (`PowerTest.cpp`) |

Power measurement settings, in the same menu:

- **Deep sleep time:** 60 s by default.
- **Wait for the USB console after each wake:** on by default. The USB-Serial/JTAG drops off the bus during deep sleep, and anything logged before the host has reconnected is lost. With this on, each wake on USB power waits up to 3 s for the host, then 1 s more for it to reopen the port. The wait is skipped when the M5PM1 reads Vin below 4.5 V (it reads 0 mV on the battery alone), so it does not affect Joulescope measurements.

Before each sleep the power test switches off the sensors' external power and, through the M5IOE1, the LCD, backlight and microSD slot, as the deployed station will. `Board::Initialise()` switches the display and microSD off too.

While the board sleeps there is no serial port, so `flash.sh` fails with "No such file or directory". Flash while the board is awake: wait for the port to appear, then flash at once (esptool resets the chip into download mode over USB). A serial monitor has to reopen the port after every wake.

### Power measurement with the Joulescope

`Tests/Power/capture.py` records the supply current with a Joulescope (JS110 or later) in series with the battery, logs the firmware's UART console alongside, and reports the sleep current, each wake's length, charge and energy, the cycle period, the average current and a battery life estimate. Set up the Python environment once:

```bash
python3 -m venv Tests/.venv
Tests/.venv/bin/pip install -r Tests/requirements.txt
```

Then, with the power measurement application flashed and the board on the battery (USB unplugged, so nothing else powers it):

```bash
Tests/.venv/bin/python Tests/Power/capture.py --duration 1800 --serial /dev/cu.usbserial-XXXX
```

- Close the Joulescope UI first: only one program can use the device.
- Each capture goes to `Tests/Power/Captures/<date-time>/` (not committed): `samples.npz` (current and voltage at 10 kHz by default), `uart.log` (console lines with the time since the first sample), `summary.txt` and `summary.json`, and the plots `current.png` (the whole capture) and `wake.png` (one wake).
- The wake threshold is chosen from the capture: between the sleep level and the awake level on a log scale. Override it with `--wake-threshold` (amps). `Tests/Power/analyse.py <capture directory>` re-runs the analysis on a saved capture.
- The UART console is the ESP32-C5's UART0 (G11 and G12, 115200 baud); a USB-to-serial adapter on those pins shows the log while the USB is unplugged.

### Code checks

Two scripts check the project's own sources: both cover the station (`Source/main` and `Source/components`), and `run-checks.sh` also covers the sensor simulator (`Tests/Simulator`). CI runs both on every pull request (`.github/workflows/checks.yml`), so run them before pushing. CI also builds the simulator and the station's replay test, and runs the unit tests (`.github/workflows/tests.yml`); the tests in `esp-emu` are only run by hand ([TestRunner.md](TestRunner.md) §9).

| Command | What it does |
|---|---|
| `./run-checks.sh` | cppcheck, then clang-format against `.clang-format`. Fails on any cppcheck finding or badly formatted file |
| `./run-checks.sh --fix` | cppcheck, then reformat the files in place |
| `./clang-tidy.sh` | clang-tidy with the checks in `.clang-tidy`; lists the issues |
| `./clang-tidy.sh --summary` | Also count the issues by check and by file |
| `./clang-tidy.sh --fix` | Apply the fixes clang-tidy offers; review them and run both scripts again |
| `./clang-tidy.sh --checks='-*,modernize-use-nodiscard' 'board_toughc5/'` | Run chosen checks on the files matching a pattern |
| `./clang-tidy.sh --fail` | Exit with status 1 on any issue (what CI runs) |

- **Activate ESP-IDF first.** `clang-format`, `clang-tidy` and `run-clang-tidy` then come from its esp-clang package (LLVM 21), the same versions CI uses. clang-format versions can disagree about the same code. cppcheck is not part of ESP-IDF: install it with Homebrew (`brew install cppcheck`). CI uses Ubuntu's package, which is older (2.13 against 2.22) and may report less.
- **clang-tidy needs a build database.** It reads `Source/build/compile_commands.json`, so build or run `./build.sh --configure` first. `tools/clang-tidy/make_database.py` rewrites the GCC commands for clang in `Source/build/clang-tidy-database`: it drops GCC-only options, expands the toolchain's `cxxflags` file and adds the picolibc and libstdc++ header directories that GCC reports. The script warns when the build database looks out of date.
- **cppcheck** runs with the `warning`, `style`, `performance` and `portability` checks. `useStlAlgorithm` is suppressed, because clang-tidy's `readability-use-anyofallof` covers the same loops. Suppress a single finding inline with `// cppcheck-suppress <id>`.

The scripts are adapted from the Meadow-ESP32 project.

`idf.py` picks up the `Debug-ESP-IDF 6.1.1` preset from `Source/CMakePresets.json`, so command-line builds are configured the same way as CLion's.

**JTAG or serial?** The serial route is the default and is what `idf.py flash` uses. The JTAG route is what the debug configurations use before a session. It is also the fallback when esptool cannot reset the chip into its bootloader (for example, when the firmware has reconfigured the USB pins).

## CLion

### One-time set-up

1. Add a toolchain named exactly **ESP-IDF 6.1.1** (Settings → Build, Execution, Deployment → Toolchains). Use the System toolset, with the environment file set to `~/.espressif/tools/activate_idf_v6.1.1.sh`. If Meadow-ESP32 is already set up on the machine, this toolchain exists already.
2. Open the **repository root** in CLion. `.idea/misc.xml` tells CLion that the CMake project is in `Source/`, and CLion loads the `Debug-ESP-IDF 6.1.1` profile from `Source/CMakePresets.json`.

### Run configurations (folder *ESP 6.1.1*)

| Configuration | What it does |
|---|---|
| **Build and Flash All** | `./build.sh --flash`: build, then flash everything over USB serial |
| **App Flash (JTAG)** | `./build.sh --flash --jtag --app`: build, then flash the application over USB-JTAG |
| **ESP Flash Monitor** | `./build.sh --flash --monitor` in a terminal: build, flash, then open the console |
| **Debug (OpenOCD)** | Runs **App Flash (JTAG)**, starts OpenOCD with `Source/debug.cfg`, resets and halts the ESP32-C5, and attaches GDB |

Debugging uses `tools/openocd` and `tools/gdb`. These wrappers take OpenOCD and `riscv32-esp-elf-gdb` from the active ESP-IDF. A Homebrew or distro `openocd` lacks ESP32 support, so the wrapper adds IDF's scripts directory and refuses to run if ESP-IDF is not active.

### Code style and inspections

- `.idea/codeStyles` has clang-format support turned on, so CLion formats to `.clang-format`.
- The Clang-Tidy inspection is limited to the **WeatherStation Sources** scope (`Source/main` and `Source/components`) and reads `.clang-tidy`.
- `.idea/editor.xml` carries the same inspection severities as Meadow-ESP32.

## VSCode

### One-time set-up

1. Install the recommended extensions (VSCode offers them from `.vscode/extensions.json`):
   - **clangd**, for navigation, completion and clang-tidy.
   - **C/C++**, used only for its debugger. Its IntelliSense is turned off in `settings.json`, so it does not compete with clangd.
   - **ESP-IDF** (optional), for its tools. The tasks below do not need it.
2. Open the **repository root** as the workspace folder.
3. Build once (Terminal → Run Build Task, or `./build.sh --configure`), so that `Source/build/compile_commands.json` exists for clangd.

clangd is started through `tools/clangd`, which runs ESP-IDF's `esp-clangd` with the compiler built-in headers from `esp-clang`. `esp-clangd` does not ship those headers, and without them every file reports `'stdbool.h' file not found`. `.clangd` points clangd at `Source/build/compile_commands.json` and removes the GCC-only flags that clang does not understand.

### Tasks (Terminal → Run Task)

| Task | Runs |
|---|---|
| **Build** (default build task, ⇧⌘B) | `./build.sh` |
| Clean build | `./build.sh --clean` |
| Full clean build | `./build.sh --fullclean` |
| Configure (compile_commands.json) | `./build.sh --configure` |
| Menuconfig | `./build.sh --menuconfig` |
| Build and flash all (USB serial) | `./build.sh --flash` |
| Build and flash app (JTAG) | `./build.sh --flash --jtag --app` |
| Build, flash and monitor | `./build.sh --flash --monitor` |
| Monitor | `idf.py -C Source -B Source/build monitor` |

Compiler errors and warnings are picked up into the Problems view.

### Debugging (Run and Debug)

| Configuration | What it does |
|---|---|
| **Debug (OpenOCD)** | Runs the *Build and flash app (JTAG)* task, starts OpenOCD with `Source/debug.cfg` through `tools/openocd`, connects `tools/gdb`, resets and halts the chip, and stops at `app_main` |
| **Attach (OpenOCD, no flash or reset)** | Connects to the running firmware without flashing or resetting it |

## Backing up and restoring the whole flash

`Backups/` holds two scripts for saving and restoring the complete 16 MB flash: bootloader, partition table, application and all data partitions. Use them before overwriting firmware you want to keep, such as the M5Stack factory firmware. The image files (`*.bin`) and their checksums (`*.sha256`) stay in `Backups/` but are not committed. They contain M5Stack's firmware and anything the device has stored, for example Wi-Fi credentials in NVS.

| Command | What it does |
|---|---|
| `Backups/BackupFlash.sh` | Reads the whole flash into `Backups/ToughC5-<date>-<time>.bin` (about 80 s), checks it against the flash, and writes a `.sha256` file. Never overwrites an existing image. |
| `Backups/BackupFlash.sh --output=FILE` | The same, to a chosen file |
| `Backups/RewriteFlash.sh IMAGE` | Checks IMAGE against its `.sha256`, asks for confirmation, writes the whole flash (about 75 s), and checks the flash against the image |
| `Backups/RewriteFlash.sh --yes IMAGE` | The same, without the confirmation prompt |

Both take `--port=`, `--baud=`, `--dryrun` and `--help`, and need ESP-IDF active for esptool.

The factory firmware of the development board was saved on 2026-12-07 as `Backups/ToughC5-factory-2026-12-07.bin` (SHA-256 `2d027115…5a7ca0`). Restoring it was tested: the M5Stack demo boots again and detects `board_M5ToughC5`.

## Debugging notes

- **Deep sleep ends the session.** The USB-Serial/JTAG disconnects while the ESP32-C5 is in deep sleep, so the debugger and console drop. Disable sleep while debugging.
- **"Failed to read memory via program buffer"** in OpenOCD's output is harmless; OpenOCD falls back to another memory access method.
- **A debug session ends at once.** Usually OpenOCD failed to start, for example because another OpenOCD or a serial monitor holds the port. Check OpenOCD on its own:

  ```sh
  tools/openocd -f Source/debug.cfg -c "init; shutdown"
  ```
- **After an IDE Stop the board keeps running.** `Source/debug.cfg` resumes the core when GDB detaches, so the board is not left halted.
- **Seeing the boot log.** A reset through esptool's RTS line re-enumerates the USB port, so a monitor opened afterwards misses the first messages. `idf.py monitor` reconnects by itself. To capture a log from the very start, reset through JTAG while the port is open: `tools/openocd -f Source/debug.cfg -c "init; reset run; shutdown"`.
- **Console pins.** With the default configuration the console also uses UART0 on G11 and G12 (`cpu_start: GPIO 12 and 11 are used as console UART I/O pins`), with output copied to the USB-Serial/JTAG. If G11 and G12 are needed for the expansion UART (for example for the LoRa-E5), switch the console to USB-Serial/JTAG only in `sdkconfig.defaults`.

## Checked on 2026-12-07

These checks ran on a ToughC5 with ESP-IDF 6.1.1:

- **Build:** `./build.sh` built the placeholder application with no warnings.
- **clangd:** reported no errors on `Source/main/main.cpp` with clang-tidy enabled, using `tools/clangd`.
- **OpenOCD:** connected over USB-JTAG and examined the ESP32-C5 (revision v1.0).
- **esptool:** read the chip and flash IDs over USB serial (16 MB flash, 8 MB embedded PSRAM).
- **Flashing over USB serial:** `./flash.sh` wrote and verified all three images, and the application booted and logged its start-up message.
- **Flashing over JTAG:** `./flash.sh --jtag` and `--jtag --app` ran. A forced application write over JTAG took about 2.2 s and verified.
- **Debugging:** a scripted GDB session ran over OpenOCD with `Source/debug.cfg` and `tools/gdb`, the same pieces both IDEs use. It stopped at a hardware breakpoint in `app_main`, showed the backtrace and the FreeRTOS tasks as threads, stepped a line and printed a local. On detach the board kept running.
- **Backup and restore:** `Backups/BackupFlash.sh` and `Backups/RewriteFlash.sh` were run as described above.
- **Not yet run:** the debug configurations from inside the CLion and VSCode user interfaces. They use the same OpenOCD, GDB and `debug.cfg` as the scripted session.
