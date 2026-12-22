// The test program of device_program.hpp. It runs on an ATmega328P at 16 MHz:
//   PB5  switches every millisecond
//   PD6  PWM that holds 2.5 V on ADC0 (PC0)
//   PD5  high for good, through a PWM of 100 %
//   PB0  low while the button at PD2 (with pull-up) is up, high while it is pressed
//   TXD  sends "ready"
// Built with: avr-gcc -mmcu=atmega328p -Os -o p.elf device_program.c
//             avr-objcopy -O ihex -R .eeprom p.elf p.hex
#define F_CPU 16000000UL
#include <avr/interrupt.h>
#include <avr/io.h>

ISR(TIMER1_COMPA_vect) {
    PINB = 1 << 5;
}

int main(void) {
    DDRB = 1 << 5 | 1 << 0;
    DDRD = 1 << 6 | 1 << 5;
    PORTD = 1 << 2;
    TCCR0A = 1 << COM0A1 | 1 << COM0B1 | 1 << WGM01 | 1 << WGM00;
    TCCR0B = 1 << CS00;
    OCR0B = 255;
    TCCR1B = 1 << WGM12 | 1 << CS11;
    OCR1A = 1999;
    TIMSK1 = 1 << OCIE1A;
    ADMUX = 1 << REFS0;
    ADCSRA = 1 << ADEN | 7 << ADPS0;
    UBRR0L = 8; // 115200 baud
    UCSR0B = 1 << TXEN0;
    for (const char* c = "ready\n"; *c; ++c) {
        while (!(UCSR0A & 1 << UDRE0)) {
        }
        UDR0 = *c;
    }
    sei();
    int32_t sum = 0;
    for (;;) {
        ADCSRA |= 1 << ADSC;
        while (ADCSRA & 1 << ADSC) {
        }
        const int error = 512 - (int)ADC;
        sum += error;
        sum = sum < 0 ? 0 : sum > 16320 ? 16320 : sum;
        const int32_t duty = (sum >> 6) + (error >> 2);
        OCR0A = duty < 0 ? 0 : duty > 255 ? 255 : duty;
        if (PIND & 1 << 2) {
            PORTB &= ~(1 << 0);
        } else {
            PORTB |= 1 << 0;
        }
    }
}
