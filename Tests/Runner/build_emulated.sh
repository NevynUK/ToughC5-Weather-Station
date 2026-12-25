#!/bin/bash
#
#   build_emulated.sh -- build the station and the sensor simulator to run in esp-emu.
#
#   Builds in Tests/Runner/Build, with settings of its own, so Source/build and the settings
#   chosen in menuconfig are left alone.  The station is built twice: with its default
#   application, the self-test (Station), and with the sensor replay test (Replay).  Then run
#   the emulate*.py scripts in Tests/Runner.
#
#   Needs ESP-IDF 6.1.1 activated in the shell.  The builds run together and share the
#   processor cores.
#
set -euo pipefail
runnerdir="$( cd "$(dirname "$0")" ; pwd -P )"
repository="$( cd "$runnerdir/../.." ; pwd -P )"
builddir="$runnerdir/Build"
cores="$( getconf _NPROCESSORS_ONLN )"
jobs=$(( cores > 3 ? cores / 3 : 1 ))

if ! command -v idf.py > /dev/null; then
    echo "ESP-IDF is not active in this shell: source ~/.espressif/tools/activate_idf_v6.1.1.sh"
    exit 1
fi

#
#   build <name> <project directory> <settings files>
#
build() {
    local output="$builddir/$1"
    mkdir -p "$output"
    {
        idf.py -C "$2" -B "$output" -D SDKCONFIG="$output/sdkconfig" -D SDKCONFIG_DEFAULTS="$3" reconfigure
        cmake --build "$output" -j "$jobs"
        idf.py -C "$2" -B "$output" -D SDKCONFIG="$output/sdkconfig" -D SDKCONFIG_DEFAULTS="$3" merge-bin -o "$output/merged.bin"
    } > "$builddir/$1.log" 2>&1
}

mkdir -p "$builddir"
build Station "$repository/Source" "$repository/Source/sdkconfig.defaults" &
station=$!
build Replay "$repository/Source" "$repository/Source/sdkconfig.defaults;$runnerdir/sdkconfig.replay" &
replay=$!
build Simulator "$repository/Tests/Simulator" "$repository/Tests/Simulator/sdkconfig.defaults;$repository/Tests/Simulator/sdkconfig.emulator" &
simulator=$!

status=0
wait "$station" || { echo "The station build failed: see $builddir/Station.log"; status=1; }
wait "$replay" || { echo "The replay build failed: see $builddir/Replay.log"; status=1; }
wait "$simulator" || { echo "The simulator build failed: see $builddir/Simulator.log"; status=1; }
[ "$status" -eq 0 ] && echo "Built Station, Replay and Simulator in $builddir"
exit "$status"
