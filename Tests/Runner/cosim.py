#
#   cosim.py -- the part of esp-emu's co-simulation protocol the runner uses: answering the
#   emulated chip's I2C transactions, timing its output pins, and running its clock.
#
#   With --cosim-tcp the emulator sends each I2C transaction to the program that claimed its
#   address, and stops the chip's clock until it is answered.
#
#   The runner also holds each chip's clock, granting it time a little at a time.  Left alone, an
#   idle chip keeps to the host's clock and looks at its sockets only every 100 ms or so; with
#   the clock held it runs as fast as the host can, and a transaction takes 0.2 ms.
#
#   The messages are protobuf
#   (proto/esp_cosim.proto in https://github.com/espressif/esp-emulator, version 1); the few
#   used here are simple enough to encode by hand.
#
import socket
import struct
import threading
import time

#   Field numbers in EmulatorMessage.
SIM_TIME = 1
CLOCK_SYNC = 2
REGISTER = 4
REGISTER_ACK = 5
GPIO_DRIVE = 6
BUS_REQUEST = 7
BUS_REPLY = 8
GPIO_EDGES = 15
TIME_GRANT = 40
TIME_WAITING = 41

BUS_OP_I2C = 1
PROTOCOL_VERSION = 1
QUANTUM_NS = 1000000            # Emulated time granted at once.


class CosimError(Exception):
    """The emulator refused the registration or closed the connection."""


def _varint(value):
    out = bytearray()
    while value > 0x7F:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)
    return bytes(out)


def _number(field, value):
    return _varint(field << 3) + _varint(value)


def _data(field, value):
    return _varint((field << 3) | 2) + _varint(len(value)) + value


def _read_varint(data, index):
    value = shift = 0
    while True:
        byte = data[index]
        index += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not byte & 0x80:
            return value, index


def _decode(data):
    """A message as {field number: value}; for a repeated field, the last value."""
    fields, index = {}, 0
    while index < len(data):
        tag, index = _read_varint(data, index)
        kind = tag & 7
        if kind == 0:
            value, index = _read_varint(data, index)
        elif kind in (1, 5):
            size = 8 if kind == 1 else 4
            value, index = data[index:index + size], index + size
        elif kind == 2:
            size, index = _read_varint(data, index)
            value, index = data[index:index + size], index + size
        else:
            raise CosimError(f'unknown protobuf wire type {kind}')
        fields[tag >> 3] = value
    return fields


class Chip:
    """An emulated chip: holds its clock and answers for the devices on its I2C pins, if any.

    answer(address, written, read_length, time_us) is called for each transaction and returns
    the bytes read, or None for a NACK.

    edges(pin, level, time_ns) is called for every change of the watched output pins.

    pace(time_ns), if given, is called each time the chip has used the time granted, and returns
    when it may have quantum_ns more.  Pins in drives can be set with drive()."""

    def __init__(self, port, addresses=(), sda=0, scl=0, answer=None, watch=(), edges=None, drives=(), pace=None, timeout=10.0):
        self._answer = answer
        self._edges = edges
        self._pace = pace
        self._send_lock = threading.Lock()
        self.lateness_ns = 0            # The latest that a pin was set after its time.
        self.quantum_ns = QUANTUM_NS
        self._socket = self._connect(port, timeout)
        claims = b''.join(_data(3, _data(2, _number(1, address) + _number(2, scl) + _number(3, sda))) for address in addresses)
        claims += _data(3, _data(23, b''))          # TimeClaim
        if watch or drives:                         # GpioClaim: drive_pins and edge_pins
            claims += _data(3, _data(1, _number(1, sum(1 << pin for pin in drives)) + _number(4, sum(1 << pin for pin in watch))))
        self._send(_data(REGISTER, _number(1, PROTOCOL_VERSION) + _data(2, b'weather-station-runner') + claims))
        while True:
            message = self._receive()
            if message is None:
                raise CosimError('the emulator closed the connection')
            if REGISTER_ACK in message:
                acknowledgement = _decode(message[REGISTER_ACK])
                if not acknowledgement.get(5):
                    raise CosimError(f'registration refused: {acknowledgement.get(6, b"").decode()}')
                break
        self._grant()

    @staticmethod
    def _connect(port, timeout):
        deadline = time.monotonic() + timeout
        while True:
            try:
                connection = socket.create_connection(('127.0.0.1', port))
                connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                return connection
            except ConnectionRefusedError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.005)       # Short: the firmware is already booting.

    def _grant(self):
        self._send(_data(TIME_GRANT, _number(1, self.quantum_ns)))

    def _send(self, message):
        with self._send_lock:
            self._socket.sendall(struct.pack('<I', len(message)) + message)

    def drive(self, pin, level, time_ns):
        """Set an input pin when the chip's clock reaches time_ns."""
        self._send(_number(SIM_TIME, time_ns) + _data(GPIO_DRIVE, _number(1, pin) + _number(2, int(level))))

    def _receive(self):
        header = self._socket.recv(4, socket.MSG_WAITALL)
        if len(header) < 4:
            return None
        frame = self._socket.recv(struct.unpack('<I', header)[0], socket.MSG_WAITALL)
        topic_length = struct.unpack('<H', frame[:2])[0]
        return _decode(frame[2 + topic_length:])

    def run(self):
        """Run the clock and answer transactions until the emulator closes the connection."""
        while True:
            message = self._receive()
            if message is None:
                return
            if CLOCK_SYNC in message:
                self.lateness_ns = _decode(message[CLOCK_SYNC]).get(2, 0)
            if TIME_WAITING in message:
                if self._pace:
                    self._pace(message.get(SIM_TIME, 0))
                self._grant()
            if GPIO_EDGES in message and self._edges:
                self._report_edges(_decode(message[GPIO_EDGES]), message.get(SIM_TIME, 0))
            if BUS_REQUEST not in message:
                continue
            request = _decode(message[BUS_REQUEST])
            if 2 not in request:        # Not I2C.
                continue
            transaction = _decode(request[2])
            data = self._answer(transaction.get(2, 0), transaction.get(3, b''), transaction.get(4, 0), message.get(SIM_TIME, 0) // 1000)
            reply = _number(1, request.get(1, 0)) + _number(2, 0 if data is None else 1) + _data(3, data or b'') + _number(4, BUS_OP_I2C)
            self._send(_data(BUS_REPLY, reply))

    def _report_edges(self, run, time_ns):
        """A run is its first level and the time to each later change."""
        pin, level = run.get(1, 0), bool(run.get(2, 0))
        self._edges(pin, level, time_ns)
        widths, index = run.get(3, b''), 0
        while index < len(widths):
            width, index = _read_varint(widths, index)
            time_ns += width
            level = not level
            self._edges(pin, level, time_ns)

    def close(self):
        try:
            self._socket.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self._socket.close()


class Lockstep:
    """Keeps the simulator's clock just ahead of the station's, so that each edge of its pins can
    be put on the station's pins at its exact time.

    The simulator may run further ahead while something waits for it (a transaction or a
    command); the station then catches up.  Times are on the simulator's clock."""

    AHEAD_NS = 5 * QUANTUM_NS

    def __init__(self):
        self._changed = threading.Condition()
        self._simulator_ns = 0
        self._station_ns = None
        self._target_ns = None
        self._waiting = 0
        self._closed = False
        self.offset_ns = 0              # Simulator time less station time.

    @property
    def simulator_ns(self):
        with self._changed:
            return self._simulator_ns

    def pace_simulator(self, time_ns):
        with self._changed:
            self._simulator_ns = time_ns
            self._changed.notify_all()
            self._changed.wait_for(lambda: self._closed or self._station_ns is None or self._waiting or time_ns < self._station_ns + self.AHEAD_NS)

    def pace_station(self, time_ns):
        with self._changed:
            if self._station_ns is None:
                self.offset_ns = self._simulator_ns - time_ns
            now = time_ns + self.offset_ns
            self._station_ns = now
            self._changed.notify_all()
            self._changed.wait_for(lambda: self._closed or (self._simulator_ns >= now + QUANTUM_NS and (self._target_ns is None or now + QUANTUM_NS <= self._target_ns)))

    def run_until(self, target_ns, timeout=60.0):
        """Run both chips to a time and hold them there; None lets them run freely."""
        with self._changed:
            self._target_ns = target_ns
            self._changed.notify_all()
            if target_ns is not None and not self._changed.wait_for(lambda: self._closed or self._station_ns + QUANTUM_NS > target_ns, timeout):
                raise CosimError('the chips did not reach the requested time')

    def __enter__(self):
        """Let the simulator run while its answer is awaited."""
        with self._changed:
            self._waiting += 1
            self._changed.notify_all()

    def __exit__(self, *_):
        with self._changed:
            self._waiting -= 1

    def close(self):
        with self._changed:
            self._closed = True
            self._changed.notify_all()
