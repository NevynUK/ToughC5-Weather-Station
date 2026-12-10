#!/usr/bin/env python3
#
#   capture.py -- record the weather station's supply current with a Joulescope and work out
#   the sleep current and the energy of each wake (Plan.md Phase 0 spike R3).
#
#   The Joulescope (JS110 or later) sits in series with the board's supply.  The script
#   streams current and voltage at a reduced sampling rate for a set time, optionally logs the
#   firmware's UART console alongside, then:
#     - finds each wake (current above a threshold),
#     - reports the charge, energy, duration and peak of each wake,
#     - reports the sleep current between wakes,
#     - estimates the average current and battery life for the measured cycle,
#     - saves the samples, the UART log, a summary and plots in the output directory.
#
#   Usage (from the repository root, with the virtual environment set up as in README.md):
#
#       Tests/.venv/bin/python Tests/Power/capture.py --duration 180 --serial /dev/cu.usbserial-XXXX
#
#   Run with --help for the options.  analyse.py re-runs the analysis on a saved capture.
#
#   Based on read_by_callback.py from pyjoulescope_examples.
#
import argparse
import datetime
import os
import signal
import sys
import threading
import time

import numpy as np

from joulescope import scan_require_one

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analysis  # noqa: E402


def get_parser():
    p = argparse.ArgumentParser(description='Record the weather station supply current with a Joulescope.')
    p.add_argument('--duration', '-d', type=float, default=180.0, help='Capture time in seconds (default 180).')
    p.add_argument('--sampling-frequency', '-f', type=int, default=10000,
                   help='Samples per second after the Joulescope\'s own down-sampling (default 10000).')
    p.add_argument('--serial', '-s', help='Serial port of the firmware console to log alongside, for example /dev/cu.usbserial-XXXX.')
    p.add_argument('--baud', type=int, default=115200, help='Console baud rate (default 115200).')
    p.add_argument('--output', '-o', help='Output directory (default Tests/Power/Captures/<date-time>).')
    p.add_argument('--wake-threshold', type=float,
                   help='Current in amps above which the board counts as awake (default: chosen from the capture).')
    p.add_argument('--battery-mah', type=float, default=analysis.BATTERY_MAH, help=f'Battery capacity for the life estimate (default {analysis.BATTERY_MAH}).')
    p.add_argument('--no-plot', action='store_true', help='Do not save the plots.')
    return p


class StreamProcess:
    """Receive the streaming samples into a preallocated buffer (from read_by_callback.py)."""

    def __init__(self, duration, sampling_frequency):
        samples = int(round(duration * sampling_frequency))
        self.chunk_size = 10000
        self._buffer = np.empty((samples, 2), dtype=np.float32)
        self._buffer[:] = 0.0  # Force the memory to be allocated now.
        self.idx = None         # The next sample id to process.
        self.idx_offset = None  # The first sample id: the device's ids do not restart.
        self.first_sample_time = None

    def __str__(self):
        return 'StreamProcess'

    @property
    def data(self):
        if self.idx is None:
            return self._buffer[:0, :]
        return self._buffer[:self.idx - self.idx_offset, :]

    def stream_notify(self, stream_buffer):
        #   Runs on the USB thread: keep it quick or samples are dropped.
        start_id, end_id = stream_buffer.sample_id_range
        if self.idx_offset is None:
            self.idx_offset = start_id
            self.idx = start_id
            self.first_sample_time = time.monotonic()
        while True:
            chunk_size = min(self.chunk_size, end_id - self.idx, len(self._buffer) + self.idx_offset - self.idx)
            if chunk_size <= 0:
                break
            idx_next = self.idx + chunk_size
            data = stream_buffer.samples_get(self.idx, idx_next, fields=['current', 'voltage'])
            buf_start, buf_end = self.idx - self.idx_offset, idx_next - self.idx_offset
            self._buffer[buf_start:buf_end, 0] = data['signals']['current']['value']
            self._buffer[buf_start:buf_end, 1] = data['signals']['voltage']['value']
            self.idx = idx_next
        return (self.idx - self.idx_offset) >= len(self._buffer)


class SerialLogger(threading.Thread):
    """Log the firmware console with host times, so lines can be matched to the current trace."""

    def __init__(self, port, baud, path):
        super().__init__(daemon=True)
        import serial  # Only needed with --serial.
        self._serial = serial.Serial(port, baud, timeout=0.2)
        self._file = open(path, 'w', encoding='utf-8')
        self._stop = threading.Event()
        self.t0 = None  # Host time of the first Joulescope sample; set by the caller.
        self.lines = 0

    def _stamp(self):
        now = time.monotonic()
        return now - self.t0 if self.t0 is not None else float('nan')

    def run(self):
        line = b''
        line_start = None  # When the first byte of the current line arrived.
        while not self._stop.is_set():
            data = self._serial.read(4096)
            if not data:
                continue
            now = self._stamp()
            parts = data.split(b'\n')
            for index, part in enumerate(parts):
                if line_start is None:
                    line_start = now
                line += part
                if index < len(parts) - 1:  # A newline followed this part.
                    self._write(line_start, line)
                    line = b''
                    line_start = None
            if not line:
                line_start = None

    def _write(self, stamp, byte_line):
        text = byte_line.decode(errors='replace').rstrip('\r')
        self._file.write(f'[{stamp:9.3f}] {text}\n')
        self._file.flush()
        self.lines += 1

    def stop(self):
        self._stop.set()
        self.join(timeout=2)
        self._serial.close()
        self._file.close()


def run():
    args = get_parser().parse_args()
    here = os.path.dirname(os.path.abspath(__file__))
    output = args.output or os.path.join(here, 'Captures', datetime.datetime.now().strftime('%Y%m%d-%H%M%S'))
    os.makedirs(output, exist_ok=True)

    quit_event = threading.Event()
    stop_message = None

    def on_stop(event=0, message=''):
        nonlocal stop_message
        if event:  # For example, the Joulescope was unplugged.
            stop_message = message
        quit_event.set()

    device = scan_require_one(config='auto')
    logger = SerialLogger(args.serial, args.baud, os.path.join(output, 'uart.log')) if args.serial else None

    signal.signal(signal.SIGINT, lambda *_: on_stop())  # Ctrl-C ends the capture early and keeps the data.

    with device:
        device.parameter_set('sampling_frequency', args.sampling_frequency)
        device.parameter_set('buffer_duration', 2)
        fs = device.sampling_frequency
        stream_process = StreamProcess(args.duration, fs)
        print(f'{device}: capturing {args.duration:.0f} s at {fs} Hz into {output}')
        if logger:
            logger.start()
        device.stream_process_register(stream_process)
        device.start(stop_fn=on_stop, duration=args.duration)
        started = time.monotonic()
        next_report = started + 30
        while not quit_event.wait(0.2):
            if stream_process.first_sample_time is not None and logger and logger.t0 is None:
                logger.t0 = stream_process.first_sample_time
            if time.monotonic() >= next_report:
                next_report += 30
                print(f'  {time.monotonic() - started:6.0f} s', flush=True)
        device.stop()

    if logger:
        logger.stop()
    if stop_message is not None:
        print(f'Capture stopped early: {stop_message}')

    data = stream_process.data
    current = np.ascontiguousarray(data[:, 0])
    voltage = np.ascontiguousarray(data[:, 1])
    np.savez_compressed(os.path.join(output, 'samples.npz'), current=current, voltage=voltage, sampling_frequency=fs)

    result = analysis.analyse(current, voltage, fs, wake_threshold=args.wake_threshold, battery_mah=args.battery_mah)
    report = analysis.report(result, device=str(device), uart_lines=logger.lines if logger else None)
    print(report)
    analysis.save(result, report, output)
    if not args.no_plot:
        analysis.plot(current, fs, result, output)
    print(f'Saved to {output}')
    return 0 if stop_message is None else 1


if __name__ == '__main__':
    sys.exit(run())
