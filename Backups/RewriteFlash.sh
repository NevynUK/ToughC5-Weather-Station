#!/bin/bash
#
#   RewriteFlash.sh -- write a whole-flash image made by BackupFlash.sh back onto the ToughC5
#   (ESP32-C5), for example to restore the M5Stack factory firmware.
#
#   This replaces everything on the flash: bootloader, partition table, application and all
#   data partitions (NVS, SPIFFS).  The image's SHA-256 checksum is checked first when a
#   .sha256 file is next to it, the flash is written over the built-in USB-Serial/JTAG with
#   esptool, and the result is checked against the image.
#
#   Needs ESP-IDF 6.1.1 active in the shell (for esptool).  Run ./RewriteFlash.sh --help for
#   the options.
#

set -euo pipefail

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

CHIP="esp32c5"
PORT="${ESPPORT:-}"
BAUD=921600
IMAGE=""
ASSUME_YES=false
DRYRUN=false

usage() {
    echo "$0: Write a whole-flash image back onto the ToughC5"
    echo ""
    echo "Usage: $0 [options] IMAGE"
    echo ""
    echo "IMAGE is a file made by BackupFlash.sh.  Everything on the flash is replaced."
    echo ""
    echo "Options:"
    echo "-h | --help             Display this message"
    echo "-y | --yes              Do not ask for confirmation"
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
        -y|--yes)
            ASSUME_YES=true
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
        -*)
            echo "${red}Unknown command line option ($i).${reset}"
            echo "Run $0 --help for information on valid options."
            exit 1
            ;;
        *)
            if [ -n "$IMAGE" ]; then
                echo "${red}Only one image can be written ($IMAGE and $i given).${reset}"
                exit 1
            fi
            IMAGE="$i"
            ;;
    esac
done

if [ -z "$IMAGE" ]; then
    usage
    exit 1
fi
if [ ! -f "$IMAGE" ]; then
    echo "${red}$IMAGE does not exist.${reset}"
    exit 1
fi

if [ -z "${IDF_PATH:-}" ] || ! python -c 'import esptool' >/dev/null 2>&1; then
    echo "${red}esptool is not available: ESP-IDF is not active in this shell.${reset}"
    echo "Activate ESP-IDF 6.1.1 first, for example:"
    echo "    source ~/.espressif/tools/activate_idf_v6.1.1.sh"
    exit 1
fi

#
#   Check the image against the checksum BackupFlash.sh wrote, so a damaged or truncated
#   file is never written.
#
if [ -f "$IMAGE.sha256" ]; then
    expected=$(cut -d ' ' -f 1 "$IMAGE.sha256")
    actual=$(shasum -a 256 "$IMAGE" | cut -d ' ' -f 1)
    if [ "$expected" != "$actual" ]; then
        echo "${red}Checksum mismatch for $IMAGE: expected $expected, found $actual.${reset}"
        exit 1
    fi
    echo "Checksum ${green}matches${reset} $IMAGE.sha256."
else
    echo "${yellow}Warning: no $IMAGE.sha256, so the image cannot be checked before writing.${reset}"
fi

size=$(wc -c < "$IMAGE" | tr -d ' ')
if [ $((size % 4096)) -ne 0 ]; then
    echo "${red}$IMAGE is $size bytes, not a whole number of 4 KB sectors; it is not a whole-flash image.${reset}"
    exit 1
fi

if ! $ASSUME_YES && ! $DRYRUN; then
    echo "${yellow}This replaces everything on the flash ($size bytes from offset 0) with $IMAGE.${reset}"
    read -r -p "Continue? [y/N] " answer
    case "$answer" in
        y|Y|yes|YES)
            ;;
        *)
            echo "Nothing written."
            exit 1
            ;;
    esac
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
#   keep: write the image byte for byte.  Without it esptool rewrites the flash mode, size and
#   frequency fields of the bootloader header, and the flash would no longer match the image.
#
run_command "${esptool[@]}" write-flash --flash-mode keep --flash-freq keep --flash-size keep 0 "$IMAGE"
run_command "${esptool[@]}" verify-flash 0 "$IMAGE"

if ! $DRYRUN; then
    printf "Flash ${green}rewritten and verified${reset} from %s.\n" "$IMAGE"
fi
