#!/usr/bin/env python3
"""
Turn the ESP-IDF compile database into one that clang-tidy can read.

ESP-IDF writes compile_commands.json for the riscv32-esp-elf GCC compiler.  clang-tidy parses
each file with clang, which cannot use those commands as they are:

  - some options are GCC only (-fstrict-volatile-bitfields, -mtune=esp-base and others);
  - the toolchain's @.../toolchain/cxxflags file selects picolibc with -specs, which clang
    cannot read, so clang would not find the picolibc and libstdc++ headers;
  - clang has to be told the target.

The cxxflags file is expanded in place, less -specs and -mtune.  The header directories are
the ones GCC itself searches (asked for with -v), less GCC's own builtin headers, which clang
replaces with its own.

Only C++ files under Source/main and Source/components are kept: the project's own code.

Based on the Meadow-ESP32 script of the same name, which does the same for Xtensa.

Usage:
    make_database.py --root PROJECT --output DIRECTORY INPUT

Only the Python standard library is needed.
"""

import argparse
import json
import os
import shlex
import subprocess
import sys

#
#   Options that clang does not understand, or that change what it reports.  Matched as
#   prefixes, so -Werror covers -Werror=... too.
#
GCC_ONLY_OPTIONS = (
    '-fstrict-volatile-bitfields',
    '-fno-tree-switch-conversion',
    '-fno-shrink-wrap',
    '-fzero-init-padding-bits',
    '-fno-malloc-dce',
    '-mtune',
    '-specs',
    '-Werror',
)

#
#   The project's own code, relative to the project root.
#
PROJECT_DIRECTORIES = ('Source/main', 'Source/components')


def ExpandResponseFiles(arguments):
    """
    Replace each @file argument with the arguments the file holds.
    """
    expanded = []
    for argument in arguments:
        if argument.startswith('@') and os.path.isfile(argument[1:]):
            with open(argument[1:]) as responseFile:
                expanded += shlex.split(responseFile.read())
        else:
            expanded.append(argument)
    return expanded


def SystemIncludeDirectories(compiler, flags):
    """
    Ask GCC, with the toolchain flags, which directories it searches for <...> headers.

    GCC's own builtin header directories (lib/gcc/<target>/<version>/include and
    include-fixed) are left out, as clang has its own versions of those headers.
    """
    command = [compiler] + flags + ['-x', 'c++', '-E', '-v', os.devnull]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    lines = result.stderr.splitlines()
    try:
        start = lines.index('#include <...> search starts here:') + 1
        end = lines.index('End of search list.')
    except ValueError:
        sys.exit(f'make_database.py: could not read the include search list from {compiler}:\n{result.stderr}')
    directories = []
    for line in lines[start:end]:
        directory = os.path.realpath(line.strip())
        if (os.sep + 'lib' + os.sep + 'gcc' + os.sep) in directory:
            continue
        directories.append(directory)
    return directories


def IsProjectSource(fileName, root):
    """
    True when fileName is a C++ source of ours.
    """
    path = os.path.realpath(fileName)
    if not path.endswith('.cpp'):
        return False
    return any(path.startswith(os.path.join(root, directory) + os.sep) for directory in PROJECT_DIRECTORIES)


def Main():
    """
    Read the input database and write the rewritten one.
    """
    parser = argparse.ArgumentParser(description='Make a compile database clang-tidy can read from an ESP-IDF one.')
    parser.add_argument('--root', required=True, help='Project root.')
    parser.add_argument('--output', required=True, help='Directory to write compile_commands.json into.')
    parser.add_argument('input', help='ESP-IDF compile_commands.json.')
    options = parser.parse_args()

    root = os.path.realpath(options.root)
    with open(options.input) as inputFile:
        entries = json.load(inputFile)

    toolchainArguments = None
    result = []
    for entry in entries:
        if not IsProjectSource(entry['file'], root):
            continue
        arguments = ExpandResponseFiles(shlex.split(entry['command']))
        compiler = arguments[0]
        kept = [argument for argument in arguments[1:] if not argument.startswith(GCC_ONLY_OPTIONS)]
        if toolchainArguments is None:
            #
            #   The toolchain flags are the same for every file, so GCC is asked once.  -march
            #   chooses the multilib, and with it the libstdc++ configuration headers; -specs
            #   adds the picolibc headers.
            #
            toolchainFlags = [argument for argument in arguments[1:] if argument.startswith(('-march=', '-mabi=', '-specs'))]
            includes = SystemIncludeDirectories(compiler, toolchainFlags)
            toolchainArguments = ['--target=riscv32-esp-elf', '-nostdlibinc', '-Wno-unknown-warning-option']
            for directory in includes:
                toolchainArguments += ['-isystem', directory]
        entry['command'] = shlex.join(['clang++'] + toolchainArguments + kept)
        result.append(entry)

    if not result:
        sys.exit(f'make_database.py: no project sources in {options.input}')
    os.makedirs(options.output, exist_ok=True)
    outputPath = os.path.join(options.output, 'compile_commands.json')
    with open(outputPath, 'w') as outputFile:
        json.dump(result, outputFile, indent=1)
    print(f'{len(result)} source files in {outputPath}')


if __name__ == '__main__':
    Main()
