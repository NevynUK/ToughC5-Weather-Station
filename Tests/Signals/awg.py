#!/usr/bin/env python3
#
#   awg.py -- simulate the anemometer and rain gauge reed switches with the signal generator of
#   a Rigol MSO5000 oscilloscope (MSO5000-AWG option), to test the ULP pulse counters.
#
#   The generator cannot reach a 3.3 V logic high, so it cannot drive an ESP32 pin directly.  Each
#   channel switches an NPN transistor that stands in for the reed switch:
#
#       AWG centre --- 10k ---+--- base        collector --- GPIO (pulled up to 3.3 V)
#                             |
#                           100k               emitter ----- GND --- AWG shield
#                             |
#                            GND   (keeps the transistor off if the output floats)
#
#   AWG high (1 V) = contact closed = GPIO low, AWG 0 V = contact open.
#   The oscilloscope's ground is mains earth.
#
#   Usage (from the repository root, with the packages in Tests/requirements.txt installed):
#
#       Tests/.venv/bin/python Tests/Signals/awg.py wind --kmh 24 --duration 60 --dry-run
#       Tests/.venv/bin/python Tests/Signals/awg.py check --resource 192.168.1.50
#       Tests/.venv/bin/python Tests/Signals/awg.py wind --profile 10:60,60:5,10:60
#       Tests/.venv/bin/python Tests/Signals/awg.py rain --channel 2 --tips 10 --interval 3
#       Tests/.venv/bin/python Tests/Signals/awg.py bounce --hz 10 --bounces 4 --bounce-ms 2
#
#   --dry-run prints the commands without connecting or waiting.  The resource can also be set
#   in the RIGOL_RESOURCE environment variable.  To run both channels together, start one with
#   --leave-on, run the other, then use "off".
#
#   The commands follow the MSO5000 Programming Guide (May 2025).
#
import argparse
import os
import random
import signal
import sys
import time

KMH_PER_HZ = 2.4            # Anemometer: 1 Hz = 2.4 km/h (Plan.md section 4.2).
MM_PER_TIP = 0.2794         # Rain gauge: 1 tip = 0.2794 mm.

#   The output is 0 V for an open contact and 1 V for a closed one, which turns the transistor
#   fully on.  Do not raise it: each time the output is switched, the bare offset (half of the
#   high level) appears for about 45 ms.  At 0.5 V that is too low to turn the transistor on, but
#   at 1.25 V it looks like an extra pulse.  A signal with no offset would go down to -2.5 V,
#   which could damage a pin connected by mistake.  Stepping the DC function spikes at each step.
HIGH_VOLTS = 1.0
OFFSET = HIGH_VOLTS / 2
THRESHOLD_VOLTS = 0.75      # Where the oscilloscope counts: between the bare offset and the high level.
LEVEL_TOLERANCE = 0.05      # Volts allowed between a level and its read-back.
SAFE_AMPLITUDE = 0.02       # The smallest amplitude, used while a waveform is loaded.

MIN_HZ = 0.1                # Generator limit.
MAX_HZ = 1000.0             # Far above any real sensor; catches typing mistakes.

TIMING_ERROR = 0.25         # Seconds that network delays may add to or take from a wind or bounce test.

ARB_POINTS = 16384          # The most points in an arbitrary waveform.
#   The oscilloscope stretches a waveform to fill the amplitude, whatever its values.  The guide
#   does not give the byte order, so both values have equal bytes, which work either way.
ARB_OPEN = 0x0000
ARB_CLOSED = 0x3F3F

MIN_TIP_INTERVAL = 2.0      # Seconds: leaves time to switch the output between two tips.
MAX_TIP_INTERVAL = 1 / MIN_HZ


class AwgError(Exception):
    """A bad argument, or a reply from the oscilloscope that makes it unsafe to go on."""


class VisaLink:
    """The connection to the oscilloscope."""

    dry_run = False

    def __init__(self, resource, verbose=False):
        try:
            import pyvisa  # Not needed for a dry run.
        except ImportError as error:
            raise AwgError('pyvisa is not installed: pip install -r Tests/requirements.txt') from error
        if '::' not in resource:  # A bare address or host name.
            resource = f'TCPIP::{resource}::INSTR'
        self._verbose = verbose
        self._visa_error = pyvisa.errors.Error
        try:
            self._device = pyvisa.ResourceManager('@py').open_resource(resource)
        except Exception as error:  # pyvisa-py raises several unrelated types here.
            raise AwgError(f'cannot connect to {resource}: {error}') from error
        self._device.timeout = 5000
        if resource.upper().endswith('::SOCKET'):  # Other connections mark the end of a reply themselves.
            self._device.read_termination = '\n'
        self._device.write_termination = '\n'

    def _call(self, function, argument):
        try:
            return function(argument)
        except (self._visa_error, OSError) as error:
            raise AwgError(f'lost contact with the oscilloscope: {error}') from error

    def write(self, command):
        if self._verbose:
            print(f'  > {command}')
        self._call(self._device.write, command)

    def write_block(self, header, data):
        if self._verbose:
            print(f'  > {header}<{len(data)} bytes>')
        self._call(self._device.write_raw, header.encode() + data + b'\n')

    def query(self, command):
        reply = self._call(self._device.query, command).strip()
        if self._verbose:
            print(f'  > {command}\n  < {reply}')
        return reply

    def sleep(self, seconds):
        time.sleep(max(0.0, seconds))

    def close(self):
        self._device.close()


class DryRunLink:
    """Print what would be sent.  Queries have no reply, so the checks on them are skipped."""

    dry_run = True

    def write(self, command):
        print(f'  > {command}')

    def write_block(self, header, data):
        print(f'  > {header}<{len(data)} bytes>')

    def query(self, command):
        print(f'  > {command}')
        return None

    def sleep(self, seconds):
        print(f'  . wait {max(0.0, seconds):.3f} s')

    def close(self):
        pass


class Awg:
    """One channel of the generator."""

    def __init__(self, link, channel):
        self.link = link
        self.source = f':SOURce{channel}'
        self.channel = channel

    def prepare(self):
        """Turn the output off and put the channel in a known state."""
        self.off()
        self.link.write('*CLS')
        if self.link.query(':SYSTem:OPTion:STATus? AWG') == '0':
            raise AwgError('the MSO5000-AWG option is not installed')
        self.link.write(f'{self.source}:TYPE NONE')
        self.link.write(f'{self.source}:OUTPut{self.channel}:IMPedance OMEG')

    def levels(self, amplitude, offset):
        #   The offset and amplitude limit each other, so go through a zero offset.
        self.link.write(f'{self.source}:VOLTage:OFFSet 0')
        self.link.write(f'{self.source}:VOLTage {amplitude:g}')
        self.link.write(f'{self.source}:VOLTage:OFFSet {offset:g}')

    def frequency(self, hz):
        self.link.write(f'{self.source}:FREQuency {hz:g}')

    def load(self, hz, closed):
        """Load a waveform given as one bool per point.  It repeats hz times a second."""
        data = b''.join((ARB_CLOSED if point else ARB_OPEN).to_bytes(2, 'little') for point in closed)
        length = str(len(data))
        self.link.write(f'{self.source}:FUNCtion ARBitrary')
        self.levels(SAFE_AMPLITUDE, 0)  # In case loading the waveform turns the output on.
        self.link.write_block(f':TRACe{self.channel}:DATA:DAC16 volatile,END,#{len(length)}{length}', data)
        self.link.query('*OPC?')
        self.off()
        self.frequency(hz)
        self.levels(HIGH_VOLTS, OFFSET)

    def on(self):
        """Turn the output on, once the oscilloscope confirms the levels and reports no error."""
        self._confirm('amplitude', f'{self.source}:VOLTage?', HIGH_VOLTS)
        self._confirm('offset', f'{self.source}:VOLTage:OFFSet?', OFFSET)
        self.check_errors()
        self.link.write(f'{self.source}:OUTPut{self.channel} ON')

    def off(self):
        self.link.write(f'{self.source}:OUTPut{self.channel} OFF')

    def confirm_off(self):
        """Turn the output off and read it back: a write to a lost connection can seem to work."""
        try:
            self.off()
            reply = self.link.query(f'{self.source}:OUTPut{self.channel}?')
            if reply not in (None, '0', 'OFF'):
                raise AwgError(f'the output state reads back as {reply}')
        except AwgError:
            print(f'WARNING: output {self.channel} may still be on', file=sys.stderr)
            raise

    def check_errors(self):
        reply = self.link.query(':SYSTem:ERRor?')
        if reply is not None and reply.split(',')[0].strip() not in ('0', '+0'):
            raise AwgError(f'the oscilloscope reported {reply}')

    def _confirm(self, name, query, expected):
        reply = self.link.query(query)
        if reply is not None and abs(float(reply) - expected) > LEVEL_TOLERANCE:
            raise AwgError(f'{name} is {reply} V, expected {expected:g} V: output left off')


class Expected:
    """What a test should produce: a description, and the count with its tolerance."""

    def __init__(self, text, pulses, tolerance=0):
        self.text = text
        self.pulses = pulses
        self.tolerance = tolerance

    def matches(self, counted):
        return abs(counted - self.pulses) <= self.tolerance


class PulseCounter:
    """Count the pulses with the oscilloscope, for a reference to compare the ULP count with."""

    def __init__(self, link, channel):
        self.link = link
        self.source = f'CHANnel{channel}'

    def start(self):
        for command in (f':{self.source}:DISPlay ON', f':{self.source}:COUPling DC', f':{self.source}:PROBe 1',
                        f':{self.source}:SCALe 0.2', f':{self.source}:OFFSet {-OFFSET:g}',
                        ':TRIGger:MODE EDGE', f':TRIGger:EDGE:SOURce {self.source}',
                        f':TRIGger:EDGE:LEVel {THRESHOLD_VOLTS:g}',
                        f':COUNter:SOURce {self.source}', ':COUNter:MODE TOTalize', ':COUNter:ENABle ON'):
            self.link.write(command)
        #   The counter jumps to a false 128 shortly after it is set up (seen on firmware
        #   00.01.03.03.00), so wait for that to pass before clearing it.
        self.link.query(':COUNter:CURRent?')
        self.link.sleep(2)
        self.link.write(':COUNter:TOTalize:CLEar')
        self.link.sleep(0.5)
        start = self._value()
        if start:
            raise AwgError(f'the counter reads {start} before the test: expected 0')

    def read(self):
        self.link.sleep(0.5)  # Let the last pulses reach the reading.
        return self._value()

    def _value(self):
        reply = self.link.query(':COUNter:CURRent?')
        return None if reply is None else round(float(reply))


def parse_profile(text):
    """Turn 'km/h:seconds,km/h:seconds' into a list of pairs."""
    steps = []
    for step in text.split(','):
        try:
            kmh, seconds = (float(value) for value in step.split(':'))
        except ValueError:
            raise argparse.ArgumentTypeError(f'"{step}" is not km/h:seconds') from None
        if not 0 < seconds < float('inf'):
            raise argparse.ArgumentTypeError(f'"{step}": the time must be above zero')
        steps.append((kmh, seconds))
    return steps


def check_hz(hz):
    if not MIN_HZ <= hz <= MAX_HZ:
        raise AwgError(f'{hz:g} Hz ({hz * KMH_PER_HZ:g} km/h) is outside {MIN_HZ:g} to {MAX_HZ:g} Hz')
    return hz


def contact_waveform(hz, duty, bounces=0, bounce_ms=0.0, seed=1):
    """One contact closure in the middle of the period, as one bool per point.

    It can bounce as it closes and as it opens."""
    window = round(bounce_ms / 1000 * hz * ARB_POINTS) if bounces else 0
    closed_points = max(1, round(ARB_POINTS * duty / 100))
    if bounces and window < 2 * bounces + 1:
        raise AwgError(f'{bounces} bounces do not fit in {bounce_ms:g} ms: at {hz:g} Hz '
                       f'a point lasts {1000 / (hz * ARB_POINTS):.3g} ms')
    if window >= min(closed_points, (ARB_POINTS - closed_points) // 2):
        raise AwgError('the bounce time must be shorter than the closed time and half the open time')

    start = (ARB_POINTS - closed_points) // 2
    end = start + closed_points
    generator = random.Random(seed)
    edges = {start, end}
    for first in (start, end):  # An even number of extra edges ends back in the same state.
        edges.update(generator.sample(range(first + 1, first + window), 2 * bounces) if bounces else ())
    points = []
    closed = False
    for index in range(ARB_POINTS):
        if index in edges:
            closed = not closed
        points.append(closed)
    return points


def run_check(link, _awg, _args):
    identity = link.query('*IDN?')
    option = link.query(':SYSTem:OPTion:STATus? AWG')
    if link.dry_run:
        return 0
    print(f'Oscilloscope: {identity}')
    print(f'AWG option:   {({"1": "installed", "0": "NOT installed"}).get(option, option)}')
    return 1 if option == '0' else 0


def run_off(_link, awg, _args):
    awg.confirm_off()
    return 0


def hold(link, args):
    """Keep the output running for --duration, or until Ctrl-C."""
    if args.duration is not None:
        link.sleep(args.duration)
        return
    print('Running until Ctrl-C')
    while not link.dry_run:
        link.sleep(1)


def run_wind(link, awg, args):
    if args.profile:
        steps = [(check_hz(kmh / KMH_PER_HZ), seconds) for kmh, seconds in args.profile]
    else:
        steps = [(check_hz(args.hz if args.hz is not None else args.kmh / KMH_PER_HZ), args.duration)]

    points = contact_waveform(steps[0][0], args.duty)

    def output(counter):
        awg.load(steps[0][0], points)
        if counter:
            counter.start()
        awg.on()
        for index, (hz, seconds) in enumerate(steps):
            if index:
                awg.frequency(hz)
            print(f'Wind: {hz:g} Hz = {hz * KMH_PER_HZ:g} km/h' + (f' for {seconds:g} s' if seconds else ''))
            if args.profile:
                link.sleep(seconds)
            elif not args.leave_on:
                hold(link, args)
        if all(seconds for _, seconds in steps) and not args.leave_on:
            pulses = sum(hz * seconds for hz, seconds in steps)
            return Expected(f'about {pulses:.0f} pulses', pulses, 1 + TIMING_ERROR * max(hz for hz, _ in steps))
        return None

    return output


def run_rain(link, awg, args):
    if not MIN_TIP_INTERVAL <= args.interval <= MAX_TIP_INTERVAL:
        raise AwgError(f'--interval must be {MIN_TIP_INTERVAL:g} to {MAX_TIP_INTERVAL:g} s')
    width = args.width_ms / 1000
    if width > args.interval / 4:
        raise AwgError('--width-ms must be no more than a quarter of --interval')
    points = contact_waveform(1 / args.interval, 100 * width / args.interval)

    def output(counter):
        #   One tip in the middle of each repeat.  The waveform starts from the beginning when
        #   the output turns on, so switching off between repeats gives the exact number.
        awg.load(1 / args.interval, points)
        if counter:
            counter.start()
        awg.on()
        print(f'Rain: tips {args.tips}, one every {args.interval:g} s, closed for {args.width_ms:g} ms')
        link.sleep(args.tips * args.interval)
        return Expected(f'{args.tips} tip(s) = {args.tips * MM_PER_TIP:.2f} mm', args.tips)

    return output


def run_bounce(link, awg, args):
    check_hz(args.hz)
    points = contact_waveform(args.hz, args.duty, args.bounces, args.bounce_ms, args.seed)
    closures = sum(now and not before for before, now in zip([False] + points, points))

    def output(counter):
        awg.load(args.hz, points)
        if counter:
            counter.start()
        awg.on()
        print(f'Bounce: {args.hz:g} real closures a second, each seen as {closures} without debounce '
              f'({1e6 / (args.hz * ARB_POINTS):.3g} us per point, seed {args.seed})')
        if args.leave_on:
            return None
        hold(link, args)
        if args.duration is None:
            return None
        real = args.hz * args.duration
        return Expected(f'about {real:.0f} real closures ({real * closures:.0f} without debounce)',
                        real * closures, (1 + TIMING_ERROR * args.hz) * closures)

    return output


def run_signal(link, awg, args):
    """Run a signal command, and turn the output off at the end whatever happens."""
    output = args.start(link, awg, args)  # Checks the arguments before anything is sent.
    counter = PulseCounter(link, args.count_on) if args.count_on else None
    keep_on = False
    expected = None
    try:
        awg.prepare()
        expected = output(counter)
        keep_on = getattr(args, 'leave_on', False)
        if expected:
            print(f'Expected: {expected.text}')
    except KeyboardInterrupt:
        print('\nStopped')
    finally:
        if not keep_on:
            awg.confirm_off()
    if keep_on:
        print(f'Output {args.channel} left on: stop it with "off --channel {args.channel}"')
    if counter:
        counted = counter.read()
        if not link.dry_run:
            print(f'Oscilloscope counted: {counted}')
            if expected and not expected.matches(counted):
                print(f'WARNING: expected {expected.pulses:.0f} +/- {expected.tolerance:.0f}. Do not use this count as '
                      'a reference: run the test again. The counter can be wrong after the oscilloscope is powered up.',
                      file=sys.stderr)
                return 1
    return 0


def positive(text):
    value = float(text)
    if not 0 < value < float('inf'):
        raise argparse.ArgumentTypeError('must be above zero')
    return value


def duty_percent(text):
    value = float(text)
    if not 10 <= value <= 90:
        raise argparse.ArgumentTypeError('must be 10 to 90')
    return value


def count(text):
    value = int(text)
    if value < 0:
        raise argparse.ArgumentTypeError('must not be negative')
    return value


def tips(text):
    value = int(text)
    if value < 1:
        raise argparse.ArgumentTypeError('must be at least 1')
    return value


def get_parser():
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--resource', '-r', default=os.environ.get('RIGOL_RESOURCE'),
                        help='VISA resource, IP address or host name of the oscilloscope (default $RIGOL_RESOURCE).')
    common.add_argument('--channel', '-c', type=int, choices=(1, 2), default=1, help='Generator output (default 1).')
    common.add_argument('--dry-run', '-n', action='store_true', help='Print the commands without connecting or waiting.')
    common.add_argument('--verbose', '-v', action='store_true', help='Print the commands as they are sent.')

    counted = argparse.ArgumentParser(add_help=False)
    counted.add_argument('--count-on', type=int, choices=(1, 2, 3, 4), metavar='CH',
                         help='Also count the pulses on this input, wired to the AWG output with a 1x lead. '
                              'Changes the settings of the input and the trigger.')

    running = argparse.ArgumentParser(add_help=False)
    running.add_argument('--duration', '-d', type=positive, help='Time in seconds (default: until Ctrl-C).')
    running.add_argument('--duty', type=duty_percent, default=50.0, help='Percent of the time the contact is closed (default 50).')
    running.add_argument('--leave-on', action='store_true', help='Exit with the output still running.')

    p = argparse.ArgumentParser(description='Simulate the wind and rain reed switches with a Rigol MSO5000 signal generator.')
    commands = p.add_subparsers(dest='command', required=True)

    c = commands.add_parser('check', parents=[common], help='Identify the oscilloscope and check the AWG option.')
    c.set_defaults(run=run_check)

    c = commands.add_parser('off', parents=[common], help='Turn an output off.')
    c.set_defaults(run=run_off)

    c = commands.add_parser('wind', parents=[common, counted, running], help='Steady wind, or a gust profile.')
    speed = c.add_mutually_exclusive_group(required=True)
    speed.add_argument('--kmh', type=positive, help='Wind speed in km/h.')
    speed.add_argument('--hz', type=positive, help='Pulse frequency in Hz.')
    speed.add_argument('--profile', type=parse_profile, help='Steps of km/h:seconds, for example 10:60,60:5,10:60.')
    c.set_defaults(run=run_signal, start=run_wind)

    c = commands.add_parser('rain', parents=[common, counted], help='An exact number of rain gauge tips.')
    c.add_argument('--tips', type=tips, default=1, help='Number of tips (default 1).')
    c.add_argument('--interval', type=positive, default=2.0, help='Seconds between tips, 2 to 10 (default 2).')
    c.add_argument('--width-ms', type=positive, default=100.0, help='Contact time in ms (default 100).')
    c.set_defaults(run=run_signal, start=run_rain)

    c = commands.add_parser('bounce', parents=[common, counted, running], help='Pulses with contact bounce.')
    c.add_argument('--hz', type=positive, default=10.0, help='Real closures a second (default 10).')
    c.add_argument('--bounces', type=count, default=3, help='Bounces at each close and each open (default 3).')
    c.add_argument('--bounce-ms', type=positive, default=1.0, help='Time the bouncing lasts in ms (default 1).')
    c.add_argument('--seed', type=int, default=1, help='Seed for the bounce pattern (default 1).')
    c.set_defaults(run=run_signal, start=run_bounce)
    return p


def run():
    parser = get_parser()
    args = parser.parse_args()
    if getattr(args, 'leave_on', False) and (args.count_on or args.duration):
        parser.error('--leave-on cannot be used with --count-on or --duration')
    if getattr(args, 'profile', None) and args.duration:
        parser.error('--profile sets its own times: do not use --duration')
    if not args.dry_run and not args.resource:
        parser.error('give --resource, set RIGOL_RESOURCE, or use --dry-run')

    #   Turn the output off when killed, and on an interrupt even as a background job.
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    signal.signal(signal.SIGINT, signal.default_int_handler)
    link = None
    try:
        link = DryRunLink() if args.dry_run else VisaLink(args.resource, args.verbose)
        return args.run(link, Awg(link, args.channel), args)
    except AwgError as error:
        print(f'Error: {error}', file=sys.stderr)
        return 1
    finally:
        if link:
            link.close()


if __name__ == '__main__':
    sys.exit(run())
