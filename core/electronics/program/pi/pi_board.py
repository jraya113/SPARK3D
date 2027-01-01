"""Runs a Python program of a Raspberry Pi in step with a circuit, for spark3d-circuit.

    python pi_board.py <port> <program.py> <settings.json>

The program runs on this computer. What it would find on a Raspberry Pi to reach the pins is
replaced: see pi_modules.py. Time is simulated too. The clock only moves on when every thread of the
program waits, and never further than the circuit has got.

This connects to the port on this computer. Each line it gets says how far the circuit is:
    {"now": nanoseconds, "high": levels of the pins as bits}
It answers once all threads wait for a later time:
    {"pins": "a character for each pin", "pwm": [[pin, hertz, share, start in nanoseconds]],
     "next": when it needs the clock again or null, "serial": text, "note": text}
The characters are 0 low, 1 high, 2 open, 3 pulled up, 4 pulled down and p for PWM.
Before that it can ask for something that happens at once, and gets a line with the answer:
    {"i2c": address, "write": [bytes], "read": count}  ->  {"ok": true, "read": [bytes]}
    {"spi": chip select, "write": [bytes]}             ->  {"read": [bytes]}
    {"falls": pin, "high": levels}                     ->  {}
"""

import _thread
import json
import socket
import sys
import threading
import time

if sys.version_info < (3, 9):
    sys.exit(1)

PINS = 28
SECOND = 1_000_000_000

_RealCondition = threading.Condition
_real_wait = threading.Condition.wait
_real_start = threading.Thread.start
_real_join = threading.Thread.join
_real_monotonic = time.monotonic
_real_time = time.time


class Board:
    """The state that the program and the circuit share. `lock` guards all of it."""

    def __init__(self):
        self.lock = _RealCondition(_thread.allocate_lock())
        self.now = 0  # Nanoseconds, as the program sees them
        self.limit = 0  # How far the circuit is
        self.high = 0  # Levels at that time
        self.arrived = False  # They are newer than what the program has seen.
        self.running = 1  # Threads that do not wait
        self.epoch = 0  # Grows when threads that never wait are no longer waited for
        self.moves = 0  # Shows that something happens at all
        self.waiters = []
        self.pins = ["2"] * PINS
        self.pwm = {}
        self.levels = 0  # What the program reads
        self.used = 0
        self.edges = None  # Called with the levels before and after, with the lock held
        self.serial = []
        self.notes = []
        self.noted = set()
        self.socket = None
        self.text = b""

    # --- The connection ---

    def send(self, message):
        self.socket.sendall(json.dumps(message).encode() + b"\n")

    def receive(self):
        while b"\n" not in self.text:
            part = self.socket.recv(65536)
            if not part:
                _exit()
            self.text += part
        line, self.text = self.text.split(b"\n", 1)
        return json.loads(line)

    def ask(self, question):
        """For what happens at once. The other side waits for an answer of this one all the time."""
        with self.lock:
            enter()
            self.send(question)
            return self.receive()

    def note(self, text):
        if text not in self.noted:
            self.noted.add(text)
            self.notes.append(text)

    # --- The pins ---

    def seen(self, high):
        """The levels, where a pin that nothing is connected to follows itself."""
        out = 0
        for pin in range(PINS):
            state = self.pins[pin]
            if self.used >> pin & 1:
                out |= high & (1 << pin)
            elif state in "13":
                out |= 1 << pin
        return out

    def look(self):
        before = self.levels
        self.levels = self.seen(self.high)
        if self.edges and before != self.levels:
            self.edges(before, self.levels)


board = Board()
me = _thread._local()


def _exit():
    import os

    os._exit(0)


def enter():
    """A thread that was no longer waited for counts again. With the lock held."""
    board.moves += 1
    epoch = getattr(me, "epoch", None)  # None: a new thread, which was counted when it was started
    if epoch != board.epoch:
        me.epoch = board.epoch
        if epoch is not None:
            board.running += 1


class Waiter:
    """A thread that waits. With `until` it goes on at that time."""

    def __init__(self, until):
        self.until = until
        self.is_waiting = True
        self.is_late = False
        self.gate = _thread.allocate_lock()
        self.gate.acquire()
        board.waiters.append(self)
        board.running -= 1
        if board.running <= 0:
            board.lock.notify()

    def wake(self, is_late=False):
        """With the lock held."""
        if self.is_waiting:
            self.is_waiting = False
            self.is_late = is_late
            board.waiters.remove(self)
            board.running += 1
            self.epoch = board.epoch
            self.gate.release()

    def release(self):
        """threading.Condition calls this to wake a thread."""
        with board.lock:
            enter()
            self.wake()

    def wait(self):
        """Without the lock."""
        self.gate.acquire()
        me.epoch = self.epoch
        return not self.is_late


def sleep_for(nanoseconds):
    with board.lock:
        enter()
        until = board.now + nanoseconds
        # Often nothing else can happen until then.
        if (
            board.running == 1
            and until <= board.limit
            and (until < board.limit or not board.arrived)
            and all(w.until is None or w.until > until for w in board.waiters)
        ):
            board.now = until
            return
        waiter = Waiter(until)
    waiter.wait()


def drive():
    """The thread that moves the clock. It is not one of the program's."""
    last_moves = -1
    since = _real_monotonic()
    while True:
        with board.lock:
            while board.running > 0:
                _real_wait(board.lock, 0.25)
                if board.moves != last_moves or board.running <= 0:
                    last_moves = board.moves
                    since = _real_monotonic()
                elif _real_monotonic() - since > 3.0:
                    # It calculates, or it waits for something that is not simulated.
                    board.epoch += 1
                    board.running = 0
                    board.note(
                        "The program worked for more than 3 seconds without a pause, so the circuit went on without waiting for it"
                    )
            due = min((w.until for w in board.waiters if w.until is not None), default=None)
            if due is not None and due <= board.limit:
                board.now = max(board.now, due)
                for waiter in [w for w in board.waiters if w.until is not None and w.until <= board.now]:
                    waiter.wake(True)
                continue
            if board.arrived:
                board.arrived = False
                board.now = board.limit
                board.look()
                continue
            answer = {"pins": "".join(board.pins), "pwm": [[p, *v] for p, v in board.pwm.items()], "next": due}
            if board.serial:
                answer["serial"] = "".join(board.serial)
                board.serial.clear()
            if board.notes:
                answer["note"] = "\n".join(board.notes)
                board.notes.clear()
            board.send(answer)
            request = board.receive()
            board.limit = max(board.limit, request["now"])
            board.high = request["high"]
            board.arrived = True


# --- What replaces the parts of Python that wait or tell the time ---------------------------------


def _wait(self, timeout=None):
    if self is board.lock:
        return _real_wait(self, timeout)
    if not self._is_owned():
        raise RuntimeError("cannot wait on un-acquired lock")
    with board.lock:
        enter()
        board.running += 1  # Until the lock is given back. Others may wait for it.
        waiter = Waiter(None if timeout is None else board.now + max(0, round(timeout * SECOND)))
    self._waiters.append(waiter)
    saved = self._release_save()
    with board.lock:
        enter()
        board.running -= 1
        if board.running <= 0:
            board.lock.notify()
    try:
        return waiter.wait()
    finally:
        self._acquire_restore(saved)
        try:
            self._waiters.remove(waiter)
        except ValueError:
            pass


class Lock:
    """A lock whose waiting threads are known. Otherwise the clock would wait for them forever."""

    def __init__(self):
        self._owner = None
        self._count = 0
        self._queue = []

    def _acquire(self, blocking, timeout, may_repeat):
        with board.lock:
            enter()
            own = _thread.get_ident()
            if self._owner is None or (may_repeat and self._owner == own):
                self._owner = own
                self._count += 1
                return True
            if not blocking or timeout == 0:
                return False
            waiter = Waiter(None if timeout is None or timeout < 0 else board.now + round(timeout * SECOND))
            waiter.owner = own
            self._queue.append(waiter)
        if waiter.wait():
            return True
        with board.lock:
            self._queue.remove(waiter)
            return False

    def _release(self):
        with board.lock:
            enter()
            if self._owner is None:
                raise RuntimeError("release unlocked lock")
            self._count -= 1
            if self._count:
                return
            self._owner = None
            while self._queue:
                waiter = self._queue.pop(0)
                if waiter.is_waiting:
                    self._owner = waiter.owner
                    self._count = getattr(waiter, "count", 1)
                    waiter.wake()
                    return

    def acquire(self, blocking=True, timeout=-1):
        return self._acquire(blocking, timeout, False)

    def release(self):
        self._release()

    def locked(self):
        return self._owner is not None

    def __enter__(self):
        return self.acquire()

    def __exit__(self, *_):
        self.release()


class RLock(Lock):
    def acquire(self, blocking=True, timeout=-1):
        return self._acquire(blocking, timeout, True)

    def release(self):
        if self._owner != _thread.get_ident():
            raise RuntimeError("cannot release un-acquired lock")
        self._release()

    # For threading.Condition
    def _is_owned(self):
        return self._owner == _thread.get_ident()

    def _release_save(self):
        count, self._count = self._count, 1
        self._release()
        return count

    def _acquire_restore(self, count):
        self.acquire()
        self._count = count


def _start(thread):
    run = thread.run
    thread._spark3d_ended = ended = threading.Event()

    def counted():
        try:
            run()
        finally:
            ended.set()
            with board.lock:
                enter()
                board.running -= 1
                if board.running <= 0:
                    board.lock.notify()

    thread.run = counted
    with board.lock:
        enter()
        board.running += 1
    try:
        _real_start(thread)
    except BaseException:
        with board.lock:
            board.running -= 1
        raise


def _join(thread, timeout=None):
    ended = getattr(thread, "_spark3d_ended", None)
    if ended is None or thread is threading.current_thread() or ended.wait(timeout):
        _real_join(thread, timeout)


_TICK = 1000  # What it takes to look at the clock. A program that only waits for a time gets there.


def _clock(offset, divisor):
    def read():
        sleep_for(_TICK)
        out = offset() + board.now
        return out if divisor == 1 else out / divisor

    return read


def _sleep(seconds):
    if seconds < 0:
        raise ValueError("sleep length must be non-negative")
    sleep_for(max(1000, round(seconds * SECOND)))


def _pause():
    threading.Event().wait()


def _input(prompt=""):
    print(prompt, end="")
    with board.lock:
        board.note("The program asked for text from the keyboard, which the simulation doesn't have")
    raise EOFError("There is no keyboard in the simulation")


class Output:
    """What the program prints"""

    encoding = "utf-8"
    errors = "replace"
    closed = False

    def write(self, text):
        with board.lock:
            enter()
            board.serial.append(text)
        return len(text)

    def writelines(self, lines):
        for line in lines:
            self.write(line)

    def flush(self):
        pass

    def isatty(self):
        return False

    def writable(self):
        return True

    @property
    def buffer(self):
        return _Bytes(self)


class _Bytes:
    def __init__(self, output):
        self.output = output

    def write(self, data):
        self.output.write(bytes(data).decode("utf-8", "replace"))
        return len(data)

    def flush(self):
        pass


def replace_time():
    import builtins
    import queue
    import selectors
    import signal

    if sys.platform == "win32":  # Before the clock is replaced, because loading it looks at the time
        from asyncio import windows_events

    start = round(_real_time() * SECOND)
    for name, offset in (("time", start), ("monotonic", 100 * SECOND), ("perf_counter", 100 * SECOND)):
        setattr(time, name, _clock(lambda offset=offset: offset, SECOND))
        setattr(time, name + "_ns", _clock(lambda offset=offset: offset, 1))
    time.sleep = _sleep
    threading.Condition.wait = _wait
    threading.Lock = Lock
    threading.RLock = RLock
    threading.Thread.start = _start
    threading.Thread.join = _join
    threading._time = queue.time = time.monotonic
    queue.SimpleQueue = queue._PySimpleQueue
    signal.pause = _pause
    builtins.input = _input

    # asyncio waits here, also for real connections. On Windows it has a class of its own for that.
    replace_select(selectors.DefaultSelector)
    if sys.platform == "win32":
        replace_select(windows_events.IocpProactor)


def replace_select(waiting):
    real_select = waiting.select

    def select(self, timeout=None):
        end = None if timeout is None else board.now + max(0, round(timeout * SECOND))
        while True:
            ready = real_select(self, 0)
            if ready or (end is not None and board.now >= end):
                return ready
            step = SECOND // 1000
            sleep_for(step if end is None else max(1000, min(step, end - board.now)))

    waiting.select = select


# --- The program ----------------------------------------------------------------------------------


def explain(error, name):
    """What went wrong, with the line of the program and not those of the libraries."""
    if isinstance(error, SyntaxError) and error.filename == name:
        return f"The program has a mistake in line {error.lineno}: {error.msg}"
    line = None
    trace = error.__traceback__
    while trace:
        if trace.tb_frame.f_code.co_filename == name:
            line = trace.tb_lineno
        trace = trace.tb_next
    where = f" in line {line}" if line else ""
    if isinstance(error, ModuleNotFoundError) and error.name:
        package = error.name.split(".")[0]
        if package in ("board", "busio", "digitalio", "adafruit_blinka", "pigpio", "lgpio", "gpiod", "picamera", "picamera2", "sense_hat"):
            return f"The program uses {package}{where}, which Spark Designer doesn't simulate. GPIO Zero and RPi.GPIO work"
        python = "py" if sys.platform == "win32" else "python3"
        return (
            f"The program needs {package}{where}, which is not installed on this computer. "
            f"If it is a Python package, install it with: {python} -m pip install {package}. Other files of your own can't be loaded"
        )
    return f"The program stopped{where} with {type(error).__name__}: {error}"


def run(source, name):
    import atexit
    import linecache
    import types

    main = types.ModuleType("__main__")
    main.__file__ = name
    main.__builtins__ = __builtins__
    sys.modules["__main__"] = main
    sys.argv = [name]
    linecache.cache[name] = (len(source), None, source.splitlines(True), name)
    threading.excepthook = lambda args: board.note(explain(args.exc_value, name))
    try:
        exec(compile(source, name, "exec"), main.__dict__)
        for thread in threading.enumerate():
            if thread is not threading.current_thread() and not thread.daemon and hasattr(thread, "_spark3d_ended"):
                thread.join()
    except SystemExit:
        pass
    except BaseException as error:  # noqa: B902
        with board.lock:
            board.note(explain(error, name))
    # GPIO Zero lets go of the pins here.
    atexit._run_exitfuncs()


def main():
    import pi_modules

    port, program, settings = sys.argv[1:4]
    with open(settings, encoding="utf-8") as file:
        wanted = json.load(file)
    with open(program, encoding="utf-8-sig") as file:
        source = file.read()
    sys.path.pop(0)
    sys.stdout = sys.stderr = Output()
    sys.setswitchinterval(1e-4)
    board.used = wanted["used"]
    for pin in range(PINS):
        board.pins[pin] = "3" if pin < 9 else "4"  # As they are when a Raspberry Pi starts
    board.socket = socket.create_connection(("127.0.0.1", int(port)))
    board.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    request = board.receive()
    board.limit = board.now = request["now"]
    board.high = request["high"]
    board.levels = board.seen(board.high)

    replace_time()
    pi_modules.install(board, wanted, source)
    _thread.start_new_thread(drive, ())
    run(source, wanted["name"])
    with board.lock:
        enter()
        Waiter(None)
    forever = _thread.allocate_lock()
    forever.acquire()
    forever.acquire()


if __name__ == "__main__":
    sys.modules["pi_board"] = sys.modules["__main__"]
    main()
