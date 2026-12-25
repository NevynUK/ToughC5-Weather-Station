#!/bin/bash
#
#   run-checks.sh -- check the project's own sources with cppcheck and clang-format.
#
#   Checks every C and C++ source and header of the station (Source/main and
#   Source/components) and of the sensor simulator (main, components and HostTests in
#   Tests/Simulator); the managed components and the build output are third-party or
#   generated, so are left out.
#   Fails if cppcheck finds anything or a file is not formatted to .clang-format.  Use --fix
#   to reformat the files in place instead.
#
#   Needs cppcheck and clang-format on the path.  Activating ESP-IDF puts its esp-clang
#   clang-format first, which is the version CI uses; clang-format versions can format the
#   same code differently.  Based on the Meadow-ESP32 script of the same name.
#
#   Run ./run-checks.sh --help for the options.
#

set -euo pipefail
scriptdir="$( cd "$(dirname "$0")" ; pwd -P )"
sourcedir="$scriptdir/Source"
simulatordir="$scriptdir/Tests/Simulator"

VERBOSE_FLAGS=()
FIX=false
HELP=false

for i in "$@"; do
    case $i in
        -v|--verbose)
            VERBOSE_FLAGS=(--verbose)
            ;;
        --fix)
            FIX=true
            ;;
        -h|--help)
            HELP=true
            ;;
        *)
            echo "Unknown command line option ($i)."
            echo "Run $0 --help for information on valid options."
            exit 1
            ;;
    esac
done

if $HELP; then
    echo "$0: Check the station and simulator sources with cppcheck and clang-format."
    echo ""
    echo "Options:"
    echo "--fix                   Reformat the files with clang-format instead of only checking them"
    echo "-v | --verbose          List each file as clang-format reads it"
    echo "-h | --help             Display this message"
    echo ""
    exit 0
fi

for tool in cppcheck clang-format; do
    if ! command -v "$tool" > /dev/null; then
        echo "$tool is not on the path."
        exit 1
    fi
done

#
#   The project's own code.  Every C and C++ source and header is checked, so a new
#   component or file type is picked up without changing this list.
#
DIRECTORIES=("$sourcedir/main" "$sourcedir/components" "$simulatordir/main" "$simulatordir/components" "$simulatordir/HostTests")
FILES=()
while IFS= read -r -d '' file; do
    FILES+=("$file")
done < <(find "${DIRECTORIES[@]}" -type f \( -name '*.c' -o -name '*.h' -o -name '*.cpp' -o -name '*.hpp' \) -print0 | sort -z)

if [ ${#FILES[@]} -eq 0 ]; then
    echo "No source files found to check."
    exit 1
fi

echo "Running $(cppcheck --version)"
#
#   The include paths let cppcheck follow the project's own headers; ESP-IDF and component
#   headers are not given, so their macros are unknown to it (missingInclude is not reported
#   unless asked for).  unmatchedSuppression keeps an inline suppression from failing the run
#   when a newer cppcheck no longer reports the issue.  useStlAlgorithm is left to clang-tidy's
#   readability-use-anyofallof, which reports the same loops only where the algorithm is
#   clearer; cppcheck also suggests std::find_if for every search loop.
#
INCLUDES=()
while IFS= read -r -d '' directory; do
    INCLUDES+=("-I$directory")
done < <(find "${DIRECTORIES[@]}" -type d -name include -print0)

cppcheck --error-exitcode=1 --quiet --check-level=exhaustive --inline-suppr \
    --enable=warning,style,performance,portability \
    --suppress=unmatchedSuppression --suppress=useStlAlgorithm \
    --language=c++ --std=c++20 \
    "${INCLUDES[@]}" "${FILES[@]}"

echo "Running $(clang-format --version)"
if $FIX; then
    clang-format -i ${VERBOSE_FLAGS[@]+"${VERBOSE_FLAGS[@]}"} "${FILES[@]}"
    echo "Reformatted ${#FILES[@]} files; review the changes."
else
    clang-format --dry-run --Werror ${VERBOSE_FLAGS[@]+"${VERBOSE_FLAGS[@]}"} "${FILES[@]}"
    echo "${#FILES[@]} files checked."
fi
