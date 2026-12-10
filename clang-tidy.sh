#!/bin/bash
#
#   clang-tidy.sh -- run clang-tidy over the firmware's C++ sources and list what it finds.
#
#   Needs ESP-IDF 6.1.1 activated in the shell (source ~/.espressif/tools/activate_idf_v6.1.1.sh):
#   clang-tidy and run-clang-tidy come from its esp-clang package, and the helper scripts in
#   tools/clang-tidy use its Python.
#
#   clang-tidy reads the compile commands of a build, so build (or ./build.sh --configure)
#   first.  The database clang-tidy reads is made from Source/build/compile_commands.json in
#   Source/build/clang-tidy-database, and remade whenever the build has changed it.  A warning
#   is given when the build database looks out of date: a source file it does not list, or a
#   CMakeLists.txt, sdkconfig.defaults or idf_component.yml changed since the build wrote it.
#
#   The checks are in .clang-tidy.  Based on the Meadow-ESP32 script of the same name.
#
#   Run ./clang-tidy.sh --help for the options.
#

scriptdir="$( cd "$(dirname "$0")" ; pwd -P )"
sourcedir="$scriptdir/Source"
builddir="$sourcedir/build"

CHECKS=
OUTPUT=
SUMMARY=false
FIX=false
FAIL=false
REMAKE_DATABASE=false
JOBS=8
FILES=
HELP=false

for i in "$@"; do
    case $i in
        -c=*|--checks=*)
            CHECKS="${i#*=}"
            ;;
        -o=*|--output=*)
            OUTPUT="${i#*=}"
            ;;
        -s|--summary)
            SUMMARY=true
            ;;
        --fix)
            FIX=true
            ;;
        --fail)
            FAIL=true
            ;;
        -d|--database)
            REMAKE_DATABASE=true
            ;;
        -j=*|--jobs=*)
            JOBS="${i#*=}"
            ;;
        -h|--help)
            HELP=true
            ;;
        -*)
            echo "Unknown command line option ($i)."
            echo "Run $0 --help for information on valid options."
            exit 1
            ;;
        *)
            if [ -n "$FILES" ]; then
                echo "Only one file pattern can be given; use a regular expression such as '(main|board_toughc5)/'."
                exit 1
            fi
            FILES="$i"
            ;;
    esac
done

if $HELP; then
    echo "$0: Run clang-tidy and list the issues it finds."
    echo ""
    echo "Usage: clang-tidy.sh [options] [FILES]"
    echo ""
    echo "FILES is a regular expression matched against the full path of each source file,"
    echo "for example 'board_toughc5/' or 'main/main\\.cpp'.  Quote it.  Without it, every"
    echo "source in Source/main and Source/components is checked.  Headers are checked"
    echo "through the sources that include them."
    echo ""
    echo "Options:"
    echo "-c=LIST | --checks=LIST  Checks to run, in clang-tidy form, in place of those in .clang-tidy:"
    echo "                         '-*,readability-*,-readability-magic-numbers'"
    echo "-o=FILE | --output=FILE  Write the issue list to FILE instead of the terminal"
    echo "-s | --summary           Also print how many issues each check and each file has"
    echo "--fix                    Apply the fixes clang-tidy offers.  Review them, and run the checks"
    echo "                         again: one fix can make another possible"
    echo "--fail                   Exit with status 1 if there are any issues or compiler errors, for CI"
    echo "-d | --database          Remake the clang-tidy compile database even if it looks current"
    echo "-j=N | --jobs=N          Number of files to check at once (default $JOBS)"
    echo "-h | --help              Display this message"
    echo ""
    echo "Examples:"
    echo "  ./clang-tidy.sh --summary"
    echo "  ./clang-tidy.sh --checks='-*,modernize-use-nodiscard' 'board_toughc5/'"
    echo "  ./clang-tidy.sh --checks='-*,modernize-use-nodiscard' --fix"
    echo ""
    exit 0
fi

if ! command -v run-clang-tidy > /dev/null || ! command -v clang-tidy > /dev/null; then
    echo "clang-tidy is not on the path.  Activate ESP-IDF first:"
    echo "  source ~/.espressif/tools/activate_idf_v6.1.1.sh"
    echo "If it is still missing, install esp-clang:"
    echo "  python \"\$IDF_PATH/tools/idf_tools.py\" install esp-clang"
    exit 1
fi

#
#   Make the database clang-tidy reads from the build's one.
#
INPUT=$builddir/compile_commands.json
DATABASE_DIR=$builddir/clang-tidy-database
DATABASE=$DATABASE_DIR/compile_commands.json
MAKE_DATABASE=$scriptdir/tools/clang-tidy/make_database.py

if [ ! -f "$INPUT" ]; then
    echo "No build to read compile commands from.  Build or configure first:"
    echo "  ./build.sh --configure"
    exit 1
fi
if [ ! -f "$DATABASE" ] || [ "$INPUT" -nt "$DATABASE" ] || [ "$MAKE_DATABASE" -nt "$DATABASE" ]; then
    REMAKE_DATABASE=true
fi
if $REMAKE_DATABASE; then
    python3 "$MAKE_DATABASE" --root "$scriptdir" --output "$DATABASE_DIR" "$INPUT" || exit 1
fi

#
#   The build database is only rewritten when CMake runs, so it goes out of date when the
#   build files change or a source is added.  Warn about either; the check is a warning only,
#   as switching branches also makes files newer.  Only tracked files are compared (sdkconfig
#   itself is written by the build).
#
STALE_FILES=$(cd "$scriptdir" && git ls-files -- 'Source/*CMakeLists.txt' 'Source/*sdkconfig*' 'Source/*idf_component.yml' 2> /dev/null \
    | while IFS= read -r file; do
        if [ "$file" -nt "$INPUT" ]; then
            echo "$file"
        fi
    done | sort -u)

MISSING_SOURCES=$(cd "$scriptdir" && find Source/main Source/components -type f -name '*.cpp' 2> /dev/null \
    | python3 -c '
import json, os, sys
root = sys.argv[1]
listed = set(os.path.realpath(e["file"]) for e in json.load(open(sys.argv[2])))
for line in sys.stdin:
    path = line.strip()
    if os.path.realpath(os.path.join(root, path)) not in listed:
        print(path)
' "$scriptdir" "$DATABASE" | sort)

#
#   Print a heading and up to ten entries of a newline separated list, if it is not empty.
#
PrintList()
{
    if [ -n "$2" ]; then
        echo "$1"
        echo "$2" | head -10 | sed 's/^/  /'
        local count
        count=$(echo "$2" | wc -l)
        if [ "$count" -gt 10 ]; then
            echo "  ... and $(( count - 10 )) more"
        fi
    fi
}

if [ -n "$STALE_FILES" ] || [ -n "$MISSING_SOURCES" ]; then
    echo "Warning: the build compile database may be out of date."
    PrintList "Changed since the last build:" "$STALE_FILES"
    PrintList "Sources the build does not list, so not checked:" "$MISSING_SOURCES"
    echo "Build again, or run ./build.sh --configure, if the results look wrong."
    echo ""
fi

#
#   Run clang-tidy.  The log is kept in a scratch directory and the issues picked out of it.
#
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT

PROJECT_SOURCES="^$sourcedir/(main|components)/"
if [ -z "$FILES" ]; then
    FILES="$PROJECT_SOURCES"
fi

TIDY_OPTIONS=(-p "$DATABASE_DIR" -quiet -j "$JOBS" -header-filter="$PROJECT_SOURCES")
if [ -n "$CHECKS" ]; then
    TIDY_OPTIONS+=(-checks="$CHECKS")
fi
if $FIX; then
    TIDY_OPTIONS+=(-export-fixes "$WORK_DIR/fixes.yaml")
fi

echo "Running clang-tidy on the files matching $FILES"
#
#   run-clang-tidy fails when any file has a compiler error; those are reported below, so
#   its exit status is not needed.
#
run-clang-tidy "${TIDY_OPTIONS[@]}" "$FILES" > "$WORK_DIR/log.txt" 2>&1
grep -m1 '^Running clang-tidy for' "$WORK_DIR/log.txt"
FILE_COUNT=$(grep -m1 -oE '^Running clang-tidy for [0-9]+' "$WORK_DIR/log.txt" | grep -oE '[0-9]+$')

#
#   One line per issue, relative to the project, ordered by file, line and column.
#
grep -E ': (warning|error): ' "$WORK_DIR/log.txt" \
    | sed "s|^$scriptdir/||" \
    | sort -u \
    | sort -t: -k1,1 -k2,2n -k3,3n > "$WORK_DIR/issues.txt"

ISSUE_COUNT=$(grep -c ': warning: ' "$WORK_DIR/issues.txt")
ERROR_COUNT=$(grep -c ': error: ' "$WORK_DIR/issues.txt")

if [ -n "$OUTPUT" ]; then
    cp "$WORK_DIR/issues.txt" "$OUTPUT"
    echo "$ISSUE_COUNT issues written to $OUTPUT"
else
    cat "$WORK_DIR/issues.txt"
    echo "$ISSUE_COUNT issues"
fi

if [ "$ERROR_COUNT" -gt 0 ]; then
    echo ""
    echo "$ERROR_COUNT compiler errors: clang could not parse some files, so their issues are missing."
    echo "If the build is current, try --database to remake the compile database."
fi

if $SUMMARY && [ "$ISSUE_COUNT" -gt 0 ]; then
    echo ""
    echo "Issues by check:"
    grep ': warning: ' "$WORK_DIR/issues.txt" | grep -oE '\[[a-z0-9.,-]+\]$' | sort | uniq -c | sort -rn
    echo ""
    echo "Issues by file:"
    grep ': warning: ' "$WORK_DIR/issues.txt" | cut -d: -f1 | sort | uniq -c | sort -rn
fi

if $FIX; then
    echo ""
    if [ -s "$WORK_DIR/fixes.yaml" ]; then
        python3 "$scriptdir/tools/clang-tidy/apply_fixes.py" "$WORK_DIR/fixes.yaml" || exit 1
        echo "Review the changes, check them with run-checks.sh and run clang-tidy.sh again."
    else
        echo "No fixes to apply."
    fi
fi

#
#   For CI: any issue fails the run, and so does a compiler error, as the issues in a file
#   clang could not parse are missing from the list.  So does a run that checked no files,
#   which would otherwise pass with nothing found.
#
if $FAIL; then
    if [ "${FILE_COUNT:-0}" -eq 0 ]; then
        echo "No files were checked."
        exit 1
    fi
    if [ "$ISSUE_COUNT" -gt 0 ] || [ "$ERROR_COUNT" -gt 0 ]; then
        exit 1
    fi
fi
exit 0
