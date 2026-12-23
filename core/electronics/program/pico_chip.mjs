// Runs the program of an RP2040, the chip of the Raspberry Pi Pico, for spark3d-circuit. The chip
// itself is simulated by rp2040js, which is written in JavaScript, so this small link to it is too.
//
//   node pico_chip.mjs <port> <folder of rp2040js> <program.bin>
//
// It connects to the port on this computer. Each line it gets is a request, and it answers with a line:
//   {"run": nanoseconds, "high": levels of the pins as bits, "used": pins that the circuit drives,
//    "analog": [four values from 0 to 4095]}   ->   {"pins": "a digit for each pin", "serial": text}
//   {"restart": true}                          ->   {}
// The digits are 0 low, 1 high, 2 open, 3 pulled up, 4 pulled down and 5 held as it is.
// A note for the person is in "note".

import { readFileSync } from 'node:fs';
import { connect } from 'node:net';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';

const [port, folder, programFile] = process.argv.slice(2);
const { RP2040, USBCDC } = await import(pathToFileURL(join(folder, 'dist', 'esm', 'index.js')).href);
const program = readFileSync(programFile);

const kPins = 30;
const kFlash = 0x10000000;

// --- The boot ROM ---------------------------------------------------------------------------------
//
// Programs find functions of the ROM through tables, which the datasheet of the RP2040 describes in
// chapter 2.8. Raspberry Pi's own ROM may only be used in its chips, so this is another one: each
// function is a breakpoint, and what it does is written here.

const memory = new DataView(new ArrayBuffer(8));
const floatOf = (bits) => (memory.setUint32(0, bits), memory.getFloat32(0));
const bitsOfFloat = (value) => (memory.setFloat32(0, value), memory.getUint32(0));
const clamp = (value, low, high) => (Number.isNaN(value) ? 0 : Math.min(Math.max(Math.floor(value), low), high));
const toInt = (value) => clamp(value, -(2 ** 31), 2 ** 31 - 1);
const toUint = (value) => clamp(value, 0, 2 ** 32 - 1);
const toLong = (value, low, high) => {
  if (Number.isNaN(value)) {
    return 0n;
  }
  const whole = Number.isFinite(value) ? BigInt(Math.floor(value)) : value > 0 ? high : low;
  return whole < low ? low : whole > high ? high : whole;
};
const toInt64 = (value) => toLong(value, -(1n << 63n), (1n << 63n) - 1n);
const toUint64 = (value) => toLong(value, 0n, (1n << 64n) - 1n);

/** The functions for numbers with a fraction, in the order of the ROM's tables SF and SD. */
function arithmetic(isDouble) {
  // Where the arguments and the result are: a double takes two registers.
  const words = isDouble ? 2 : 1;
  const get = (r, at) => {
    if (!isDouble) {
      return floatOf(r[at]);
    }
    memory.setUint32(0, r[at + 1]);
    memory.setUint32(4, r[at]);
    return memory.getFloat64(0);
  };
  const put = (r, value, at = 0, asDouble = isDouble) => {
    if (asDouble) {
      memory.setFloat64(0, value);
      r[at + 1] = memory.getUint32(0);
      r[at] = memory.getUint32(4);
    } else {
      r[at] = bitsOfFloat(value);
    }
  };
  const long = (r) => (BigInt(r[1]) << 32n) | BigInt(r[0]);
  const putLong = (r, value) => {
    r[0] = Number(value & 0xffffffffn);
    r[1] = Number((value >> 32n) & 0xffffffffn);
  };
  const two = (f) => (r) => put(r, f(get(r, 0), get(r, words)));
  const one = (f) => (r) => put(r, f(get(r, 0)));
  const scaled = (r, at) => get(r, 0) * 2 ** (r[at] | 0);
  const compare = (r) => {
    const a = get(r, 0);
    const b = get(r, words);
    r[0] = a < b ? -1 : a > b ? 1 : 0;
  };
  return [
    two((a, b) => a + b),
    two((a, b) => a - b),
    two((a, b) => a * b),
    two((a, b) => a / b),
    compare,
    (r, core) => {
      const a = get(r, 0);
      const b = get(r, words);
      core.Z = a === b;
      core.C = a >= b;
      core.N = a < b;
      core.V = false;
    },
    one(Math.sqrt),
    (r) => (r[0] = toInt(get(r, 0))),
    (r) => (r[0] = toInt(scaled(r, words))),
    (r) => (r[0] = toUint(get(r, 0))),
    (r) => (r[0] = toUint(scaled(r, words))),
    (r) => put(r, r[0] | 0),
    (r) => put(r, (r[0] | 0) / 2 ** (r[1] | 0)),
    (r) => put(r, r[0]),
    (r) => put(r, r[0] / 2 ** (r[1] | 0)),
    one(Math.cos),
    (r) => {
      const angle = get(r, 0);
      put(r, Math.sin(angle));
      if (!isDouble) {
        put(r, Math.cos(angle), 1); // The library counts on it.
      }
    },
    one(Math.tan),
    (r) => {
      const angle = get(r, 0);
      put(r, Math.sin(angle));
      put(r, Math.cos(angle), words);
    },
    one(Math.exp),
    one(Math.log),
    compare,
    two(Math.atan2),
    (r) => put(r, Number(BigInt.asIntN(64, long(r)))),
    (r) => put(r, Number(BigInt.asIntN(64, long(r))) / 2 ** (r[2] | 0)),
    (r) => put(r, Number(long(r))),
    (r) => put(r, Number(long(r)) / 2 ** (r[2] | 0)),
    (r) => putLong(r, toInt64(get(r, 0))),
    (r) => putLong(r, toInt64(scaled(r, words))),
    (r) => putLong(r, toUint64(get(r, 0))),
    (r) => putLong(r, toUint64(scaled(r, words))),
    (r) => put(r, get(r, 0), 0, !isDouble), // From one kind to the other
  ];
}

const nothing = () => {};
const reverse = (value) => {
  let out = 0;
  for (let i = 0; i < 32; ++i) {
    out = (out << 1) | ((value >>> i) & 1);
  }
  return out;
};
const ones = (value) => {
  let out = 0;
  for (let rest = value >>> 0; rest; rest &= rest - 1) {
    ++out;
  }
  return out;
};

function copy(r, core, mcu) {
  for (let i = 0; i < r[2]; ++i) {
    mcu.writeUint8(r[0] + i, mcu.readUint8(r[1] + i));
  }
  core.cycles += r[2];
}
function fill(r, core, mcu) {
  for (let i = 0; i < r[2]; ++i) {
    mcu.writeUint8(r[0] + i, r[1] & 0xff);
  }
  core.cycles += r[2];
}

/** By their codes. The flash is written at once, though the real one takes a while. */
const functions = {
  P3: (r) => (r[0] = ones(r[0])),
  R3: (r) => (r[0] = reverse(r[0])),
  L3: (r) => (r[0] = Math.clz32(r[0])),
  T3: (r) => (r[0] = r[0] ? 31 - Math.clz32(r[0] & -r[0]) : 32),
  MS: fill,
  S4: fill,
  MC: copy,
  C4: copy,
  IF: nothing,
  EX: nothing,
  FC: nothing,
  CX: nothing,
  RE: (r, core, mcu) => mcu.flash.fill(0xff, r[0], r[0] + r[1]),
  RP: (r, core, mcu) => {
    for (let i = 0; i < r[2]; ++i) {
      mcu.flash[r[0] + i] &= mcu.readUint8(r[1] + i);
    }
  },
  UB: () => stop('The program asked for the mode in which the chip is loaded over USB, so it ended there'),
};

/** What the breakpoints in the ROM do, by their numbers. */
const actions = [];

function makeRom() {
  const rom = new DataView(new ArrayBuffer(0x1000));
  let end = 0x20;
  const half = (value) => {
    rom.setUint16(end, value, true);
    end += 2;
  };
  const add = (action) => {
    const at = end;
    half(0xbe00 | actions.length); // Breakpoint
    half(0x4770); // Return
    actions.push(action);
    return at | 1;
  };
  const code = (name) => name.charCodeAt(0) | (name.charCodeAt(1) << 8);
  rom.setUint32(0, 0x20042000, true); // Stack
  rom.setUint32(4, kFlash | 1, true);
  rom.setUint32(0x10, 0x0301754d, true); // "Mu", then 1 and the version of the ROM
  rom.setUint16(
    0x18,
    add((r, core, mcu) => {
      for (let at = r[0]; mcu.readUint16(at); at += 4) {
        if (mcu.readUint16(at) === (r[1] & 0xffff)) {
          r[0] = mcu.readUint16(at + 2);
          return;
        }
      }
      r[0] = 0;
    }),
    true,
  );
  const places = Object.entries(functions).map(([name, action]) => [code(name), add(action)]);
  const tables = [false, true].map((isDouble) => {
    const list = arithmetic(isDouble).map(add);
    half(list.length);
    end = (end + 3) & ~3;
    rom.setUint16(end - 2, list.length, true);
    const at = end;
    for (const place of list) {
      half(place);
      half(0);
    }
    return at;
  });
  rom.setUint16(0x14, end, true);
  for (const [name, place] of places) {
    half(name);
    half(place);
  }
  half(0);
  rom.setUint16(0x16, end, true);
  half(code('SF'));
  half(tables[0]);
  half(code('SD'));
  half(tables[1]);
  half(0);
  return new Uint32Array(rom.buffer);
}
const rom = makeRom();

// --- The chip -------------------------------------------------------------------------------------

const quiet = { debug: nothing, info: nothing, warn: nothing, error: nothing };
const notes = new Set();
let newNotes = [];
let serial = [];
let mcu;
let isStopped;
let mustRestart = false;

function note(text) {
  if (!notes.has(text)) {
    notes.add(text);
    newNotes.push(text);
  }
}
function stop(text) {
  isStopped = true;
  note(text);
}

/** The flash keeps what the program wrote, and after a restart by the watchdog that keeps its registers too. */
function start() {
  const before = mcu;
  mcu = new RP2040();
  mcu.logger = quiet;
  mcu.loadBootrom(rom);
  mcu.flash.set(before ? before.flash : program);
  mcu.core.PC = kFlash;
  isStopped = false;
  mcu.onBreak = (number) => {
    const { core } = mcu;
    if (core.PC < 0x1000 && number < actions.length) {
      actions[number](core.registers, core, mcu);
      core.cycles += 40; // About what such a function takes
    } else {
      stop('The program stopped itself, as it does after an error');
    }
  };
  for (const uart of mcu.uart) {
    uart.onByte = (value) => serial.push(value);
  }
  new USBCDC(mcu.usbCtrl).onSerialData = (bytes) => serial.push(...bytes);
  const watchdog = mcu.peripherals[0x40058];
  if (before && mustRestart) {
    const { reason, scratchData } = before.peripherals[0x40058];
    watchdog.reason = reason;
    watchdog.scratchData.set(scratchData);
  }
  watchdog.onWatchdogTrigger = () => {
    mustRestart = true;
    watchdog.alarm.enable = false; // It would go off again at once.
    note('The watchdog of the chip started the program again');
  };
  // Only the first of the two cores is simulated. A message to the second one waits forever.
  const { sio } = mcu;
  const write = sio.writeUint32.bind(sio);
  const read = sio.readUint32.bind(sio);
  sio.writeUint32 = (offset, value) => {
    if (offset === 0x54) {
      note('The program uses the second core of the chip, which is not simulated');
      return;
    }
    write(offset, value);
  };
  sio.readUint32 = (offset) => (offset === 0x50 ? 2 : offset === 0x58 ? 0 : read(offset));
  mustRestart = false;
}

function setInputs(high, used) {
  for (let i = 0; i < kPins; ++i) {
    const pin = mcu.gpio[i];
    let level;
    if (used & (1 << i)) {
      level = (high & (1 << i)) !== 0;
    } else {
      const state = pin.value; // A pin that nothing is connected to follows itself.
      level = state === 1 || state === 3 || (state === 5 && pin.rawInputValue);
    }
    if (level !== pin.rawInputValue) {
      pin.setInputValue(level);
    }
  }
}

let rest = 0; // What the last instruction took too long, in nanoseconds
function run(nanoseconds) {
  let left = nanoseconds - rest;
  while (left > 0) {
    if (mustRestart) {
      start();
    }
    if (isStopped) {
      break;
    }
    const { core, clock } = mcu;
    let taken;
    if (core.waiting) {
      const next = clock.nanosToNextAlarm;
      taken = next > 0 ? Math.min(next, left) : left;
    } else {
      const before = core.cycles;
      core.executeInstruction();
      taken = ((core.cycles - before) * 1e9) / mcu.clkSys;
    }
    clock.tick(taken);
    left -= taken;
  }
  rest = isStopped ? 0 : -left;
}

function answer(request) {
  if (request.restart) {
    mustRestart = false; // Without power, the watchdog forgets everything.
    start();
    rest = 0;
    return {};
  }
  request.analog.forEach((value, i) => (mcu.adc.channelValues[i] = value));
  mcu.adc.channelValues[4] = 891; // 27 °C
  setInputs(request.high, request.used);
  run(request.run);
  const out = { pins: mcu.gpio.map((pin) => (isStopped ? 2 : pin.value)).join('') };
  if (serial.length) {
    out.serial = Buffer.from(serial).toString('latin1');
    serial = [];
  }
  if (newNotes.length) {
    out.note = newNotes.join('\n');
    newNotes = [];
  }
  return out;
}

start();
const socket = connect(Number(port), '127.0.0.1');
socket.setNoDelay(true);
socket.setEncoding('utf8');
let text = '';
socket.on('data', (part) => {
  text += part;
  for (let end = text.indexOf('\n'); end >= 0; end = text.indexOf('\n')) {
    const line = text.slice(0, end);
    text = text.slice(end + 1);
    let out;
    try {
      out = answer(JSON.parse(line));
    } catch (error) {
      out = { error: String(error?.message ?? error) };
    }
    socket.write(JSON.stringify(out) + '\n');
  }
});
socket.on('close', () => process.exit(0));
socket.on('error', () => process.exit(1));
