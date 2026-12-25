#!/usr/bin/env python3
#
#   scenario.py -- turn readings.csv into a complete scenario for the sensor simulator, adding the
#   signals it does not have: wind speed with gusts, wind direction, rain and UV.
#
#   Two clocks are used (Documentation/TestRunner.md section 7):
#     - data time, the CSV's own, which the slow signals follow;
#     - playing time, which is data time divided by the speed-up.
#   The wind is made in playing time, because an anemometer's pulse rate is the wind speed: a 3 s
#   gust must last 3 s whatever the speed-up.  Rain keeps its number of tips.
#
#   The same seed and options always give the same scenario.
#
#   Usage (from the repository root; only --plot needs the packages in Tests/requirements.txt):
#
#       Tests/Runner/scenario.py --speed-up 60
#       Tests/.venv/bin/python Tests/Runner/scenario.py --speed-up 60 --plot
#
#   Writes readings.csv (one row a reading), wind.csv (one row a second), rain.csv (tip times)
#   and expected.json to Tests/Runner/Results/Scenario/.
#
import argparse
import bisect
import csv
import datetime
import json
import math
import os
import random
from dataclasses import dataclass

RUNNER = os.path.dirname(os.path.abspath(__file__))
READINGS = os.path.join(RUNNER, '..', 'Data', 'readings.csv')
OUTPUT = os.path.join(RUNNER, 'Results', 'Scenario')

KMH_PER_HZ = 2.4                    # Anemometer (Plan.md section 4.2).
MM_PER_TIP = 0.2794                 # Rain gauge.
MIN_TIP_INTERVAL = 0.2              # Seconds of playing time; the simulator will not go faster.
MAX_WIND_KMH = 120.0
CUPS_START_KMH = 2.0                # Below this the anemometer does not turn.
GUST_WINDOW = 3                     # Seconds; the usual definition of a gust.

SUPPLY_VOLTS = 3.3
VANE_PULL_UP_OHMS = 10000.0
#   SparkFun wind vane: the resistance at each of the 16 positions, clockwise from north.
VANE_OHMS = [33000, 6570, 8200, 891, 1000, 688, 2200, 1410, 3900, 3140, 16000, 14120, 120000, 42120, 64900, 21880]
VANE_STEP = 360.0 / len(VANE_OHMS)


@dataclass
class Reading:
    """The slow signals at one CSV row."""
    data_time: float                # Seconds from the first row.
    timestamp: str
    temperature: float
    humidity: float
    pressure: float
    light: float
    uv: float = 0.0                 # mW/cm2
    vane: int = 0                   # Position, 0 to 15 clockwise from north.

    @property
    def vane_volts(self):
        return vane_volts(self.vane)


@dataclass
class Scenario:
    """Everything the simulator needs, and what the station should make of it."""
    seed: int
    speed_up: float
    readings: list
    wind: list                      # km/h for each second of playing time, to 0.01.
    tips: list                      # Seconds of playing time.
    gusts: list                     # (start, peak factor) of each gust made.

    @property
    def duration(self):
        """Seconds of playing time."""
        return len(self.wind)

    def pulses(self, start=0, end=None):
        """Anemometer pulses expected between two seconds of playing time."""
        return sum(self.wind[start:end]) / KMH_PER_HZ

    def tips_between(self, start, end):
        return bisect.bisect_left(self.tips, end) - bisect.bisect_left(self.tips, start)

    def gust(self, start=0, end=None):
        """The highest 3 s mean."""
        wind = self.wind[start:end]
        if len(wind) < GUST_WINDOW:
            return sum(wind) / len(wind) if wind else 0.0
        return max(sum(wind[index:index + GUST_WINDOW]) for index in range(len(wind) - GUST_WINDOW + 1)) / GUST_WINDOW

    def expected(self):
        return {
            'seed': self.seed, 'speed_up': self.speed_up, 'playing_seconds': self.duration, 'readings': len(self.readings),
            'wind_mean_kmh': round(sum(self.wind) / len(self.wind), 3), 'wind_gust_kmh': round(self.gust(), 3), 'wind_pulses': round(self.pulses(), 1),
            'calm_seconds': sum(1 for speed in self.wind if speed == 0), 'gusts': len(self.gusts),
            'rain_tips': len(self.tips), 'rain_mm': round(len(self.tips) * MM_PER_TIP, 3),
        }


def vane_volts(position):
    ohms = VANE_OHMS[position]
    return SUPPLY_VOLTS * ohms / (ohms + VANE_PULL_UP_OHMS)


def load_readings(path=READINGS):
    with open(path, newline='', encoding='utf-8') as file:
        rows = list(csv.DictReader(file))
    times = [datetime.datetime.fromisoformat(row['timestamp']) for row in rows]
    return [Reading((time - times[0]).total_seconds(), row['timestamp'], float(row['temperature_c']), float(row['humidity_percent']),
                    float(row['pressure_mbar']), float(row['light_lux'])) for time, row in zip(times, rows)]


def _stream(seed, name):
    """A random stream of its own for each signal, so changing one does not change the rest."""
    return random.Random(f'{seed}/{name}')


def _mean_wind(seed, data_seconds):
    """The slowly changing mean wind, km/h, at one value a minute of data time."""
    stream = _stream(seed, 'mean wind')
    minutes = int(data_seconds // 60) + 2
    phase = stream.uniform(0, 2 * math.pi)
    drift, means = 0.0, []
    for minute in range(minutes):
        drift = 0.98 * drift + stream.gauss(0, 1.0)
        means.append(max(0.0, 14.0 + 9.0 * math.sin(2 * math.pi * minute / 420 + phase) + drift))
    #   A few calms, in which the anemometer stops.
    for _ in range(max(1, minutes // 300)):
        start = stream.randrange(minutes)
        for minute in range(start, min(minutes, start + stream.randint(5, 20))):
            means[minute] = 0.0
    return means


def _interpolate(values, position):
    index = min(int(position), len(values) - 2)
    part = min(position - index, 1.0)
    return values[index] * (1 - part) + values[index + 1] * part


def _make_gusts(seed, seconds, per_hour):
    """The gust factor less one for each second, and the gusts as (start, factor)."""
    stream = _stream(seed, 'gusts')
    extra, gusts = [0.0] * seconds, []
    start = stream.expovariate(per_hour / 3600)
    while start < seconds:
        factor = stream.uniform(1.3, 2.0)
        rise, hold, fall = stream.uniform(1, 3), stream.uniform(3, 10), stream.uniform(2, 6)
        gusts.append((round(start, 1), round(factor, 2)))
        for second in range(int(start), min(seconds, int(start + rise + hold + fall) + 1)):
            age = second - start
            if age < rise:
                shape = max(0.0, age / rise)
            elif age < rise + hold:
                shape = 1.0
            else:
                shape = max(0.0, 1 - (age - rise - hold) / fall)
            extra[second] = max(extra[second], (factor - 1) * shape)
        start += rise + hold + fall + stream.expovariate(per_hour / 3600)
    return extra, gusts


def _make_wind(seed, means, seconds, speed_up, gusts_per_hour):
    stream = _stream(seed, 'turbulence')
    extra, gusts = _make_gusts(seed, seconds, gusts_per_hour)
    turbulence, wind = 0.0, []
    for second in range(seconds):
        turbulence = 0.88 * turbulence + stream.gauss(0, 0.057)      # Settles at about 12 %.
        speed = _interpolate(means, second * speed_up / 60) * max(0.0, 1 + turbulence) * (1 + extra[second])
        wind.append(0.0 if speed < CUPS_START_KMH else round(min(speed, MAX_WIND_KMH), 2))
    return wind, gusts


def _make_directions(seed, readings, means):
    """The vane swings less as the wind rises, and keeps its position in a calm."""
    stream = _stream(seed, 'direction')
    heading, swing, position = stream.uniform(0, 360), 0.0, 0
    for index, reading in enumerate(readings):
        speed = _interpolate(means, reading.data_time / 60)
        step = reading.data_time - readings[index - 1].data_time if index else 0.0
        heading += stream.gauss(0, 0.25) * math.sqrt(step)
        swing = 0.6 * swing + stream.gauss(0, 60 / (3 + speed))
        if speed >= CUPS_START_KMH or index == 0:
            position = int(round(((heading + swing) % 360) / VANE_STEP)) % len(VANE_OHMS)
        reading.vane = position


def _make_rain(seed, data_seconds, speed_up, showers):
    """Tip times in playing time.  Each shower's rate rises and falls as half a sine wave."""
    stream = _stream(seed, 'rain')
    amounts = []
    for _ in range(showers):
        length = stream.uniform(600, 5400)
        amounts.append((stream.uniform(0, max(0.0, data_seconds - length)), length, stream.uniform(2, 25)))
    water, data_times = 0.0, []
    for second in range(int(data_seconds)):
        water += sum(peak / 3600 * math.sin(math.pi * (second - start) / length) for start, length, peak in amounts if start <= second < start + length)
        if water >= MM_PER_TIP:
            water -= MM_PER_TIP
            data_times.append(second)
    tips = []
    for data_time in data_times:
        time = data_time / speed_up
        if tips:
            time = max(time, tips[-1] + MIN_TIP_INTERVAL)
        tips.append(round(time, 3))
    return tips


def _make_uv(readings):
    """A clear winter's day: up to 1 mW/cm2 at noon, between 08:00 and 16:00."""
    for reading in readings:
        time = datetime.datetime.fromisoformat(reading.timestamp)
        hour = time.hour + time.minute / 60 + time.second / 3600
        reading.uv = round(max(0.0, math.sin(math.pi * (hour - 8) / 8)), 3) if 8 <= hour <= 16 else 0.0


def make(seed=1, speed_up=1.0, gusts_per_hour=30.0, showers=3, readings=None):
    if speed_up < 1:
        raise ValueError('the speed-up must be at least 1')
    readings = readings if readings is not None else load_readings()
    data_seconds = readings[-1].data_time
    seconds = max(1, math.ceil(data_seconds / speed_up))
    means = _mean_wind(seed, data_seconds)
    wind, gusts = _make_wind(seed, means, seconds, speed_up, gusts_per_hour)
    _make_directions(seed, readings, means)
    _make_uv(readings)
    tips = _make_rain(seed, data_seconds, speed_up, showers)
    return Scenario(seed, speed_up, readings, wind, tips, gusts)


def save(scenario, directory):
    os.makedirs(directory, exist_ok=True)

    def table(name, header, rows):
        with open(os.path.join(directory, name), 'w', newline='', encoding='utf-8') as file:
            writer = csv.writer(file)
            writer.writerow(header)
            writer.writerows(rows)

    table('readings.csv', ['data_time_s', 'timestamp', 'temperature_c', 'humidity_percent', 'pressure_hpa', 'light_lux', 'uv_mw_cm2', 'vane_position', 'vane_degrees', 'vane_volts'],
          ((r.data_time, r.timestamp, r.temperature, r.humidity, r.pressure, r.light, r.uv, r.vane, r.vane * VANE_STEP, f'{r.vane_volts:.4f}') for r in scenario.readings))
    table('wind.csv', ['playing_time_s', 'wind_kmh'], enumerate(scenario.wind))
    table('rain.csv', ['playing_time_s'], ([tip] for tip in scenario.tips))
    with open(os.path.join(directory, 'expected.json'), 'w', encoding='utf-8') as file:
        json.dump(scenario.expected(), file, indent=2)
        file.write('\n')


def plot(scenario, path):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt

    figure, axes = plt.subplots(4, 1, figsize=(12, 11), constrained_layout=True)
    minutes = [second / 60 for second in range(scenario.duration)]
    axes[0].plot(minutes, scenario.wind, linewidth=0.5)
    axes[0].set(title='Wind speed', ylabel='km/h', xlabel='Playing time, minutes')
    window = min(600, scenario.duration)
    first = max(range(0, scenario.duration - window + 1, 60), key=lambda start: scenario.gust(start, start + window))
    axes[1].plot(range(first, first + window), scenario.wind[first:first + window], linewidth=0.9)
    axes[1].set(title='Wind speed: the ten minutes with the strongest gust', ylabel='km/h', xlabel='Playing time, s')
    hours = [reading.data_time / 3600 for reading in scenario.readings]
    axes[2].plot(hours, [reading.vane * VANE_STEP for reading in scenario.readings], '.', markersize=1.5)
    axes[2].set(title='Wind direction', ylabel='degrees', xlabel='Data time, hours', ylim=(-10, 360), yticks=range(0, 361, 90))
    axes[3].step([0, *(tip / 60 for tip in scenario.tips), scenario.duration / 60], [count * MM_PER_TIP for count in (*range(len(scenario.tips) + 1), len(scenario.tips))], where='post')
    axes[3].set(title='Rain, total', ylabel='mm', xlabel='Playing time, minutes')
    figure.savefig(path, dpi=110)
    plt.close(figure)


def main():
    parser = argparse.ArgumentParser(description='Make a scenario for the sensor simulator from readings.csv.')
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--speed-up', type=float, default=1.0, help='play the data this many times faster (default 1)')
    parser.add_argument('--gusts-per-hour', type=float, default=30.0, help='of playing time (default 30)')
    parser.add_argument('--showers', type=int, default=3)
    parser.add_argument('--output', default=OUTPUT)
    parser.add_argument('--plot', action='store_true', help='also draw scenario.png (needs matplotlib)')
    args = parser.parse_args()
    if args.speed_up < 1 or args.gusts_per_hour <= 0 or args.showers < 0:
        parser.error('--speed-up must be at least 1, --gusts-per-hour above 0 and --showers not negative')
    scenario = make(args.seed, args.speed_up, args.gusts_per_hour, args.showers)
    save(scenario, args.output)
    if args.plot:
        plot(scenario, os.path.join(args.output, 'scenario.png'))
    for name, value in scenario.expected().items():
        print(f'{name:18} {value}')
    print(f'Written to {os.path.relpath(args.output)}')


if __name__ == '__main__':
    main()
