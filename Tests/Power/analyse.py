#!/usr/bin/env python3
#
#   analyse.py -- re-run the analysis on a capture saved by capture.py, for example with a
#   different wake threshold.
#
#       Tests/.venv/bin/python Tests/Power/analyse.py Tests/Power/Captures/<date-time> [--wake-threshold 0.005]
#
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analysis  # noqa: E402


def run():
    p = argparse.ArgumentParser(description='Analyse a saved weather station current capture.')
    p.add_argument('capture', help='The capture directory (holding samples.npz).')
    p.add_argument('--wake-threshold', type=float, help='Current in amps above which the board counts as awake (default: chosen from the capture).')
    p.add_argument('--battery-mah', type=float, default=analysis.BATTERY_MAH, help=f'Battery capacity for the life estimate (default {analysis.BATTERY_MAH}).')
    p.add_argument('--no-save', action='store_true', help='Print the summary only; do not rewrite the summary and plots.')
    args = p.parse_args()

    samples = np.load(os.path.join(args.capture, 'samples.npz'))
    current, voltage, fs = samples['current'], samples['voltage'], int(samples['sampling_frequency'])
    result = analysis.analyse(current, voltage, fs, wake_threshold=args.wake_threshold, battery_mah=args.battery_mah)
    text = analysis.report(result)
    print(text)
    if not args.no_save:
        analysis.save(result, text, args.capture)
        analysis.plot(current, fs, result, args.capture)
    return 0


if __name__ == '__main__':
    sys.exit(run())
