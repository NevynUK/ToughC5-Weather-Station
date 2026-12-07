#!/bin/bash
#
#   flash.sh -- flash the weather station firmware onto the M5Stack ToughC5.
#
#   Two routes, both through the USB-C port inside the ToughC5 case, which is the
#   ESP32-C5's built-in USB-Serial/JTAG:
#
#     USB serial (default)   esptool, through idf.py flash / app-flash.
#     JTAG (--jtag)          OpenOCD, as the debugger uses.  Useful when the serial route
#                            cannot reset the chip into its bootloader.
#
#   Needs ESP-IDF 6.1.1 activated in the shell and a build in Source/build (./build.sh).
#
#   Run ./flash.sh --help for the options.
#

set -euo pipefail
scriptdir="$( cd "$(dirname "$0")" ; pwd -P )"
sourcedir="$scriptdir/Source"
builddir="$sourcedir/build"

if [ -t 1 ]; then
    red=$(tput setaf 1)
    green=$(tput setaf 2)
    reset=$(tput sgr0)
else
    red=""
    green=""
    reset=""
fi

JTAG=false
APP_ONLY=false
MONITOR=false
DRYRUN=false
PORT=""

usage() {
    echo "$0: Flash the weather station firmware onto the M5Stack ToughC5"
    echo ""
    echo "Default action: flash the bootloader, partition table and application over USB serial."
    echo ""
    echo "Options:"
    echo "-h | --help             Display this message"
    echo "--app                   Flash the application only"
    echo "--jtag                  Flash over the built-in USB-JTAG with OpenOCD instead of esptool"
    echo "-m | --monitor          Open the serial monitor after flashing (Ctrl-] to leave)"
    echo "-p=PORT | --port=PORT   Serial port for esptool and the monitor (default: ESPPORT or auto)"
    echo "--dryrun                Print the commands without running them"
    echo ""
}

for i in "$@"; do
    case $i in
        -h|--help)
            usage
            exit 0
            ;;
        --app)
            APP_ONLY=true
            ;;
        --jtag)
            JTAG=true
            ;;
        -m|--monitor)
            MONITOR=true
            ;;
        -p=*|--port=*)
            PORT="${i#*=}"
            ;;
        --dryrun)
            DRYRUN=true
            ;;
        *)
            echo "${red}Unknown command line option ($i).${reset}"
            echo "Run $0 --help for information on valid options."
            exit 1
            ;;
    esac
done

if ! command -v idf.py >/dev/null 2>&1 || [ -z "${IDF_PATH:-}" ]; then
    echo "${red}ESP-IDF is not active in this shell: idf.py is not on the PATH or IDF_PATH is not set.${reset}"
    echo "Activate ESP-IDF 6.1.1 first, for example:"
    echo "    source ~/.espressif/tools/activate_idf_v6.1.1.sh"
    exit 1
fi

if [ ! -f "$builddir/flasher_args.json" ]; then
    echo "${red}No build found in $builddir.  Run ./build.sh first.${reset}"
    exit 1
fi

run_command() {
    echo "Executing command: $*"
    if ! $DRYRUN; then
        "$@"
    fi
}

idf=(idf.py -C "$sourcedir" -B "$builddir")
if [ -n "$PORT" ]; then
    idf+=(-p "$PORT")
fi

if $JTAG; then
    #
    #   OpenOCD writes the images listed in flasher_args.json, the same file esptool uses,
    #   so the offsets always match the partition table of this build.
    #
    if $APP_ONLY; then
        app_file=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["app"]["file"])' "$builddir/flasher_args.json")
        app_offset=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["app"]["offset"])' "$builddir/flasher_args.json")
        program="program_esp $builddir/$app_file $app_offset verify reset exit"
    else
        program="program_esp_bins $builddir flasher_args.json verify reset exit"
    fi
    run_command "$scriptdir/tools/openocd" -f board/esp32c5-builtin.cfg -c "$program"
else
    if $APP_ONLY; then
        run_command "${idf[@]}" app-flash
    else
        run_command "${idf[@]}" flash
    fi
fi

printf "Flash ${green}succeeded${reset}.\n"

if $MONITOR; then
    run_command "${idf[@]}" monitor
fi
