#include "avr_bridge.h"

#include "avr_adc.h"
#include "avr_ioport.h"
#include "avr_timer.h"
#include "avr_twi.h"
#include "avr_uart.h"
#include "sim_avr.h"
#include "sim_core_decl.h"

#include <stdlib.h>
#include <string.h>

#define PORTS 12 // 'A' to 'L'
#define ANALOG 16
#define TIMER_PINS 32
#define SERIAL_SIZE 65536
#define WATCHED_PINS 32

// A pin that a timer can drive in place of the port.
struct timer_pin {
    const avr_timer_t* timer;
    int comp;
    int port;
    int bit;
    int level;
};

struct watched_pin {
    spark3d_avr* self;
    char port;
    int bit;
    int number;
};

struct spark3d_avr {
    avr_t* avr;
    double hertz;
    double cycles; // How far the program should be, with the part of a cycle that is still open
    double volts;
    uint8_t has_port[PORTS];
    struct timer_pin timer_pins[TIMER_PINS];
    int timer_pin_count;
    int8_t input[PORTS][8]; // Level that was last put on each pin, or -1
    int analog[ANALOG];
    char serial[SERIAL_SIZE];
    size_t serial_length;
    spark3d_avr_listener listener;
    void* listener_user;
    struct watched_pin watched_pins[WATCHED_PINS];
    int watched_pin_count;
    uint8_t on_i2c[128]; // Addresses that answer
    int is_i2c_watched;
    int selected; // The address that the transfer is for, or -1
};

static void quiet(avr_t* avr, const int level, const char* format, va_list list) {
    (void)avr;
    (void)level;
    (void)format;
    (void)list;
}

static void never_wait(avr_t* avr, avr_cycle_count_t cycles) {
    (void)avr;
    (void)cycles;
}

static void on_timer_pin(struct avr_irq_t* irq, uint32_t value, void* param) {
    struct timer_pin* pin = param;
    (void)irq;
    pin->level = (value & 0xff) != 0;
}

static void find_timer_pins(spark3d_avr* self) {
    for (avr_io_t* io = self->avr->io_port; io; io = io->next) {
        if (strcmp(io->kind, "timer") != 0) {
            continue;
        }
        const avr_timer_t* timer = (const avr_timer_t*)io;
        for (int comp = 0; comp < AVR_TIMER_COMP_COUNT; ++comp) {
            for (avr_io_t* other = self->avr->io_port; other && timer->comp[comp].com_pin.reg; other = other->next) {
                const avr_ioport_t* port = (const avr_ioport_t*)other;
                if (strcmp(other->kind, "port") == 0 && port->r_port == timer->comp[comp].com_pin.reg && port->name >= 'A' &&
                    port->name < 'A' + PORTS && self->timer_pin_count < TIMER_PINS) {
                    struct timer_pin* pin = &self->timer_pins[self->timer_pin_count++];
                    pin->timer = timer;
                    pin->comp = comp;
                    pin->port = port->name - 'A';
                    pin->bit = (int)timer->comp[comp].com_pin.bit;
                    avr_irq_register_notify(io->irq + TIMER_IRQ_OUT_COMP + comp, on_timer_pin, pin);
                }
            }
        }
    }
}

/// The level that a timer gives a pin, or -1 when the port drives it.
static int timer_level(const spark3d_avr* self, int port, int bit) {
    for (int i = 0; i < self->timer_pin_count; ++i) {
        const struct timer_pin* pin = &self->timer_pins[i];
        if (pin->port != port || pin->bit != bit) {
            continue;
        }
        const avr_timer_comp_t* comp = &pin->timer->comp[pin->comp];
        const int mode = avr_regbit_get(self->avr, comp->com);
        if (mode == avr_timer_com_normal) {
            continue;
        }
        const uint8_t* data = self->avr->data;
        const unsigned compare = data[comp->r_ocr] | (comp->r_ocrh ? (unsigned)data[comp->r_ocrh] << 8 : 0U);
        // At 100 % the pin never changes on a real chip. simavr would give the opposite level.
        if (pin->timer->mode.kind == avr_timer_wgm_fast_pwm && mode != avr_timer_com_toggle && compare >= pin->timer->tov_top &&
            !(pin->comp == AVR_TIMER_COMPA && pin->timer->mode.top == avr_timer_wgm_reg_ocra)) {
            return mode == avr_timer_com_clear;
        }
        return pin->level;
    }
    return -1;
}

static void on_serial(struct avr_irq_t* irq, uint32_t value, void* param) {
    spark3d_avr* self = param;
    (void)irq;
    if (self->serial_length < SERIAL_SIZE) {
        self->serial[self->serial_length++] = (char)value;
    }
}

static void forget_inputs(spark3d_avr* self) {
    memset(self->input, -1, sizeof(self->input));
    for (int i = 0; i < ANALOG; ++i) {
        self->analog[i] = -1;
    }
}

// In place of avr_make_mcu_by_name(). That one reads past the names of a chip that has four of them,
// into whatever the linker put next, and so can return the ATmega324 for "atmega328p".
static avr_t* make_chip(const char* name) {
    for (int i = 0; avr_kind[i]; ++i) {
        const size_t count = sizeof(avr_kind[i]->names) / sizeof(avr_kind[i]->names[0]);
        for (size_t j = 0; j < count && avr_kind[i]->names[j]; ++j) {
            if (strcmp(avr_kind[i]->names[j], name) == 0) {
                return avr_kind[i]->make();
            }
        }
    }
    return NULL;
}

spark3d_avr* spark3d_avr_create(const char* chip, double hertz, const unsigned char* program, size_t size) {
    avr_global_logger_set(quiet);
    avr_t* avr = make_chip(chip);
    if (!avr) {
        return NULL;
    }
    avr_init(avr);
    if (size == 0 || size > (size_t)avr->flashend + 1) {
        avr_terminate(avr);
        free(avr);
        return NULL;
    }
    spark3d_avr* self = calloc(1, sizeof(*self));
    self->avr = avr;
    self->hertz = hertz;
    avr->frequency = (uint32_t)hertz;
    avr->sleep = never_wait; // The circuit sets the pace, not the clock of this computer.
    avr->log = LOG_NONE;
    avr_loadcode(avr, (uint8_t*)program, (uint32_t)size, 0);
    avr->codeend = avr->flashend;

    for (int port = 0; port < PORTS; ++port) {
        avr_ioport_state_t state;
        if (avr_ioctl(avr, AVR_IOCTL_IOPORT_GETSTATE('A' + port), &state) != 0) {
            continue;
        }
        self->has_port[port] = 1;
    }
    find_timer_pins(self);
    // Without this, simavr also writes the serial output of the program to the terminal.
    uint32_t flags = 0;
    if (avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &flags) == 0) {
        flags &= ~(uint32_t)AVR_UART_FLAG_STDIO;
        avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &flags);
        avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT), on_serial, self);
    }
    forget_inputs(self);
    self->selected = -1;
    return self;
}

void spark3d_avr_destroy(spark3d_avr* self) {
    if (self) {
        avr_terminate(self->avr);
        free(self->avr);
        free(self);
    }
}

void spark3d_avr_reset(spark3d_avr* self) {
    avr_reset(self->avr);
    self->cycles = (double)self->avr->cycle;
    for (int i = 0; i < self->timer_pin_count; ++i) {
        self->timer_pins[i].level = 0;
    }
    forget_inputs(self);
}

void spark3d_avr_set_supply(spark3d_avr* self, double volts, double reference) {
    self->volts = volts;
    self->avr->vcc = self->avr->avcc = (uint32_t)(volts * 1000.0 + 0.5);
    self->avr->aref = (uint32_t)(reference * 1000.0 + 0.5);
}

void spark3d_avr_set_pin(spark3d_avr* self, char port, int bit, double volts) {
    const int p = port - 'A';
    if (p < 0 || p >= PORTS || bit < 0 || bit > 7 || !self->has_port[p]) {
        return;
    }
    avr_ioport_state_t state;
    if (avr_ioctl(self->avr, AVR_IOCTL_IOPORT_GETSTATE(port), &state) != 0 || (state.ddr & (1 << bit))) {
        self->input[p][bit] = -1;
        return;
    }
    // Between the two limits an input keeps its level.
    const int level = volts > 0.6 * self->volts ? 1 : volts < 0.3 * self->volts ? 0 : self->input[p][bit];
    if (level >= 0) {
        // Every time, because switching the pull-up on makes simavr take the pin for high. It
        // passes over a level that the pin has already.
        self->input[p][bit] = (int8_t)level;
        avr_raise_irq(avr_io_getirq(self->avr, AVR_IOCTL_IOPORT_GETIRQ(port), bit), (uint32_t)level);
    }
}

void spark3d_avr_set_analog(spark3d_avr* self, int channel, double volts) {
    if (channel < 0 || channel >= ANALOG) {
        return;
    }
    const int millivolts = volts > 0.0 ? (int)(volts * 1000.0 + 0.5) : 0;
    if (millivolts != self->analog[channel]) {
        self->analog[channel] = millivolts;
        avr_irq_t* irq = avr_io_getirq(self->avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + channel);
        if (irq) {
            avr_raise_irq(irq, (uint32_t)millivolts);
        }
    }
}

int spark3d_avr_run(spark3d_avr* self, double seconds) {
    self->cycles += seconds * self->hertz;
    while ((double)self->avr->cycle < self->cycles) {
        // Keeps the program from running past the time of the circuit. Only a sleeping one can, up to its next timer.
        self->avr->run_cycle_limit = (avr_cycle_count_t)(self->cycles - (double)self->avr->cycle) + 1;
        const int state = avr_run(self->avr);
        if (state == cpu_Done || state == cpu_Crashed) {
            return 0;
        }
    }
    return 1;
}

int spark3d_avr_pin(const spark3d_avr* self, char port, int bit) {
    const int p = port - 'A';
    avr_ioport_state_t state;
    if (p < 0 || p >= PORTS || bit < 0 || bit > 7 || !self->has_port[p] ||
        avr_ioctl(self->avr, AVR_IOCTL_IOPORT_GETSTATE(port), &state) != 0) {
        return SPARK3D_AVR_NO_PIN;
    }
    if (state.ddr & (1 << bit)) {
        const int timer = timer_level(self, p, bit);
        const int level = timer >= 0 ? timer : (state.port >> bit) & 1;
        return level ? SPARK3D_AVR_HIGH : SPARK3D_AVR_LOW;
    }
    return state.port & (1 << bit) ? SPARK3D_AVR_PULLED_UP : SPARK3D_AVR_FLOATING;
}

size_t spark3d_avr_serial(spark3d_avr* self, char* text, size_t size) {
    const size_t length = self->serial_length < size ? self->serial_length : size;
    memcpy(text, self->serial, length);
    memmove(self->serial, self->serial + length, self->serial_length - length);
    self->serial_length -= length;
    return length;
}

void spark3d_avr_listen(spark3d_avr* self, spark3d_avr_listener listener, void* user) {
    self->listener = listener;
    self->listener_user = user;
}

static void on_watched_pin(struct avr_irq_t* irq, uint32_t value, void* param) {
    const struct watched_pin* pin = param;
    spark3d_avr* self = pin->self;
    avr_ioport_state_t state;
    (void)irq;
    if (self->listener && avr_ioctl(self->avr, AVR_IOCTL_IOPORT_GETSTATE(pin->port), &state) == 0 && (state.ddr & (1 << pin->bit))) {
        self->listener(self->listener_user, SPARK3D_AVR_PIN_CHANGED, pin->number, (value & 0xff) != 0);
    }
}

void spark3d_avr_watch_pin(spark3d_avr* self, char port, int bit, int number) {
    const int p = port - 'A';
    if (p < 0 || p >= PORTS || bit < 0 || bit > 7 || !self->has_port[p] || self->watched_pin_count == WATCHED_PINS) {
        return;
    }
    struct watched_pin* pin = &self->watched_pins[self->watched_pin_count++];
    pin->self = self;
    pin->port = port;
    pin->bit = bit;
    pin->number = number;
    avr_irq_register_notify(avr_io_getirq(self->avr, AVR_IOCTL_IOPORT_GETIRQ(port), bit), on_watched_pin, pin);
}

static void on_i2c(struct avr_irq_t* irq, uint32_t value, void* param) {
    spark3d_avr* self = param;
    avr_twi_msg_irq_t message;
    avr_irq_t* answer = avr_io_getirq(self->avr, AVR_IOCTL_TWI_GETIRQ(0), TWI_IRQ_INPUT);
    (void)irq;
    message.u.v = value;
    const int msg = message.u.twi.msg;
    if (msg & TWI_COND_STOP) {
        self->selected = -1;
    }
    if (msg & TWI_COND_START) {
        const int address = message.u.twi.addr >> 1;
        self->selected = self->on_i2c[address] ? address : -1;
        if (self->selected >= 0) {
            avr_raise_irq(answer, avr_twi_irq_msg(TWI_COND_ACK, message.u.twi.addr, 1));
            if (self->listener) {
                self->listener(self->listener_user, SPARK3D_AVR_I2C_START, address, 0);
            }
        }
    }
    if (self->selected >= 0 && (msg & TWI_COND_WRITE)) {
        avr_raise_irq(answer, avr_twi_irq_msg(TWI_COND_ACK, message.u.twi.addr, 1));
        if (self->listener) {
            self->listener(self->listener_user, SPARK3D_AVR_I2C_BYTE, self->selected, message.u.twi.data);
        }
    }
    if (self->selected >= 0 && (msg & TWI_COND_READ)) {
        avr_raise_irq(answer, avr_twi_irq_msg(TWI_COND_READ, message.u.twi.addr, 0));
    }
}

void spark3d_avr_watch_i2c(spark3d_avr* self, int address) {
    avr_irq_t* output = avr_io_getirq(self->avr, AVR_IOCTL_TWI_GETIRQ(0), TWI_IRQ_OUTPUT);
    if (address < 0 || address > 127 || !output) {
        return;
    }
    self->on_i2c[address] = 1;
    if (!self->is_i2c_watched) {
        self->is_i2c_watched = 1;
        avr_irq_register_notify(output, on_i2c, self);
    }
}
