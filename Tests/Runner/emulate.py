#!/usr/bin/env python3
#
#   emulate.py -- run the weather station and the sensor simulator together in esp-emu, and check
#   that the station reads what the simulator was told to report.
#
#       station firmware  --I2C-->  this script  --UART1-->  simulator firmware
#       (esp-emu)                   (the bridge)             (esp-emu)
#
#   esp-emu does not emulate an I2C target, so the bridge carries each transaction.  It also
#   stands in for the ToughC5's own chips, as plain registers, and passes on the M5PM1's external
#   power bit as the sensors' supply.  Both firmwares are real; the station is the unmodified
#   self-test, reset once for each set of conditions.
#
#   Not covered: I2C timing and electrical behaviour, the software I2C target, and deep sleep
#   (esp-emu 1.6 does not emulate it on the ESP32-C5).
#
#   Usage (from the repository root, with ESP-IDF activated; only the standard library is used):
#
#       Tests/Runner/build_emulated.sh
#       Tests/Runner/emulate.py
#       Tests/Runner/emulate.py --rows 50
#
#   Logs go to Tests/Runner/Results/.  Exits with 1 if any check fails.
#
import argparse
import csv
import os
import queue
import re
import shutil
import socket
import subprocess
import sys
import threading
import time

import cosim

RUNNER = os.path.dirname(os.path.abspath(__file__))
READINGS = os.path.join(RUNNER, '..', 'Data', 'readings.csv')
BUILD = os.path.join(RUNNER, 'Build')
RESULTS = os.path.join(RUNNER, 'Results')

SDA, SCL = 2, 3                             # Board.hpp
TSL2591, SHT31, ADS1115, BME280 = 0x29, 0x44, 0x48, 0x77
TOUCH, RTC, IO_EXPANDER, POWER_MANAGER = 0x2E, 0x32, 0x4F, 0x6E

PWR_CFG = 0x06                              # M5PM1 register, and its external power bit.
BOOST_EN = 0x08

SELF_TEST_TIMEOUT = 60.0                    # Seconds of real time.
SELF_TEST_CHECKS = 8                        # PASS or FAIL lines in a complete self-test.

#   Conditions the CSV does not reach.
EXTREMES = [
    {'temperature': -20.0, 'humidity': 98.0, 'pressure': 950.0, 'light': 0.0, 'uv': 0.0, 'vane': 0.212},
    {'temperature': 45.0, 'humidity': 5.0, 'pressure': 1045.0, 'light': 80000.0, 'uv': 12.0, 'vane': 3.046},
]


class RunnerError(Exception):
    """The run could not be carried out."""


def crc8(data):
    crc = 0xFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x31) & 0xFF if crc & 0x80 else crc << 1
    return crc


def free_port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


def connect(port, timeout=10.0):
    deadline = time.monotonic() + timeout
    while True:
        try:
            connection = socket.create_connection(('127.0.0.1', port))
            connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            return connection
        except ConnectionRefusedError:
            if time.monotonic() > deadline:
                raise RunnerError('esp-emu did not open its port') from None
            time.sleep(0.02)


class Emulator:
    """One esp-emu process, with its clock held by the runner.

    Its console and messages go to a log file and, line by line, to a queue.  bus holds the
    cosim.Chip arguments for the I2C devices to answer for; chip, any others."""

    def __init__(self, name, *options, bus=(), **chip):
        firmware = os.path.join(BUILD, name, 'merged.bin')
        if not os.path.exists(firmware):
            raise RunnerError(f'{firmware} does not exist: run Tests/Runner/build_emulated.sh first')
        self.lines = queue.Queue()
        self.failure = None
        port = free_port()
        self._log = open(os.path.join(RESULTS, f'{name}.log'), 'w', encoding='utf-8')
        environment = dict(os.environ, ESP_EMU_DISABLE_AUTOUPDATES='1', NO_COLOR='1')
        self._process = subprocess.Popen(['esp-emu', '--chip', 'esp32c5', '--firmware', firmware,
                                          '--cosim-tcp', f'127.0.0.1:{port}', *options], env=environment,
                                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self._reader = threading.Thread(target=self._read, daemon=True)
        self._reader.start()
        try:
            self._chip = cosim.Chip(port, *bus, **chip)
        except BaseException:
            self._stop_process()
            raise
        self._clock = threading.Thread(target=self._run_chip, daemon=True)
        self._clock.start()

    def set_quantum(self, nanoseconds):
        """Longer steps run faster, but the chip answers its sockets only between steps."""
        self._chip.quantum_ns = nanoseconds

    def drive(self, pin, level, time_ns):
        self._chip.drive(pin, level, time_ns)

    @property
    def lateness_ns(self):
        return self._chip.lateness_ns

    def _run_chip(self):
        try:
            self._chip.run()
        except (RunnerError, OSError, cosim.CosimError) as error:
            self.failure = error
            self.lines.put(None)

    def _read(self):
        for data in self._process.stdout:
            line = data.decode('utf-8', 'replace').rstrip()
            self._log.write(line + '\n')
            self._log.flush()
            self.lines.put(line)
        self.lines.put(None)

    def stop(self):
        self._stop_process()
        self._clock.join(5)
        self._chip.close()

    def _stop_process(self):
        self._process.terminate()
        try:
            self._process.wait(5)
        except subprocess.TimeoutExpired:
            self._process.kill()
            self._process.wait()
        self._reader.join(5)
        self._log.close()


class Simulator:
    """The simulator firmware's console and its transaction link."""

    def __init__(self, **chip):
        console, link = free_port(), free_port()
        self._emulator = Emulator('Simulator', '--uart-tcp', f'127.0.0.1:{console}', '--uart1-tcp', f'127.0.0.1:{link}', **chip)
        try:
            self._console = connect(console)
            self._console.settimeout(1.0)
            self._link = connect(link)
            self._link.settimeout(10.0)
            self._received = b''
            self._wait_until_ready()
        except BaseException:
            self._emulator.stop()
            raise

    def _wait_until_ready(self):
        """Output from before the console connected is lost, so ask until there is an answer."""
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            self._console.sendall(b'status\n')
            try:
                self._reply()
                break
            except TimeoutError:
                continue
        else:
            raise RunnerError('the simulator firmware did not start')
        #   Drop the answers to any repeated questions.
        try:
            while True:
                self._reply()
        except TimeoutError:
            pass

    def _reply(self):
        while True:
            while b'\n' in self._received:
                line, self._received = self._received.split(b'\n', 1)
                text = line.decode('utf-8', 'replace').strip()
                if text.startswith(('OK', 'ERR')):
                    return text
            data = self._console.recv(4096)
            if not data:
                raise RunnerError('the simulator stopped')
            self._received += data

    def command(self, text):
        self._console.sendall(text.encode() + b'\n')
        try:
            reply = self._reply()
        except TimeoutError:
            raise RunnerError(f'the simulator did not answer "{text}"') from None
        if not reply.startswith('OK'):
            raise RunnerError(f'"{text}": {reply}')
        return reply

    def set_quantum(self, nanoseconds):
        self._emulator.set_quantum(nanoseconds)

    def transact(self, powered, address, written, read_length, time_us):
        """One I2C transaction with a simulated sensor; None for a NACK."""
        body = bytes([(1 if powered else 0) | 2, address, read_length]) + time_us.to_bytes(8, 'little') + written
        self._link.sendall(bytes([0xA5, len(body)]) + body + bytes([crc8(body)]))
        start, length = self._link.recv(2, socket.MSG_WAITALL)
        reply = self._link.recv(length + 1, socket.MSG_WAITALL)
        if start != 0x5A or len(reply) != length + 1 or crc8(reply[:-1]) != reply[-1]:
            raise RunnerError('bad reply on the simulator link')
        return reply[1:-1] if reply[0] else None

    def stop(self):
        self._emulator.stop()
        self._console.close()
        self._link.close()


class Registers:
    """An on-board chip as plain registers: enough for its driver to start."""

    def __init__(self, values):
        self.values = values
        self._pointer = 0

    def transact(self, written, read_length):
        if written:
            self._pointer = written[0]
            for value in written[1:]:
                self.values[self._pointer] = value
                self._pointer = (self._pointer + 1) & 0xFF
        data = bytes(self.values.get((self._pointer + index) & 0xFF, 0) for index in range(read_length))
        self._pointer = (self._pointer + read_length) & 0xFF
        return data


class Station:
    """The station firmware, with its I2C bus bridged to the simulator."""

    def __init__(self, simulator, firmware='Station', *options, **chip):
        self._simulator = simulator
        self._sensors = (TSL2591, SHT31, ADS1115, BME280)
        self._power_manager = Registers({0x00: 0x50, 0x03: 0x41, 0x22: 4000 & 0xFF, 0x23: 4000 >> 8, 0x24: 5000 & 0xFF, 0x25: 5000 >> 8})
        self._on_board = {TOUCH: Registers({}), RTC: Registers({}), IO_EXPANDER: Registers({0x02: 0x41}), POWER_MANAGER: self._power_manager}
        self._last_us = self._offset_us = 0
        self.transactions = 0
        control_port = free_port()
        self._emulator = Emulator(firmware, '--control-tcp', f'127.0.0.1:{control_port}', *options, bus=((*self._sensors, *self._on_board), SDA, SCL, self._answer), **chip)
        try:
            self._control = connect(control_port)
            self._control.settimeout(10.0)
            self._replies = self._control.makefile('rb')
        except BaseException:
            self._emulator.stop()
            raise

    def _answer(self, address, written, read_length, time_us):
        #   The emulator's clock starts again at each reset; the sensors' must not.
        if time_us + self._offset_us < self._last_us:
            self._offset_us = self._last_us
        self._last_us = time_us + self._offset_us
        if address in self._on_board:
            return self._on_board[address].transact(written, read_length)
        self.transactions += 1
        powered = bool(self._power_manager.values.get(PWR_CFG, 0) & BOOST_EN)
        return self._simulator.transact(powered, address, written, read_length, self._last_us)

    def reset(self):
        while not self._emulator.lines.empty():
            self._emulator.lines.get()
        self._control.sendall(b'reset\n')
        reply = self._replies.readline()
        if not reply.startswith(b'ok'):
            raise RunnerError(f'station reset: {reply.decode("utf-8", "replace").strip()}')

    def self_test(self):
        """The self-test's output, up to its last check."""
        output, deadline = [], time.monotonic() + SELF_TEST_TIMEOUT
        while True:
            try:
                line = self._emulator.lines.get(timeout=max(0.0, deadline - time.monotonic()))
            except queue.Empty:
                raise RunnerError(self._emulator.failure or 'the self-test did not finish') from None
            if line is None:
                raise RunnerError(self._emulator.failure or 'the station emulator stopped')
            output.append(line)
            if re.search(r'(PASS|FAIL): external power off|FAIL: (board initialisation|external power on)', line):
                return output

    def stop(self):
        self._emulator.stop()
        self._replies.close()
        self._control.close()


def conditions(rows):
    """Rows spread evenly over the CSV, then the extremes, as simulator settings."""
    with open(READINGS, newline='', encoding='utf-8') as file:
        readings = list(csv.DictReader(file))
    chosen = [readings[index * (len(readings) - 1) // max(rows - 1, 1)] for index in range(rows)]
    result = []
    for number, row in enumerate(chosen):
        result.append((row['timestamp'], {
            'temperature': float(row['temperature_c']), 'humidity': float(row['humidity_percent']), 'pressure': float(row['pressure_mbar']),
            'light': float(row['light_lux']), 'uv': (0.5 * number) % 15.0, 'vane': 0.3 + (0.2 * number) % 3.0,
        }))
    return result + [(f'extreme {number + 1}', values) for number, values in enumerate(EXTREMES)]


#   What the self-test prints, the signal behind it and how close it must be: half of the last
#   digit printed, plus the sensor's own resolution.
def expected(values):
    lux = values['light']
    return [
        ('SHT31 temperature', r'SHT3x at 0x44: (\S+) C', values['temperature'], 0.007),
        ('SHT31 humidity', r'SHT3x at 0x44: \S+ C, (\S+) %RH', values['humidity'], 0.052),
        ('BME280 temperature', r'BME280 at 0x77: (\S+) C', values['temperature'], 0.011),
        ('BME280 pressure', r'BME280 at 0x77: \S+ C, (\S+) hPa', values['pressure'], 0.007),
        ('BME280 humidity', r'BME280 at 0x77: .* hPa, (\S+) %RH', values['humidity'], 0.07),
        ('TSL2591 light', r'TSL2591 at 0x29: (\S+) lux', lux, max(0.15, lux * 0.001)),
        ('ADS1115 vane', r'A0 = \S+ \((\S+) V', values['vane'], 0.0007),
        ('ADS1115 UV', r'ML8511 UV about (\S+) mW', values['uv'], 0.007),
        ('ADS1115 3V3', r'A2 = \S+ \((\S+) V', 3.3, 0.0007),
    ]


def check(name, values, output):
    """Compare one self-test with its conditions and return the number of failures."""
    text = '\n'.join(output)
    failures = 0
    results = re.findall(r'(PASS|FAIL): (.*)', text)
    for result, what in results:
        if result == 'FAIL':
            print(f'  FAIL  self-test: {what}')
            failures += 1
    if len(results) != SELF_TEST_CHECKS:
        print(f'  FAIL  the self-test made {len(results)} checks, not {SELF_TEST_CHECKS}')
        failures += 1
    for what, pattern, wanted, tolerance in expected(values):
        match = re.search(pattern, text)
        got = float(match.group(1)) if match else None
        if got is None or not abs(got - wanted) <= tolerance:
            print(f'  FAIL  {what}: station read {got}, simulator was set to {wanted:g}')
            failures += 1
    print(f'{"FAIL" if failures else "PASS"}  {name}: ' + ', '.join(f'{key} {value:g}' for key, value in values.items()))
    return failures


def main():
    parser = argparse.ArgumentParser(description='Run the station and the sensor simulator together in esp-emu.')
    parser.add_argument('--rows', type=int, default=10, help='rows of readings.csv to use, spread over the file (default 10)')
    args = parser.parse_args()
    if args.rows < 1:
        parser.error('--rows must be at least 1')
    if shutil.which('esp-emu') is None:
        sys.exit('esp-emu is not on the path')

    os.makedirs(RESULTS, exist_ok=True)
    simulator = station = None
    failures, started = 0, time.monotonic()
    runs = conditions(args.rows)
    try:
        simulator = Simulator()
        for name, values in runs:
            for signal, value in values.items():
                simulator.command(f'set {signal} {value:g}')
            if station is None:
                station = Station(simulator)
            else:
                station.reset()
            failures += check(name, values, station.self_test())
        print(f'Simulator: {simulator.command("status")}')
        print(f'{len(runs)} self-tests, {station.transactions} sensor transactions, {failures} failures, {time.monotonic() - started:.0f} s')
    except (RunnerError, cosim.CosimError, OSError) as error:
        print(f'ERROR: {error}  (logs in {os.path.relpath(RESULTS)})')
        failures += 1
    finally:
        if station:
            station.stop()
        if simulator:
            simulator.stop()
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
