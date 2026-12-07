#!/bin/bash
#
#   build.sh -- build the weather station firmware (the ESP-IDF project in Source/).
#
#   Needs ESP-IDF 6.1.1 activated in the shell, so that idf.py is on the PATH and IDF_PATH
#   is set.  Builds into Source/build, the directory CLion and VSCode use too.
#
#   Run ./build.sh --help for the options.
#

set -euo pipefail
scriptdir="$( cd "$(dirname "$0")" ; pwd -P )"
sourcedir="$scriptdir/Source"
builddir="$sourcedir/build"
EXPECTED_IDF_VERSION="6.1.1"

if [ -t 1 ]; then
    red=$(tput setaf 1)
    green=$(tput setaf 2)
    yellow=$(tput setaf 3)
    reset=$(tput sgr0)
else
    red=""
    green=""
    yellow=""
    reset=""
fi

CLEAN=false
FULLCLEAN=false
CONFIGURE=false
MENUCONFIG=false
BUILD=true
DRYRUN=false
FLASH=false
FLASH_OPTIONS=()

usage() {
    echo "$0: Build the weather station firmware (ESP-IDF project in Source/)"
    echo ""
    echo "Default action: build the bootloader, partition table and application."
    echo ""
    echo "Options:"
    echo "-h | --help             Display this message"
    echo "-c | --clean            Clean the build output, then build"
    echo "--fullclean             Remove Source/build, Source/managed_components and"
    echo "                        Source/sdkconfig, then build from scratch"
    echo "--configure             Configure only (writes Source/build/compile_commands.json)"
    echo "--menuconfig            Open the ESP-IDF configuration menu instead of building"
    echo "--dryrun                Print the commands without running them"
    echo ""
    echo "Flashing after a successful build (passed on to flash.sh):"
    echo "-f | --flash            Flash over USB serial (esptool) once the build succeeds"
    echo "--jtag                  With --flash: flash over the built-in USB-JTAG (OpenOCD)"
    echo "--app                   With --flash: flash the application only"
    echo "-m | --monitor          With --flash: open the serial monitor afterwards"
    echo "-p=PORT | --port=PORT   With --flash: serial port to use (default: ESPPORT or auto)"
    echo ""
}

for i in "$@"; do
    case $i in
        -h|--help)
            usage
            exit 0
            ;;
        -c|--clean)
            CLEAN=true
            ;;
        --fullclean)
            FULLCLEAN=true
            ;;
        --configure)
            CONFIGURE=true
            BUILD=false
            ;;
        --menuconfig)
            MENUCONFIG=true
            BUILD=false
            ;;
        --dryrun)
            DRYRUN=true
            ;;
        -f|--flash)
            FLASH=true
            ;;
        --jtag|--app|-m|--monitor|-p=*|--port=*)
            FLASH_OPTIONS+=("$i")
            ;;
        *)
            echo "${red}Unknown command line option ($i).${reset}"
            echo "Run $0 --help for information on valid options."
            exit 1
            ;;
    esac
done

if [ ${#FLASH_OPTIONS[@]} -gt 0 ] && ! $FLASH; then
    echo "${red}${FLASH_OPTIONS[*]} only apply with --flash.${reset}"
    exit 1
fi

#
#   ESP-IDF must be active in this shell.
#
if ! command -v idf.py >/dev/null 2>&1 || [ -z "${IDF_PATH:-}" ]; then
    echo "${red}ESP-IDF is not active in this shell: idf.py is not on the PATH or IDF_PATH is not set.${reset}"
    echo "Activate ESP-IDF $EXPECTED_IDF_VERSION first, for example:"
    echo "    source ~/.espressif/tools/activate_idf_v$EXPECTED_IDF_VERSION.sh"
    exit 1
fi

idf_version="$(idf.py --version 2>/dev/null || true)"
if [[ "$idf_version" != *"v$EXPECTED_IDF_VERSION"* ]]; then
    echo "${yellow}Warning: expected ESP-IDF v$EXPECTED_IDF_VERSION, found '${idf_version:-unknown}' ($IDF_PATH).${reset}"
fi

run_command() {
    echo "Executing command: $*"
    if ! $DRYRUN; then
        "$@"
    fi
}

if $FULLCLEAN; then
    run_command rm -rf "$builddir" "$sourcedir/managed_components"
    run_command rm -f "$sourcedir/sdkconfig" "$sourcedir/sdkconfig.old"
fi

if $CLEAN; then
    run_command idf.py -C "$sourcedir" -B "$builddir" clean
fi

if $MENUCONFIG; then
    run_command idf.py -C "$sourcedir" -B "$builddir" menuconfig
    exit 0
fi

if $CONFIGURE; then
    run_command idf.py -C "$sourcedir" -B "$builddir" reconfigure
fi

if $BUILD; then
    started=$(date +%s)
    run_command idf.py -C "$sourcedir" -B "$builddir" build
    finished=$(date +%s)
    printf "Build ${green}succeeded${reset} at %s in %ds.\n" "$(date +%T)" "$((finished - started))"
fi

if $FLASH; then
    flash_command=("$scriptdir/flash.sh")
    if [ ${#FLASH_OPTIONS[@]} -gt 0 ]; then
        flash_command+=("${FLASH_OPTIONS[@]}")
    fi
    if $DRYRUN; then
        flash_command+=(--dryrun)
    fi
    "${flash_command[@]}"
fi
