#!/bin/bash
#
#   BackupFlash.sh -- read the whole flash of the ToughC5 (ESP32-C5) into an image file.
#
#   The image is read over the built-in USB-Serial/JTAG with esptool, checked against the
#   flash (esptool compares checksums computed on the chip), and a SHA-256 checksum is
#   written next to it for RewriteFlash.sh to check before restoring.
#
#   Images are kept in this directory by default.  They are not committed: they hold
#   M5Stack's factory firmware and anything the device has stored (Wi-Fi credentials in NVS,
#   for example).
#
#   Needs ESP-IDF 6.1.1 active in the shell (for esptool).  Run ./BackupFlash.sh --help for
#   the options.
#

set -euo pipefail
scriptdir="$( cd "$(dirname "$0")" ; pwd -P )"

if [ -t 1 ]; then
    red=$(tput setaf 1)
    green=$(tput setaf 2)
    reset=$(tput sgr0)
else
    red=""
    green=""
    reset=""
fi

CHIP="esp32c5"
PORT="${ESPPORT:-}"
BAUD=921600
OUTPUT=""
DRYRUN=false

usage() {
    echo "$0: Back up the whole flash of the ToughC5 to an image file"
    echo ""
    echo "Default output: $scriptdir/ToughC5-<date>-<time>.bin, plus a .sha256 checksum file."
    echo ""
    echo "Options:"
    echo "-h | --help             Display this message"
    echo "-o=FILE | --output=FILE Image file to write (refuses to overwrite an existing file)"
    echo "-p=PORT | --port=PORT   Serial port (default: ESPPORT, or auto-detect)"
    echo "-b=BAUD | --baud=BAUD   Baud rate (default: $BAUD)"
    echo "--chip=CHIP             esptool chip type (default: $CHIP)"
    echo "--dryrun                Print the commands without running them"
    echo ""
}

for i in "$@"; do
    case $i in
        -h|--help)
            usage
            exit 0
            ;;
        -o=*|--output=*)
            OUTPUT="${i#*=}"
            ;;
        -p=*|--port=*)
            PORT="${i#*=}"
            ;;
        -b=*|--baud=*)
            BAUD="${i#*=}"
            ;;
        --chip=*)
            CHIP="${i#*=}"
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

if [ -z "${IDF_PATH:-}" ] || ! python -c 'import esptool' >/dev/null 2>&1; then
    echo "${red}esptool is not available: ESP-IDF is not active in this shell.${reset}"
    echo "Activate ESP-IDF 6.1.1 first, for example:"
    echo "    source ~/.espressif/tools/activate_idf_v6.1.1.sh"
    exit 1
fi

if [ -z "$OUTPUT" ]; then
    OUTPUT="$scriptdir/ToughC5-$(date +%Y-%m-%d-%H%M%S).bin"
fi
if [ -e "$OUTPUT" ]; then
    echo "${red}$OUTPUT already exists; choose another name with --output.${reset}"
    exit 1
fi

esptool=(python -m esptool --chip "$CHIP" -b "$BAUD")
if [ -n "$PORT" ]; then
    esptool+=(-p "$PORT")
fi

run_command() {
    echo "Executing command: $*"
    if ! $DRYRUN; then
        "$@"
    fi
}

#
#   ALL reads the whole flash, whatever size esptool detects.
#
run_command "${esptool[@]}" read-flash 0 ALL "$OUTPUT"
run_command "${esptool[@]}" verify-flash 0 "$OUTPUT"

if ! $DRYRUN; then
    (cd "$(dirname "$OUTPUT")" && shasum -a 256 "$(basename "$OUTPUT")" > "$(basename "$OUTPUT").sha256")
    size=$(wc -c < "$OUTPUT" | tr -d ' ')
    printf "Backup ${green}verified${reset}: %s (%d bytes)\n" "$OUTPUT" "$size"
    printf "Checksum: %s\n" "$(cut -d ' ' -f 1 "$OUTPUT.sha256")"
fi
