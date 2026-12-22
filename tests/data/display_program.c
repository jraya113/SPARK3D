// The test program of display_program.hpp. It runs on an ATmega328P at 16 MHz and writes to
//   a text display on wires: RS PB0, E PB1, D4 to D7 on PD4 to PD7
//   a text display behind a PCF8574 at the I2C address 0x27
//   an SSD1306 at the I2C address 0x3C
// While the button at PD2 (with pull-up) is pressed, the first display says so. PB3 sends a servo
// to 90 degrees.
// Built with: avr-gcc -mmcu=atmega328p -Os -o p.elf display_program.c
//             avr-objcopy -O ihex -R .eeprom p.elf p.hex
#define F_CPU 16000000UL
#include <avr/io.h>
#include <util/delay.h>

static void i2c_wait(void) {
    while (!(TWCR & 1 << TWINT)) {
    }
}
static void i2c_start(uint8_t address) {
    TWCR = 1 << TWINT | 1 << TWSTA | 1 << TWEN;
    i2c_wait();
    TWDR = address << 1;
    TWCR = 1 << TWINT | 1 << TWEN;
    i2c_wait();
}
static void i2c_byte(uint8_t value) {
    TWDR = value;
    TWCR = 1 << TWINT | 1 << TWEN;
    i2c_wait();
}
static void i2c_stop(void) {
    TWCR = 1 << TWINT | 1 << TWSTO | 1 << TWEN;
    while (TWCR & 1 << TWSTO) {
    }
}

static uint8_t on_wires;

static void half(uint8_t rs, uint8_t value) {
    if (on_wires) {
        PORTD = (PORTD & 0x0F) | (value & 0xF0);
        PORTB = (PORTB & ~1) | rs;
        PORTB |= 1 << 1;
        _delay_us(1);
        PORTB &= ~(1 << 1);
    } else {
        i2c_start(0x27);
        i2c_byte((value & 0xF0) | 0x08 | rs);
        i2c_byte((value & 0xF0) | 0x0C | rs);
        i2c_byte((value & 0xF0) | 0x08 | rs);
        i2c_stop();
    }
    _delay_us(40);
}
static void send(uint8_t rs, uint8_t value) {
    half(rs, value);
    half(rs, value << 4);
}
static void print(uint8_t place, const char* text) {
    send(0, 0x80 | place);
    while (*text) {
        send(1, *text++);
    }
}
static void start_text(void) {
    half(0, 0x30);
    half(0, 0x30);
    half(0, 0x30);
    half(0, 0x20);
    send(0, 0x28);
    send(0, 0x0C);
    send(0, 0x01);
    _delay_ms(1);
    send(0, 0x06);
}

int main(void) {
    DDRB = 1 << 0 | 1 << 1 | 1 << 3;
    DDRD = 0xF0;
    PORTD = 1 << 2;
    TWBR = 12;
    _delay_ms(2);

    on_wires = 1;
    start_text();
    print(0x00, "Hello SPARK3D");
    print(0x42, "Line 2");
    on_wires = 0;
    start_text();
    print(0x00, "25\xDF" "C");
    print(0x14, "third line");

    static const uint8_t start[] = {0x00, 0xAE, 0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0x21, 0, 127, 0x22, 0, 7, 0xAF};
    i2c_start(0x3C);
    for (uint8_t i = 0; i < sizeof(start); ++i) {
        i2c_byte(start[i]);
    }
    i2c_stop();
    i2c_start(0x3C);
    i2c_byte(0x40);
    for (uint16_t i = 0; i < 1024; ++i) { // A line along the left and the upper edge
        i2c_byte(i % 128 == 0 ? 0xFF : i < 128 ? 0x01 : 0x00);
    }
    i2c_stop();

    on_wires = 1;
    uint8_t was = 0;
    for (;;) {
        PORTB |= 1 << 3;
        _delay_us(1472);
        PORTB &= ~(1 << 3);
        _delay_ms(8);
        const uint8_t is = !(PIND & 1 << 2);
        if (is != was) {
            was = is;
            print(0x42, is ? "Pressed" : "Free   ");
        }
    }
}
