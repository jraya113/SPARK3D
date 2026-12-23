//! Lets the circuit program run the program of an ESP32 with esp32sim, which is written in Rust.
//! These are the functions that ../program/esp32_library.hpp loads.

use esp_periph::AnalogSource;
use esp_soc::{Machine, Soc, SocBus, Stop};
use std::os::raw::{c_char, c_int};
use std::panic::{catch_unwind, AssertUnwindSafe};

/// What one pin does to the circuit.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct PinState {
    /// 0: open, 1: driven to `level`, 2: switched on and off with the share `level` of the time
    /// high, `hertz` times a second, 3: driven to the part `level` of the supply
    drive: c_int,
    pull_up: c_int,
    pull_down: c_int,
    level: f64,
    hertz: f64,
}

const DRIVEN: c_int = 1;
const SWITCHED: c_int = 2;
const ANALOG: c_int = 3;

/// The chip-neutral part of a machine.
trait Chip {
    fn bus(&mut self) -> &mut dyn SocBus;
    fn boot(&mut self);
    fn run(&mut self, nanoseconds: f64) -> Result<(), String>;
    fn take_serial(&mut self) -> [Vec<u8>; 2];
    fn flash(&self) -> Vec<u8>;
    fn pin(&mut self, pin: u8) -> PinState;
}

struct Running<S: Soc> {
    machine: Machine<S>,
    left: f64, // Of a cycle
    is_classic: bool,
}

impl<S: Soc> Chip for Running<S> {
    fn bus(&mut self) -> &mut dyn SocBus {
        &mut self.machine.bus
    }

    fn boot(&mut self) {
        self.machine.boot_rom();
    }

    fn run(&mut self, nanoseconds: f64) -> Result<(), String> {
        let cycles = nanoseconds * 1e-9 * S::CPU_HZ as f64 + self.left;
        self.left = cycles.fract();
        // A run can go a few cycles too far. The next one is shorter then.
        let target = self.machine.bus.cycles() as f64 + cycles.floor();
        self.machine.max_cycles = target as u64;
        loop {
            match self.machine.run(u64::MAX) {
                Stop::Halted | Stop::MaxInsns => break,
                Stop::SwReset => {
                    self.machine.reboot();
                }
                Stop::Unimplemented(at, _) => return Err(format!("an instruction at {at:#x} is not known to the simulator")),
                Stop::Ebreak(at) | Stop::Breakpoint(at) => return Err(format!("it gave up at {at:#x}")),
                Stop::Exceptions(_) => return Err("it fails again and again".into()),
                other => return Err(format!("{other:?}")),
            }
        }
        self.left -= self.machine.bus.cycles() as f64 - target;
        Ok(())
    }

    fn take_serial(&mut self) -> [Vec<u8>; 2] {
        self.machine.drain_console();
        self.machine.console.all.clear();
        [std::mem::take(&mut self.machine.console.uart0), std::mem::take(&mut self.machine.console.usb)]
    }

    fn flash(&self) -> Vec<u8> {
        self.machine.flash_image().unwrap_or_default()
    }

    fn pin(&mut self, pin: u8) -> PinState {
        let bus = &mut self.machine.bus;
        let Some(state) = bus.gpio_state(pin) else { return PinState::default() };
        let mut out = PinState { pull_up: state.pull_up.into(), pull_down: state.pull_down.into(), ..PinState::default() };
        if self.is_classic {
            if let Some((up, down)) = classic::pulls(bus, pin) {
                out.pull_up = up.into();
                out.pull_down = down.into();
            }
            if let Some(level) = classic::converter(bus, pin) {
                return PinState { drive: ANALOG, level, ..PinState::default() };
            }
        }
        if !state.output_enable {
            return out;
        }
        out.drive = DRIVEN;
        out.level = f64::from(u8::from(state.output));
        if let Some((hertz, share)) = bus.pwm_output(pin) {
            out.drive = SWITCHED;
            out.level = f64::from(share) / 65535.0;
            out.hertz = hertz;
        }
        out
    }
}

/// The analog pads of the first ESP32. Their pulls and the converters to a voltage have registers
/// of their own (rtc_io_reg.h of ESP-IDF).
mod classic {
    use super::SocBus;

    const RTC_IO: u32 = 0x3ff4_8400;

    fn read<B: SocBus + ?Sized>(bus: &mut B, offset: u32) -> u32 {
        bus.read32_unpriced(RTC_IO + offset).unwrap_or(0)
    }

    pub fn pulls<B: SocBus + ?Sized>(bus: &mut B, pin: u8) -> Option<(bool, bool)> {
        let (offset, up) = match pin {
            25 => (0x84, 27),
            26 => (0x88, 27),
            32 => (0x8c, 22),
            33 => (0x8c, 27),
            4 => (0x94, 27),
            0 => (0x98, 27),
            2 => (0x9c, 27),
            15 => (0xa0, 27),
            13 => (0xa4, 27),
            12 => (0xa8, 27),
            14 => (0xac, 27),
            27 => (0xb0, 27),
            _ => return None,
        };
        let value = read(bus, offset);
        Some((value >> up & 1 != 0, value >> (up + 1) & 1 != 0))
    }

    /// The voltage that a converter gives, as a part of the supply.
    pub fn converter<B: SocBus + ?Sized>(bus: &mut B, pin: u8) -> Option<f64> {
        let offset = match pin {
            25 => 0x84,
            26 => 0x88,
            _ => return None,
        };
        let value = read(bus, offset);
        (value >> 18 & 1 != 0).then(|| f64::from(value >> 19 & 0xff) / 255.0)
    }
}

fn running<S: Soc + 'static>(mut machine: Machine<S>, flash: &[u8], rom: &[u8], is_classic: bool) -> Result<Box<dyn Chip>, String> {
    machine.bus.set_flash_size(flash.len());
    machine.console.capture = true;
    machine.console.mask = 0;
    machine.rt.enabled = false; // Its time is that of the circuit.
    machine.load_rom(rom)?;
    machine.write_flash(0, flash)?;
    let mut out = Box::new(Running { machine, left: 0.0, is_classic });
    out.boot();
    Ok(out)
}

/// `address` of the network interface: one that no maker uses.
const ADDRESS: [u8; 6] = [0x02, 0, 0, 0, 0, 0x01];

fn create(chip: u32, flash: &[u8], rom: &[u8]) -> Result<Box<dyn Chip>, String> {
    // The numbers that the programs of these chips carry
    match chip {
        0 => {
            let mut machine = esp32::machine(ADDRESS, flash.len());
            machine.bus.board = esp32::board::make_board("esp32dev").ok_or("no board")?;
            running(machine, flash, rom, true)
        }
        5 => running(esp32c3::machine(ADDRESS, flash.len()), flash, rom, false),
        9 => {
            let mut machine = esp32s3::machine(ADDRESS);
            machine.bus.board = esp32s3::board::make_board("none").ok_or("no board")?;
            running(machine, flash, rom, false)
        }
        13 => {
            let mut machine = esp32c6::machine(ADDRESS, flash.len());
            machine.bus.board = esp32c6::board::make_board("none").ok_or("no board")?;
            running(machine, flash, rom, false)
        }
        _ => Err("this kind of ESP32 is not known".into()),
    }
}

/// A chip and what it last said.
pub struct Handle {
    number: u32,
    rom: Vec<u8>,
    chip: Option<Box<dyn Chip>>,
    serial: [Vec<u8>; 2],
    error: Vec<u8>, // Ends with a zero
}

impl Handle {
    fn fail(&mut self, text: &str) {
        self.error = text.bytes().filter(|&b| b != 0).chain([0]).collect();
    }

    fn start(&mut self, flash: &[u8]) {
        match catch_unwind(AssertUnwindSafe(|| create(self.number, flash, &self.rom))) {
            Ok(Ok(chip)) => self.chip = Some(chip),
            Ok(Err(text)) => self.fail(&text),
            Err(_) => self.fail("the simulator failed at the start"),
        }
    }

    /// Runs `what` and keeps its error, also when the simulator gives up on something.
    fn guard<T: Default>(&mut self, what: impl FnOnce(&mut dyn Chip) -> Result<T, String>) -> T {
        let Some(mut chip) = self.chip.take() else { return T::default() };
        match catch_unwind(AssertUnwindSafe(|| what(chip.as_mut()))) {
            Ok(Ok(value)) => {
                self.chip = Some(chip);
                value
            }
            Ok(Err(text)) => {
                self.chip = Some(chip); // It still has text to give.
                self.fail(&text);
                T::default()
            }
            Err(cause) => {
                let text = cause.downcast_ref::<String>().cloned().or_else(|| cause.downcast_ref::<&str>().map(|t| t.to_string()));
                self.fail(&text.unwrap_or_else(|| "the simulator failed".into()));
                T::default()
            }
        }
    }
}

/// Starts a chip with the content of its flash memory. Never returns null.
///
/// # Safety
/// Both places must hold as many bytes as their sizes say.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_create(chip: u32, flash: *const u8, flash_size: usize, rom: *const u8, rom_size: usize) -> *mut Handle {
    std::panic::set_hook(Box::new(|_| {}));
    // SAFETY: The caller keeps the promise above.
    let (flash, rom) = unsafe { (std::slice::from_raw_parts(flash, flash_size), std::slice::from_raw_parts(rom, rom_size)) };
    let mut out = Box::new(Handle { number: chip, rom: rom.to_vec(), chip: None, serial: Default::default(), error: vec![0] });
    out.start(flash);
    Box::into_raw(out)
}

/// # Safety
/// `handle` must come from `spark3d_esp32_create` and is gone afterwards.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_destroy(handle: *mut Handle) {
    if !handle.is_null() {
        // SAFETY: The caller keeps the promise above.
        drop(unsafe { Box::from_raw(handle) });
    }
}

/// Why the chip cannot go on. Empty while it can.
///
/// # Safety
/// `handle` must be a living chip. The text stays valid until the next call.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_error(handle: *const Handle) -> *const c_char {
    // SAFETY: The caller keeps the promise above.
    unsafe { &*handle }.error.as_ptr().cast()
}

/// Lets time pass. Returns 0 when the chip cannot go on.
///
/// # Safety
/// `handle` must be a living chip.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_run(handle: *mut Handle, nanoseconds: f64) -> c_int {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    handle.guard(|chip| chip.run(nanoseconds).map(|()| 1))
}

/// Sets the level that the circuit gives a pin: 0, 1, or -1 for none.
///
/// # Safety
/// `handle` must be a living chip.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_set_pin(handle: *mut Handle, pin: u8, level: c_int) {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    handle.guard(|chip| {
        let bus = chip.bus();
        if level < 0 { bus.gpio_release_input(pin) } else { bus.gpio_set_input(pin, level != 0) }
        Ok(())
    });
}

/// Sets the voltage at an analog input.
///
/// # Safety
/// `handle` must be a living chip.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_set_analog(handle: *mut Handle, pin: u8, volts: f32) {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    handle.guard(|chip| {
        chip.bus().analog_set(pin, AnalogSource::Const(volts));
        Ok(())
    });
}

/// What a pin does to the circuit.
///
/// # Safety
/// `handle` must be a living chip.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_pin(handle: *mut Handle, pin: u8) -> PinState {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    handle.guard(|chip| Ok(chip.pin(pin)))
}

/// Switches the chip off and on again. Its flash memory keeps what the program wrote there.
///
/// # Safety
/// `handle` must be a living chip.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_restart(handle: *mut Handle) {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    let flash = handle.guard(|chip| Ok(chip.flash()));
    if handle.chip.take().is_some() {
        handle.start(&flash);
    }
}

/// What the program has written since the last call, to the serial port and, if `usb` is not 0, to the
/// USB port of the chip. Ask for the serial port first: that takes the text of both. The bytes stay valid until the next call.
///
/// # Safety
/// `handle` must be a living chip, and `size` a place for the number of bytes.
#[no_mangle]
pub unsafe extern "C" fn spark3d_esp32_serial(handle: *mut Handle, usb: c_int, size: *mut usize) -> *const u8 {
    // SAFETY: The caller keeps the promise above.
    let handle = unsafe { &mut *handle };
    if usb == 0 {
        handle.serial = handle.guard(|chip| Ok(chip.take_serial()));
    }
    let text = &handle.serial[usize::from(usb != 0)];
    // SAFETY: The caller keeps the promise above.
    unsafe { *size = text.len() };
    text.as_ptr()
}
