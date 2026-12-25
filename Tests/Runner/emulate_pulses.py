#!/usr/bin/env python3
#
#   emulate_pulses.py -- run the sensor simulator in esp-emu, play it ten minutes of a scenario's
#   wind and rain, and time the edges on its anemometer and rain gauge pins.
#
#   The station is not needed: its pulse counters do not exist yet (Plan.md Phase 2).
#
#   Usage (from the repository root, after Tests/Runner/build_emulated.sh):
#
#       Tests/Runner/emulate_pulses.py
#       Tests/Runner/emulate_pulses.py --seconds 1800 --seed 3
#
#   Exits with 1 if any check fails.
#
import argparse
import os
import re
import shutil
import sys
import time

import cosim
import emulate
import scenario

WIND_PIN, RAIN_PIN = 4, 5                   # Kconfig.projbuild
VALUES_PER_LINE = 60                        # Keeps a command within the console's 512 characters.
QUANTUM_NS = 20000000                       # 20 ms steps: nothing is waiting for an answer.
WIND_TOLERANCE = 1.5                        # Pulses, at any time: one in progress, and rounding.
TIP_TOLERANCE = 0.015                       # Seconds.


class Pins:
    """Every edge of the two pins: (seconds, closed)."""

    def __init__(self):
        self.edges = {WIND_PIN: [], RAIN_PIN: []}

    def edge(self, pin, level, time_ns):
        edges = self.edges[pin]
        closed = not level                  # A closed reed switch pulls the pin low.
        if (edges[-1][1] if edges else False) != closed:
            edges.append((time_ns / 1e9, closed))

    def closures(self, pin, after=0.0):
        return [time for time, closed in self.edges[pin] if closed and time >= after]


class Report:
    def __init__(self):
        self.failures = 0

    def check(self, passed, what):
        print(f'{"PASS" if passed else "FAIL"}  {what}')
        self.failures += not passed


def status(simulator):
    return dict(re.findall(r'(\w+)=(\S+)', simulator.command('status')))


def upload(simulator, wind, tips):
    simulator.command('track clear')
    speeds = [round(speed * 100) for speed in wind]
    times = [round(tip * 1000) for tip in tips]
    for name, values in (('wind', speeds), ('rain', times)):
        for index in range(0, len(values), VALUES_PER_LINE):
            simulator.command(f'track {name} ' + ' '.join(map(str, values[index:index + VALUES_PER_LINE])))
    state = status(simulator)
    if int(state['track_seconds']) != len(speeds) or int(state['track_tips']) != len(times):
        raise emulate.RunnerError(f'the simulator holds {state["track_seconds"]} s and {state["track_tips"]} tips, not {len(speeds)} and {len(times)}')


def wait_for_track(simulator):
    deadline = time.monotonic() + 120.0
    while time.monotonic() < deadline:
        if status(simulator)['playing'] == 'no':
            return
        time.sleep(0.1)
    raise emulate.RunnerError('the track did not finish')


def play_track(simulator, pins, report, made, start, seconds):
    """Play part of a scenario and compare every pulse with it."""
    wind = made.wind[start:start + seconds]
    tips = [tip - start for tip in made.tips if start <= tip < start + seconds]
    upload(simulator, wind, tips)
    before = {pin: len(pins.edges[pin]) for pin in pins.edges}
    counted = status(simulator)
    simulator.set_quantum(QUANTUM_NS)
    simulator.command('track play')
    wait_for_track(simulator)
    simulator.set_quantum(cosim.QUANTUM_NS)
    simulator.command('status')

    #   A tip marks the start of the track: the first is at a known time.
    rain = [edge for edge, closed in pins.edges[RAIN_PIN][before[RAIN_PIN]:] if closed]
    turns = [edge for edge, closed in pins.edges[WIND_PIN][before[WIND_PIN]:] if closed]
    report.check(len(rain) == len(tips), f'rain: {len(rain)} tips, expected {len(tips)}')
    if not rain or len(rain) != len(tips):
        return
    origin = rain[0] - tips[0]
    worst = max(abs(got - origin - wanted) for got, wanted in zip(rain, tips))
    report.check(worst <= TIP_TOLERANCE, f'rain: tips within {worst * 1000:.1f} ms of their times')

    total, count, worst = 0.0, 0, 0.0
    for second, speed in enumerate(wind):
        total += speed / scenario.KMH_PER_HZ
        while count < len(turns) and turns[count] < origin + second + 1:
            count += 1
        worst = max(worst, abs(count - total))
    report.check(worst <= WIND_TOLERANCE, f'wind: {len(turns)} pulses, expected {total:.1f}; never more than {worst:.2f} out in {seconds} s')

    #   The gust a station would report, from the pulses in each 3 s.
    counts = [0] * seconds
    for turn in turns:
        counts[min(seconds - 1, max(0, int(turn - origin)))] += 1
    window = scenario.GUST_WINDOW
    gust = max(sum(counts[index:index + window]) for index in range(seconds - window + 1)) * scenario.KMH_PER_HZ / window
    wanted = max(sum(wind[index:index + window]) for index in range(seconds - window + 1)) / window
    report.check(abs(gust - wanted) <= 1.5 * scenario.KMH_PER_HZ / window, f'gust: {gust:.1f} km/h from the pulses, expected {wanted:.1f}')

    state = status(simulator)
    report.check(int(state['wind_pulses']) - int(counted['wind_pulses']) == len(turns) and int(state['tips']) - int(counted['tips']) == len(rain),
                 "the simulator's own counts agree with the pins")


def check_bounce(simulator, pins, report):
    simulator.command('reset')
    simulator.command('bounce 4 500')
    first = len(pins.edges[RAIN_PIN])
    simulator.command('tips 3 250')
    simulator.set_quantum(QUANTUM_NS)
    time.sleep(0.5)
    simulator.set_quantum(cosim.QUANTUM_NS)
    simulator.command('status')
    edges = pins.edges[RAIN_PIN][first:]
    report.check(len(edges) == 3 * 10, f'bounce: {len(edges)} edges for 3 tips with 4 bounces, expected 30')
    if len(edges) == 30:
        steps = [(later[0] - earlier[0]) * 1e6 for tip in range(3) for earlier, later in zip(edges[tip * 10:tip * 10 + 9], edges[tip * 10 + 1:tip * 10 + 9])]
        report.check(max(abs(step - 500) for step in steps) <= 20, f'bounce: {min(steps):.0f} to {max(steps):.0f} us between changes, expected 500')
        gap = edges[10][0] - edges[0][0]
        report.check(abs(gap - 0.25) < 0.0001, f'tips: {gap * 1000:.2f} ms apart, expected 250')
    simulator.command('reset')


def main():
    parser = argparse.ArgumentParser(description="Check the sensor simulator's wind and rain pulses in esp-emu.")
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--speed-up', type=float, default=10.0, help='of the scenario (default 10); the wind pulses always run at their true rate')
    parser.add_argument('--seconds', type=int, default=600, help='length to play (default 600)')
    args = parser.parse_args()
    if shutil.which('esp-emu') is None:
        sys.exit('esp-emu is not on the path')

    made = scenario.make(args.seed, args.speed_up)
    if not scenario.GUST_WINDOW <= args.seconds <= made.duration:
        parser.error(f'--seconds must be from {scenario.GUST_WINDOW} to {made.duration}')
    #   The part with the most rain.
    start = max(range(0, made.duration - args.seconds + 1, 30), key=lambda second: made.tips_between(second, second + args.seconds))
    os.makedirs(emulate.RESULTS, exist_ok=True)

    pins, report, simulator, started = Pins(), Report(), None, time.monotonic()
    try:
        simulator = emulate.Simulator(watch=(WIND_PIN, RAIN_PIN), edges=pins.edge)
        check_bounce(simulator, pins, report)
        play_track(simulator, pins, report, made, start, args.seconds)
    except (emulate.RunnerError, cosim.CosimError, OSError) as error:
        print(f'ERROR: {error}')
        report.failures += 1
    finally:
        if simulator:
            simulator.stop()
    print(f'{report.failures} failures, {time.monotonic() - started:.0f} s')
    sys.exit(1 if report.failures else 0)


if __name__ == '__main__':
    main()
