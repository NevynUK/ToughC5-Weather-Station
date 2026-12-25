#!/usr/bin/env python3
#
#   emulate_replay.py -- play part of a scenario to the station's sensor replay test in esp-emu,
#   and check every reading it prints.
#
#       readings.csv --> scenario.py --> simulator firmware --I2C, wind and rain--> station firmware --> JSON
#
#   Both firmwares are real.  The runner bridges the I2C bus, as emulate.py does, and puts each
#   edge of the simulator's wind and rain pins on the station's, keeping the two chips' clocks in
#   step.  The contacts bounce, so the station's debounce is tested too.
#
#   Usage (from the repository root, after Tests/Runner/build_emulated.sh):
#
#       Tests/Runner/emulate_replay.py
#       Tests/Runner/emulate_replay.py --seconds 1800 --interval 30 --seed 3
#
#   The station's console and the readings are kept in Tests/Runner/Results/.  Exits with 1 if
#   any check fails.
#
import argparse
import bisect
import json
import os
import shutil
import sys
import time

import cosim
import emulate
import emulate_pulses
import scenario

#   The pins are the same on both boards (each project's Kconfig.projbuild).
WIND_PIN, RAIN_PIN = emulate_pulses.WIND_PIN, emulate_pulses.RAIN_PIN
SECOND = 1000000000                         # In ns.
MAX_LATENESS_NS = 10000                     # The emulator sets a pin at its next tick, so always a little late.
WIND_TOLERANCE = 1.5                        # Pulses: one in progress, and rounding.
TIP_MARGIN = 0.05                           # Seconds: a tip this close to a reading may fall either side.


class ReplayStation(emulate.Station):
    """The station running the sensor replay test."""

    def __init__(self, simulator, lockstep):
        self._lockstep = lockstep
        self._received = b''
        port = emulate.free_port()
        super().__init__(simulator, 'Replay', '--uart-tcp', f'127.0.0.1:{port}', drives=(WIND_PIN, RAIN_PIN), pace=lockstep.pace_station)
        self._console = None
        self._log = open(os.path.join(emulate.RESULTS, 'Replay-console.log'), 'w', encoding='utf-8')
        try:
            #   Open contacts, until the simulator closes them.  With the clocks held, so that
            #   the time asked for has not passed.
            lockstep.run_until(lockstep.simulator_ns)
            for pin in (WIND_PIN, RAIN_PIN):
                self.edge(pin, True, lockstep.simulator_ns + 5 * cosim.QUANTUM_NS)
            lockstep.run_until(None)
            self._console = emulate.connect(port)
            self._wait_until_ready()
        except BaseException:
            self.stop()
            raise

    def _answer(self, *transaction):
        with self._lockstep:
            return super()._answer(*transaction)

    def edge(self, pin, level, time_ns):
        """An edge of the simulator's pins, at its time on the simulator's clock."""
        self._emulator.drive(pin, level, max(0, time_ns - self._lockstep.offset_ns))

    @property
    def lateness_ns(self):
        return self._emulator.lateness_ns

    def send(self, text):
        self._console.sendall(text.encode() + b'\n')

    def line(self, prefix, timeout):
        """The next console line that starts with prefix, without it."""
        deadline = time.monotonic() + timeout
        while True:
            while b'\n' in self._received:
                data, self._received = self._received.split(b'\n', 1)
                text = data.decode('utf-8', 'replace').rstrip()
                self._log.write(text + '\n')
                if text.startswith(prefix):
                    return text[len(prefix):]
            self._console.settimeout(max(0.01, deadline - time.monotonic()))
            data = self._console.recv(4096)
            if not data:
                raise emulate.RunnerError('the station stopped')
            self._received += data

    def _wait_until_ready(self):
        """Output from before the console connected is lost, so ask."""
        for _ in range(40):
            self.send('ping')
            try:
                self.line('REPLAY ready', 0.5)
                return
            except TimeoutError:
                continue
        raise emulate.RunnerError('the replay test did not start')

    def stop(self):
        super().stop()
        if self._console:
            self._console.close()
        self._log.close()


class Bench:
    """Both chips, their clocks in step."""

    def __init__(self):
        self.lockstep, self.simulator, self.station = cosim.Lockstep(), None, None
        try:
            self.simulator = emulate.Simulator(watch=(WIND_PIN, RAIN_PIN), edges=self._edge, pace=self.lockstep.pace_simulator)
            self.simulator.command('reset')
            self.station = ReplayStation(self.simulator, self.lockstep)
        except BaseException:
            self.stop()
            raise

    def _edge(self, pin, level, time_ns):
        if self.station:
            self.station.edge(pin, level, time_ns)

    def command(self, text):
        with self.lockstep:
            return self.simulator.command(text)

    def stop(self):
        self.lockstep.close()
        for part in (self.station, self.simulator):
            if part:
                part.stop()


class Expected:
    """What the station should count, from the scenario alone.  Times are playing time."""

    def __init__(self, wind, tips):
        self._tips = tips
        self._pulses = [0.0]
        for speed in wind:
            self._pulses.append(self._pulses[-1] + speed / scenario.KMH_PER_HZ)

    def pulses(self, at):
        at = min(max(at, 0.0), len(self._pulses) - 1.0)
        second = min(int(at), len(self._pulses) - 2)
        return self._pulses[second] + (self._pulses[second + 1] - self._pulses[second]) * (at - second)

    def tips(self, at):
        """The fewest and the most tips that may have been counted."""
        return bisect.bisect_right(self._tips, at - TIP_MARGIN), bisect.bisect_right(self._tips, at + TIP_MARGIN)

    def gust(self, start, end):
        """The lowest and highest gust, km/h, over the possible times of the station's 1 s samples."""
        window = scenario.GUST_WINDOW
        peaks = []
        for phase in range(20):
            at, peak = start + phase / 20, 0.0
            while at <= end:
                peak = max(peak, self.pulses(at) - self.pulses(at - window))
                at += 1
            peaks.append(peak * scenario.KMH_PER_HZ / window)
        return min(peaks), max(peaks)


def conditions(reading):
    return {'temperature': reading.temperature, 'humidity': reading.humidity, 'pressure': reading.pressure,
            'light': reading.light, 'uv': reading.uv, 'vane': reading.vane_volts}


def check_sensors(got, reading):
    """The faults in one reading's sensor values.  Tolerances are the sensors' resolutions."""
    wanted = [
        ('sht31_temperature', reading.temperature, 0.003), ('sht31_humidity', reading.humidity, 0.002),
        ('bme280_temperature', reading.temperature, 0.011), ('bme280_pressure', reading.pressure, 0.003), ('bme280_humidity', reading.humidity, 0.02),
        ('light', reading.light, max(0.15, reading.light * 0.001)), ('uv', reading.uv, 0.007), ('vane_volts', reading.vane_volts, 0.0002), ('supply_volts', scenario.SUPPLY_VOLTS, 0.0002),
    ]
    faults = [f'{name}: read {got.get(name)}, wanted {value:g}' for name, value, tolerance in wanted
              if got.get(name) is None or not abs(got[name] - value) <= tolerance]
    faults += [f'{name}: {error}' for name, error in got['errors'].items()]
    if got.get('vane_volts') is not None:
        position = min(range(16), key=lambda index: abs(scenario.vane_volts(index) - got['vane_volts']))
        if position != reading.vane:
            faults.append(f'vane: position {position}, wanted {reading.vane}')
    return faults


def check_counts(got, last, expected, at, last_at):
    """The faults in the wind and rain between two readings."""
    faults = []
    pulses, wanted = got['wind_pulses'], expected.pulses(at)
    if abs(pulses - wanted) > WIND_TOLERANCE:
        faults.append(f'wind_pulses: {pulses}, wanted {wanted:.1f}')
    fewest, most = expected.tips(at)
    if not fewest <= got['rain_tips'] <= most:
        faults.append(f'rain_tips: {got["rain_tips"]}, wanted {fewest} to {most}')
    kmh_per_pulse = scenario.KMH_PER_HZ / (at - last_at)
    speed = (wanted - expected.pulses(last_at)) * kmh_per_pulse
    if abs(got['wind_kmh'] - speed) > WIND_TOLERANCE * kmh_per_pulse:
        faults.append(f'wind_kmh: {got["wind_kmh"]}, wanted {speed:.2f}')
    low, high = expected.gust(last_at, at)
    margin = WIND_TOLERANCE * scenario.KMH_PER_HZ / scenario.GUST_WINDOW
    if not low - margin <= got['gust_kmh'] <= high + margin:
        faults.append(f'gust_kmh: {got["gust_kmh"]}, wanted {low:.1f} to {high:.1f}')
    rain = (got['rain_tips'] - last['rain_tips']) * scenario.MM_PER_TIP
    if abs(got['rain_mm'] - rain) > 0.0002:
        faults.append(f'rain_mm: {got["rain_mm"]}, wanted {rain:.4f}')
    return faults


def play(bench, made, start, seconds, interval, output):
    """Play part of the scenario; the number of readings with a fault, and the last reading."""
    wind = made.wind[start:start + seconds]
    tips = [tip - start for tip in made.tips if start <= tip < start + seconds]
    expected = Expected(wind, tips)
    data_times = [reading.data_time for reading in made.readings]
    lockstep, station = bench.lockstep, bench.station

    def read_at(playing, reading):
        for signal, value in conditions(reading).items():
            bench.command(f'set {signal} {value:.5f}')
        station.send('read')
        lockstep.run_until(origin + int((playing + interval) * SECOND))
        got = json.loads(station.line('READING ', 5.0))
        output.write(json.dumps(got) + '\n')
        return got, (got['time_us'] * 1000 + lockstep.offset_ns - origin) / SECOND

    #   Hold the clocks, upload, and take a first reading to count from.
    bench.command('bounce 3 300')
    lockstep.run_until(lockstep.simulator_ns)
    emulate_pulses.upload(bench, wind, tips)
    origin = lockstep.simulator_ns
    base, _ = read_at(0, made.readings[0])
    if base['wind_pulses'] or base['rain_tips']:
        raise emulate.RunnerError(f'the station counted before the track started: {base["wind_pulses"]} pulses, {base["rain_tips"]} tips')
    bench.command('track play')
    origin = lockstep.simulator_ns
    last, last_at, failures = base, (base['time_us'] * 1000 + lockstep.offset_ns - origin) / SECOND, 0
    lockstep.run_until(origin + interval * SECOND)
    for playing in range(interval, seconds + 1, interval):
        #   The row in force at this point of the data.
        row = max(0, bisect.bisect_right(data_times, (start + playing) * made.speed_up) - 1)
        reading = made.readings[row]
        got, at = read_at(playing, reading)
        faults = check_sensors(got, reading) + check_counts(got, last, expected, at, last_at)
        for fault in faults:
            print(f'  FAIL  {playing} s: {fault}')
        failures += bool(faults)
        last, last_at = got, at
    print(f'{last["wind_pulses"]} wind pulses, {expected.pulses(last_at):.1f} expected; {last["rain_tips"]} tips, {len(tips)} expected')
    return failures


def main():
    parser = argparse.ArgumentParser(description="Play a scenario to the station's sensor replay test in esp-emu.")
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--speed-up', type=float, default=60.0, help='of the readings (default 60); the wind always runs at its true rate')
    parser.add_argument('--seconds', type=int, default=300, help='length to play (default 300)')
    parser.add_argument('--interval', type=int, default=10, help='seconds between readings (default 10, at least 4)')
    args = parser.parse_args()
    if shutil.which('esp-emu') is None:
        sys.exit('esp-emu is not on the path')
    if args.interval < 4 or args.seconds < args.interval:
        parser.error('--interval must be at least 4, and --seconds no less than it')
    made = scenario.make(args.seed, args.speed_up)
    if args.seconds > made.duration:
        parser.error(f'--seconds must be no more than {made.duration}')
    start = max(range(0, made.duration - args.seconds + 1, 10), key=lambda second: made.tips_between(second, second + args.seconds))

    os.makedirs(emulate.RESULTS, exist_ok=True)
    bench, failures, started = None, 0, time.monotonic()
    try:
        bench = Bench()
        with open(os.path.join(emulate.RESULTS, 'replay.jsonl'), 'w', encoding='utf-8') as output:
            failures = play(bench, made, start, args.seconds, args.interval, output)
        if bench.station.lateness_ns > MAX_LATENESS_NS:
            print(f'  FAIL  an edge reached the station {bench.station.lateness_ns / 1000:.1f} us late')
            failures += 1
        print(f'{args.seconds // args.interval} readings of {args.seconds} s, {failures} failures, {time.monotonic() - started:.0f} s')
    except (emulate.RunnerError, cosim.CosimError, OSError, ValueError) as error:
        print(f'ERROR: {error!r}  (logs in {os.path.relpath(emulate.RESULTS)})')
        failures += 1
    finally:
        if bench:
            bench.stop()
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
