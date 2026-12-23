"""The Python modules with which programs reach the pins of a Raspberry Pi, for pi_board.py.

RPi.GPIO, spidev, smbus, smbus2 and serial have the functions of the real ones that programs use.
GPIO Zero is the real library: it works through RPi.GPIO."""

import errno
import os
import sys
import threading
import types

import pi_board

# The pins of the 40-pin connector that a program can use, by their numbers on it
HEADER = {
    3: 2, 5: 3, 7: 4, 8: 14, 10: 15, 11: 17, 12: 18, 13: 27, 15: 22, 16: 23, 18: 24, 19: 10, 21: 9, 22: 25, 23: 11, 24: 8,
    26: 7, 27: 0, 28: 1, 29: 5, 31: 6, 32: 12, 33: 13, 35: 19, 36: 16, 37: 26, 38: 20, 40: 21,
}  # fmt: skip
CALL = 5000  # Nanoseconds that a function for a pin takes, about as on a real one


def module(name, content):
    out = types.ModuleType(name)
    out.__dict__.update(content)
    sys.modules[name] = out
    return out


def listed(value):
    return list(value) if isinstance(value, (list, tuple)) else [value]


def make_gpio(board, wires, settling):
    OUT, IN, HARD_PWM, SERIAL, SPI, I2C, UNKNOWN = 0, 1, 43, 40, 41, 42, -1
    BOARD, BCM = 10, 11
    PUD_OFF, PUD_DOWN, PUD_UP = 20, 21, 22
    RISING, FALLING, BOTH = 31, 32, 33
    numbering = None
    directions = {}
    pulls = {}
    events = {}
    calls = []
    is_listening = False

    class Watch:
        def __init__(self, channel, edge, bounce):
            self.channel = channel
            self.edge = edge
            self.bounce = (bounce or 0) * 1_000_000
            self.last = None
            self.callbacks = []
            self.happened = False
            self.waiting = None

    def on_levels(before, after):
        for pin, watch in events.items():
            was = before >> pin & 1
            level = after >> pin & 1
            if was == level or watch.edge == (FALLING if level else RISING) or directions.get(pin) != IN:
                continue
            if watch.last is not None and watch.bounce and board.now - watch.last < watch.bounce:
                continue
            watch.last = board.now
            watch.happened = True
            if watch.waiting:
                watch.waiting.wake()
            if watch.callbacks:
                calls.extend((callback, watch.channel) for callback in watch.callbacks)
                listener.wake()

    board.edges = on_levels

    class Listener:
        """The thread that calls the program back when a pin changes"""

        waiter = None

        def wake(self):
            if self.waiter:
                self.waiter.wake()

        def run(self):
            while True:
                with board.lock:
                    pi_board.enter()
                    if calls:
                        callback, channel = calls.pop(0)
                        waiter = None
                    else:
                        waiter = self.waiter = pi_board.Waiter(None)
                if waiter:
                    waiter.wait()
                    continue
                try:
                    callback(channel)
                except Exception as error:
                    threading.excepthook(types.SimpleNamespace(exc_value=error))

    listener = Listener()

    def pin_of(channel):
        if numbering is None:
            raise RuntimeError("Please set pin numbering mode using GPIO.setmode(GPIO.BOARD) or GPIO.setmode(GPIO.BCM)")
        pin = HEADER.get(channel) if numbering == BOARD else channel
        if not isinstance(pin, int) or not 0 <= pin < pi_board.PINS:
            raise ValueError("The channel sent is invalid on a Raspberry Pi")
        return pin

    def set_pin(pin, state, pwm=None):
        """Sets a pin at once. A display that is connected with wires hears of it when its E pin falls."""
        falls = pin in wires and board.pins[pin] == "1" and state == "0"
        board.pins[pin] = state
        if pwm:
            board.pwm[pin] = pwm
        else:
            board.pwm.pop(pin, None)
        board.look()
        if falls:
            high = sum(1 << p for p in range(pi_board.PINS) if board.pins[p] == "1")
            board.send({"falls": pin, "high": high})
            board.receive()

    def setmode(mode):
        nonlocal numbering
        if mode not in (BOARD, BCM):
            raise ValueError("An invalid mode was passed to setmode()")
        if numbering not in (None, mode):
            raise ValueError("A different mode has already been set!")
        numbering = mode

    def setup(channel, direction, pull_up_down=PUD_OFF, initial=-1):
        if direction not in (IN, OUT):
            raise ValueError("An invalid direction was passed to setup()")
        for one in listed(channel):
            pin = pin_of(one)
            with board.lock:
                pi_board.enter()
                was_high = board.levels >> pin & 1
                directions[pin] = direction
                pulls[pin] = pull_up_down
                if direction == IN:
                    set_pin(pin, {PUD_UP: "3", PUD_DOWN: "4"}.get(pull_up_down, "2"))
                else:
                    set_pin(pin, "1" if (was_high if initial == -1 else initial) else "0")
        # The voltage of the pin follows its pull-up only in the circuit.
        pi_board.sleep_for(CALL if direction == OUT else settling)

    def output(channel, value):
        channels = listed(channel)
        values = listed(value)
        if len(values) == 1:
            values *= len(channels)
        if len(values) != len(channels):
            raise RuntimeError("Number of channels != number of values")
        for one, level in zip(channels, values):
            pin = pin_of(one)
            if directions.get(pin) != OUT:
                raise RuntimeError("The GPIO channel has not been set up as an OUTPUT")
            with board.lock:
                pi_board.enter()
                set_pin(pin, "1" if level else "0")
        pi_board.sleep_for(CALL)

    def read(channel):
        pin = pin_of(channel)
        if pin not in directions:
            raise RuntimeError("You must setup() the GPIO channel first")
        pi_board.sleep_for(CALL)
        return board.levels >> pin & 1

    def cleanup(channel=None):
        nonlocal numbering
        pins = list(directions) if channel is None else [pin_of(one) for one in listed(channel)]
        for pin in pins:
            with board.lock:
                pi_board.enter()
                directions.pop(pin, None)
                events.pop(pin, None)
                set_pin(pin, "2")
        if channel is None:
            numbering = None

    def gpio_function(channel):
        pin = pin_of(channel)
        return directions.get(pin, IN)

    def add_event_detect(channel, edge, callback=None, bouncetime=None):
        nonlocal is_listening
        pin = pin_of(channel)
        if directions.get(pin) != IN:
            raise RuntimeError("You must setup() the GPIO channel as an input first")
        if edge not in (RISING, FALLING, BOTH):
            raise ValueError("The edge must be set to RISING, FALLING or BOTH")
        if pin in events:
            raise RuntimeError("Conflicting edge detection already enabled for this GPIO channel")
        watch = Watch(channel, edge, bouncetime)
        if callback:
            watch.callbacks.append(callback)
        with board.lock:
            events[pin] = watch
        if not is_listening:
            is_listening = True
            threading.Thread(target=listener.run, daemon=True).start()

    def add_event_callback(channel, callback):
        watch = events.get(pin_of(channel))
        if not watch:
            raise RuntimeError("Add event detection using add_event_detect first before adding a callback")
        watch.callbacks.append(callback)

    def remove_event_detect(channel):
        with board.lock:
            events.pop(pin_of(channel), None)

    def event_detected(channel):
        pi_board.sleep_for(CALL)
        watch = events.get(pin_of(channel))
        happened = bool(watch and watch.happened)
        if happened:
            watch.happened = False
        return happened

    def wait_for_edge(channel, edge, bouncetime=None, timeout=None):
        pin = pin_of(channel)
        with board.lock:
            pi_board.enter()
            watch = Watch(channel, edge, bouncetime)
            before = events.get(pin)
            events[pin] = watch
            watch.waiting = pi_board.Waiter(None if timeout is None else board.now + int(timeout * 1_000_000))
        happened = watch.waiting.wait()
        with board.lock:
            events.pop(pin, None)
            if before:
                events[pin] = before
        return channel if happened else None

    class PWM:
        def __init__(self, channel, frequency):
            self._pin = pin_of(channel)
            if directions.get(self._pin) != OUT:
                raise RuntimeError("You must setup() the GPIO channel as an output first")
            self._frequency = self._checked(frequency)
            self._share = 0.0
            self._is_on = False

        @staticmethod
        def _checked(frequency):
            if frequency <= 0:
                raise ValueError("frequency must be greater than 0.0")
            return float(frequency)

        def _set(self, is_new=False):
            with board.lock:
                pi_board.enter()
                before = board.pwm.get(self._pin)
                start = board.now if is_new or not before or before[0] != self._frequency else before[2]
                set_pin(self._pin, "p", [self._frequency, self._share, start])

        def start(self, dutycycle):
            self._is_on = True
            self.ChangeDutyCycle(dutycycle, True)

        def ChangeDutyCycle(self, dutycycle, is_new=False):
            if not 0.0 <= dutycycle <= 100.0:
                raise ValueError("dutycycle must have a value from 0.0 to 100.0")
            self._share = dutycycle / 100.0
            if self._is_on:
                self._set(is_new)
            pi_board.sleep_for(CALL)

        def ChangeFrequency(self, frequency):
            self._frequency = self._checked(frequency)
            if self._is_on:
                self._set()

        def stop(self):
            if self._is_on:
                self._is_on = False
                with board.lock:
                    pi_board.enter()
                    set_pin(self._pin, "0")

    content = {
        "OUT": OUT, "IN": IN, "HARD_PWM": HARD_PWM, "SERIAL": SERIAL, "SPI": SPI, "I2C": I2C, "UNKNOWN": UNKNOWN, "BOARD": BOARD, "BCM": BCM,
        "PUD_OFF": PUD_OFF, "PUD_DOWN": PUD_DOWN, "PUD_UP": PUD_UP, "RISING": RISING, "FALLING": FALLING, "BOTH": BOTH, "HIGH": 1, "LOW": 0,
        "VERSION": "0.7.1", "setmode": setmode, "getmode": lambda: numbering, "setwarnings": lambda _: None, "setup": setup, "output": output,
        "input": read, "cleanup": cleanup, "gpio_function": gpio_function, "add_event_detect": add_event_detect,
        "add_event_callback": add_event_callback, "remove_event_detect": remove_event_detect, "event_detected": event_detected,
        "wait_for_edge": wait_for_edge, "PWM": PWM,
    }  # fmt: skip
    return content


def make_spi(board):
    class SpiDev:
        def __init__(self, bus=None, device=None):
            self.max_speed_hz = 500000
            self.mode = 0
            self.bits_per_word = 8
            self.lsbfirst = self.cshigh = self.threewire = self.loop = self.no_cs = False
            self._select = None
            if bus is not None:
                self.open(bus, device or 0)

        def open(self, bus, device):
            if bus != 0 or device not in (0, 1):
                raise FileNotFoundError(errno.ENOENT, os.strerror(errno.ENOENT))
            self._select = (8, 7)[device]

        def close(self):
            self._select = None

        def __enter__(self):
            return self

        def __exit__(self, *_):
            self.close()

        def xfer2(self, values, *_):
            if self._select is None:
                raise OSError(errno.EBADF, os.strerror(errno.EBADF))
            values = [int(value) & 0xFF for value in values]
            answer = board.ask({"spi": self._select, "write": values})["read"]
            pi_board.sleep_for(20_000 + len(values) * 8 * pi_board.SECOND // max(1, int(self.max_speed_hz)))
            return answer

        xfer = xfer3 = xfer2

        def readbytes(self, count):
            return self.xfer2([0] * count)

        def writebytes(self, values):
            self.xfer2(values)

        writebytes2 = writebytes

    return {"SpiDev": SpiDev}


def make_i2c(board):
    def transfer(address, values, count):
        values = [int(value) & 0xFF for value in values]
        answer = board.ask({"i2c": int(address), "write": values, "read": count})
        pi_board.sleep_for((len(values) + count + 1) * 90_000)  # With 100,000 bits per second
        if not answer["ok"]:
            raise OSError(errno.EREMOTEIO if hasattr(errno, "EREMOTEIO") else 121, "Remote I/O error")
        return answer["read"]

    class i2c_msg:
        def __init__(self, address, values, count):
            self.addr = address
            self.is_read = count is not None
            self.data = list(values) if count is None else [0] * count
            self.len = len(self.data)

        @staticmethod
        def write(address, buf):
            return i2c_msg(address, buf.encode("latin-1") if isinstance(buf, str) else buf, None)

        @staticmethod
        def read(address, length):
            return i2c_msg(address, [], length)

        def __iter__(self):
            return iter(self.data)

        def __len__(self):
            return self.len

        def __bytes__(self):
            return bytes(self.data)

    class SMBus:
        def __init__(self, bus=None, force=False):
            self.pec = 0
            if bus is not None:
                self.open(bus)

        def open(self, bus):
            if bus not in (1, "/dev/i2c-1"):
                raise FileNotFoundError(errno.ENOENT, os.strerror(errno.ENOENT))

        def close(self):
            pass

        def __enter__(self):
            return self

        def __exit__(self, *_):
            pass

        def write_quick(self, address, force=None):
            transfer(address, [], 0)

        def read_byte(self, address, force=None):
            return transfer(address, [], 1)[0]

        def write_byte(self, address, value, force=None):
            transfer(address, [value], 0)

        def read_byte_data(self, address, register, force=None):
            return transfer(address, [register], 1)[0]

        def write_byte_data(self, address, register, value, force=None):
            transfer(address, [register, value], 0)

        def read_word_data(self, address, register, force=None):
            low, high = transfer(address, [register], 2)
            return low | high << 8

        def write_word_data(self, address, register, value, force=None):
            transfer(address, [register, value & 0xFF, value >> 8], 0)

        def read_i2c_block_data(self, address, register, length=32, force=None):
            return transfer(address, [register], length)

        def write_i2c_block_data(self, address, register, data, force=None):
            if len(data) > 32:
                raise ValueError("Data length cannot exceed 32 bytes")
            transfer(address, [register, *data], 0)

        def write_block_data(self, address, register, data, force=None):
            transfer(address, [register, len(data), *data], 0)

        def i2c_rdwr(self, *messages):
            for message in messages:
                if message.is_read:
                    message.data = transfer(message.addr, [], message.len)
                else:
                    transfer(message.addr, message.data, 0)

    return {"SMBus": SMBus, "i2c_msg": i2c_msg}


def make_serial(board):
    class SerialException(IOError):
        pass

    class Serial:
        def __init__(self, port=None, baudrate=9600, *_, timeout=None, **__):
            self.port = self.name = port
            self.baudrate = baudrate
            self.timeout = timeout
            self.is_open = port is not None
            self.in_waiting = self.out_waiting = 0

        def open(self):
            self.is_open = True

        def close(self):
            self.is_open = False

        def isOpen(self):
            return self.is_open

        def __enter__(self):
            return self

        def __exit__(self, *_):
            self.close()

        def write(self, data):
            if not self.is_open:
                raise SerialException("Attempting to use a port that is not open")
            data = bytes(data)
            sys.stdout.write(data.decode("utf-8", "replace"))
            pi_board.sleep_for(len(data) * 10 * pi_board.SECOND // int(self.baudrate))
            return len(data)

        def read(self, size=1):
            """Nothing is connected that sends something."""
            threading.Event().wait(self.timeout)
            return b""

        def readline(self, *_):
            return self.read()

        read_until = readline

        def flush(self):
            pass

        reset_input_buffer = reset_output_buffer = flushInput = flushOutput = flush

    return {
        "Serial": Serial, "SerialException": SerialException, "PARITY_NONE": "N", "PARITY_EVEN": "E", "PARITY_ODD": "O", "STOPBITS_ONE": 1,
        "STOPBITS_TWO": 2, "FIVEBITS": 5, "SIXBITS": 6, "SEVENBITS": 7, "EIGHTBITS": 8,
    }  # fmt: skip


def install(board, wanted, source):
    gpio = module("RPi.GPIO", make_gpio(board, set(wanted["wires"]), wanted["settling"]))
    module("RPi", {"GPIO": gpio, "__path__": []})
    module("spidev", make_spi(board))
    i2c = make_i2c(board)
    module("smbus", {"SMBus": i2c["SMBus"]})
    module("smbus2", i2c)
    module("serial", make_serial(board))
    os.environ["GPIOZERO_PIN_FACTORY"] = "rpigpio"
    if "gpiozero" in source:
        try:
            from gpiozero.pins.local import LocalPiFactory
        except ImportError:
            return  # The program finds out itself.
        LocalPiFactory._get_revision = lambda _: wanted["revision"]
