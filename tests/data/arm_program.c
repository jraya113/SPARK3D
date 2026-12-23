// The test programs of ../arm_programs.hpp, one for each kind of chip. Each one
//   sends "Ready" through its first serial port,
//   turns the pin LED on and off each millisecond, by the clock of the chip,
//   gives the level of the pin BUTTON (input with pull-up) on the pin ECHO,
//   and where the chip has an analog input here, sends its value once a millisecond has passed,
//   and makes a signal of 25 % with a timer on the pin PWM.
// Built with arm.ld: see build_arm_programs.sh.
#include <stdint.h>

#define R(address) (*(volatile uint32_t*)(uintptr_t)(address))

static void start(void);
static void led(int on);
static int button(void);
static void echo(int on);
static void put(char c);
static void wait(void); // For the next millisecond
static int analog(void);

static void text(const char* s) {
    while (*s) {
        put(*s++);
    }
}

static void number(int value) {
    for (int place = 1000; place > 0; place /= 10) {
        put((char)('0' + value / place % 10));
    }
    put('\n');
}

__attribute__((used, noreturn)) void run(void) {
    start();
    text("Ready\n");
    int on = 0;
    for (int count = 0;; ++count) {
        wait();
        on = !on;
        led(on);
        if (count == 2) {
            const int value = analog();
            if (value >= 0) {
                number(value);
            }
        }
        for (int i = 0; i < 20; ++i) {
            echo(button());
        }
    }
}

#if defined(RP2040)
// The chip only starts a program whose first 252 bytes have the check value behind them, which
// build_arm_programs.sh writes. These here go on with the program itself.
__attribute__((section(".first"), naked, used)) void begin(void) {
    __asm__(".syntax unified\n ldr r0, =0x10000100\n ldr r1, =0xE000ED08\n str r0, [r1]\n ldmia r0!, {r1, r2}\n msr msp, r1\n bx r2\n"
            ".ltorg\n .balign 256");
}
#endif
#if defined(__arm__)
extern uint32_t stack_top;
__attribute__((section(".start"), used)) void* const vectors[] = {&stack_top, (void*)run};
static void systick(uint32_t ticks) {
    R(0xE000E014) = ticks - 1;
    R(0xE000E018) = 0;
    R(0xE000E010) = 5;
}
static void wait(void) {
    while (!(R(0xE000E010) & 0x10000)) {
    }
}
#else
__attribute__((section(".start"), naked, used)) void begin(void) {
    __asm__("la sp, stack_top\n j run");
}
#endif

#if defined(STM32F103) || defined(STM32F072) || defined(STM32G071)
// As the libraries of the chip maker do it: they wait until the clocks are ready and read back what they wrote.
static void clocks(uint32_t settings, uint32_t source, uint32_t shown, uint32_t multiplier) {
    R(0x40022000) = 1;
    while ((R(0x40022000) & 7) != 1) {
    }
    R(0x40021000) |= 1 << 16; // Crystal
    while (!(R(0x40021000) & 1 << 17)) {
    }
    R(settings) = multiplier;
    R(0x40021000) |= 1 << 24; // Multiplied
    while (!(R(0x40021000) & 1 << 25)) {
    }
    R(source) |= 2;
    while ((R(source) & 3 * shown) != 2 * shown || (R(settings) & multiplier) != multiplier) {
    }
}
#endif

#if defined(STM32F103) // LED PC13, BUTTON PB0, ECHO PB1, analog PA1, PWM PA2 (TIM2), 72 MHz
static void start(void) {
    clocks(0x40021004, 0x40021004, 4, 7 << 18 | 1 << 16);
    R(0x40021018) |= 0x21D;
    R(0x4002101C) |= 1;
    R(0x40010800) = 0x44444B04;
    R(0x40010C00) = 0x44444428;
    R(0x40010C10) = 1; // Pull-up
    R(0x40011004) = 0x44244444;
    R(0x40010804) = 0x444444B4;
    R(0x40013808) = 0x271;
    R(0x4001380C) = 0x2008;
    R(0x40012408) = 1; // Converter on
    R(0x40012434) = 1; // Channel 1
    R(0x40000028) = 71; // 1 MHz
    R(0x4000002C) = 199;
    R(0x4000003C) = 50;
    R(0x4000001C) = 0x60;
    R(0x40000020) = 0x100;
    R(0x40000000) = 1;
    systick(72000);
}
static void led(int on) { R(0x40011010) = on ? 1 << 13 : 1 << 29; }
static int button(void) { return R(0x40010C08) & 1; }
static void echo(int on) { R(0x40010C10) = on ? 2 : 2 << 16; }
static void put(char c) {
    while (!(R(0x40013800) & 0x80)) {
    }
    R(0x40013804) = c;
}
static int analog(void) {
    R(0x40012408) = 1 | 1 << 22 | 7 << 17 | 1 << 20;
    while (!(R(0x40012400) & 2)) {
    }
    return R(0x4001244C);
}

#elif defined(STM32F407) || defined(STM32F746) // LED PD12, BUTTON PB0, ECHO PB1, analog PA1, PWM PA2 (TIM2), 84 MHz
static void start(void) {
    R(0x40023830) |= 0xF;
    R(0x40023840) |= 1;
    R(0x40023844) |= 0x110;
    R(0x40020000) = 0xA828002C; // PA1 analog, PA2 and PA9 for parts of the chip
    R(0x40020020) = 0x100;
    R(0x40020024) = 0x70;
    R(0x40020400) = 0x284;
    R(0x4002040C) = 0x101; // Pull-up
    R(0x40020C00) = 0x01000000;
#if defined(STM32F407)
    R(0x40011008) = 0x2D9;
    R(0x4001100C) = 0x2008;
#else
    R(0x4001100C) = 0x2D9;
    R(0x40011000) = 9;
#endif
    R(0x40012008) = 1;
    R(0x40012034) = 1;
    R(0x40000028) = 83; // 1 MHz
    R(0x4000002C) = 199;
    R(0x4000003C) = 50;
    R(0x4000001C) = 0x60;
    R(0x40000020) = 0x100;
    R(0x40000000) = 1;
    systick(84000);
}
static void led(int on) { R(0x40020C18) = on ? 1 << 12 : 1 << 28; }
static int button(void) { return R(0x40020410) & 1; }
static void echo(int on) { R(0x40020418) = on ? 2 : 2 << 16; }
#if defined(STM32F407)
static void put(char c) {
    while (!(R(0x40011000) & 0x80)) {
    }
    R(0x40011004) = c;
}
#else
static void put(char c) {
    while (!(R(0x4001101C) & 0x80)) {
    }
    R(0x40011028) = c;
}
#endif
static int analog(void) {
    R(0x40012008) = 1 | 1 << 30;
    while (!(R(0x40012000) & 2)) {
    }
    return R(0x4001204C);
}

#elif defined(STM32G071) || defined(STM32F072) // LED PA5, BUTTON PB0, ECHO PB1, analog PA1, PWM PA6 (TIM3), 48 MHz
#if defined(STM32G071)
#define PORT 0x50000000
#else
#define PORT 0x48000000
#endif
static void start(void) {
#if defined(STM32G071)
    clocks(0x4002100C, 0x40021008, 8, 0x20000C03);
    R(0x40021034) |= 3;
    R(0x4002103C) |= 2;
    R(0x40021040) |= 0x104000;
#else
    clocks(0x40021004, 0x40021004, 4, 4 << 18 | 1 << 16);
    R(0x40021014) |= 0x60000;
    R(0x40021018) |= 0x4200;
    R(0x4002101C) |= 2;
#endif
    R(PORT) = 0xA828240C | 0x2000; // PA1 analog, PA5 output, PA6 and PA9 for parts of the chip
    R(PORT) = (R(PORT) & ~0x3C00U) | 0x2400;
    R(PORT + 0x20) = 0x01000000;
    R(PORT + 0x24) = 0x10;
    R(PORT + 0x400) = 4;
    R(PORT + 0x40C) = 1; // Pull-up
    R(0x4001380C) = 416;
    R(0x40013800) = 9;
    R(0x40000428) = 47; // 1 MHz
    R(0x4000042C) = 199;
    R(0x40000434) = 50;
    R(0x40000418) = 0x60;
    R(0x40000420) = 1;
    R(0x40000400) = 1;
    systick(48000);
}
static void led(int on) { R(PORT + 0x18) = on ? 1 << 5 : 1 << 21; }
static int button(void) { return R(PORT + 0x410) & 1; }
static void echo(int on) { R(PORT + 0x418) = on ? 2 : 2 << 16; }
static void put(char c) {
    while (!(R(0x4001381C) & 0x80)) {
    }
    R(0x40013828) = c;
}
static int analog(void) {
#if defined(STM32G071)
    R(0x40012408) = 1 << 28; // Its own voltage regulator
    R(0x4001240C) = 1 << 21; // The channels are a list that ends with 15
    R(0x40012428) = 0xFFFFFFF1;
#else
    R(0x40012428) = 2; // Channel 1
#endif
    R(0x40012408) |= 1;
    while (!(R(0x40012400) & 1)) {
    }
    R(0x40012408) |= 4;
    while (!(R(0x40012400) & 4)) {
    }
    return R(0x40012440);
}

#elif defined(NRF52840) // LED P0.13, BUTTON P0.11, ECHO P1.02, 64 MHz
static void start(void) {
    R(0x50000734) = 3;
    R(0x5000072C) = 3 << 2; // Pull-up
    R(0x50000A08) = 3;
    R(0x40002500) = 8; // With direct access to the memory, the only way that Renode knows
    R(0x40002524) = 0x1D7E000;
    systick(64000);
}
static void led(int on) { R(on ? 0x50000508 : 0x5000050C) = 1 << 13; }
static int button(void) { return R(0x50000510) >> 11 & 1; }
static void echo(int on) { R(on ? 0x50000808 : 0x5000080C) = 1 << 2; }
static void put(char c) {
    static volatile char text; // Not on a stack that ends before the character has been sent
    text = c;
    R(0x40002120) = 0;
    R(0x40002544) = (uint32_t)(uintptr_t)&text;
    R(0x40002548) = 1;
    R(0x40002008) = 1;
    while (!R(0x40002120)) {
    }
}
static int analog(void) { return -1; }

#elif defined(RP2040) // LED GPIO25, BUTTON GPIO14, ECHO GPIO15, analog GPIO27, PWM GPIO16, 125 MHz
#define PIN(number) R(0x40014004 + 8 * (number))
#define PAD(number) R(0x4001C004 + 4 * (number))
#define HALF(address) (*(volatile uint16_t*)(uintptr_t)(address))
static void start(void) {
    const uint32_t parts = 1 << 0 | 1 << 5 | 1 << 8 | 1 << 12 | 1 << 14 | 1 << 22;
    R(0x4000F000) = parts; // Ends their reset
    while ((R(0x4000C008) & parts) != parts) {
    }
    R(0x40024000) = 0xFABAA0; // Crystal, 12 MHz
    while (!(R(0x40024004) >> 31)) {
    }
    R(0x40008030) = 2;
    R(0x40028000) = 1; // Multiplied by 125, then divided by 6 and 2
    R(0x40028008) = 125;
    R(0x4002B004) = 1 << 0 | 1 << 5;
    while (!(R(0x40028000) >> 31)) {
    }
    R(0x4002800C) = 6 << 16 | 2 << 12;
    R(0x4002B004) = 1 << 3;
    R(0x4000803C) = 1;
    R(0x40008048) = 1 << 11; // Clocks of the serial port and of the converter
    R(0x40008060) = 1 << 11;
    // A function that the ROM of the chip has: the number of ones
    typedef uint32_t (*Count)(uint32_t);
    typedef void* (*Find)(uint16_t*, uint32_t);
    const Find find = (Find)(uintptr_t)HALF(0x18);
    const Count count = (Count)find((uint16_t*)(uintptr_t)HALF(0x14), 'P' | '3' << 8);
    while (count(0xF0F00001) != 9) {
    }
    PAD(14) = 0x48; // Pull-up
    PAD(27) = 0x80;
    PIN(14) = PIN(15) = PIN(25) = 5;
    PIN(16) = 4;
    PIN(0) = 2;
    R(0xD0000024) = 1 << 15 | 1 << 25;
    R(0x40034024) = 67;
    R(0x40034028) = 52;
    R(0x4003402C) = 0x70;
    R(0x40034030) = 0x301;
    R(0x40050004) = 125 << 4; // 1 MHz
    R(0x40050010) = 199;
    R(0x4005000C) = 50;
    R(0x40050000) = 1;
    systick(125000);
}
static void led(int on) { R(on ? 0xD0000014 : 0xD0000018) = 1 << 25; }
static int button(void) { return R(0xD0000004) >> 14 & 1; }
static void echo(int on) { R(on ? 0xD0000014 : 0xD0000018) = 1 << 15; }
static void put(char c) {
    while (R(0x40034018) & 0x20) {
    }
    R(0x40034000) = c;
}
static int analog(void) {
    R(0x4004C000) = 1;
    while (!(R(0x4004C000) & 0x100)) {
    }
    R(0x4004C000) = 1 << 12 | 5; // Channel 1
    while (!(R(0x4004C000) & 0x100)) {
    }
    return R(0x4004C004);
}

#elif defined(FE310) // LED GPIO_5, BUTTON GPIO_9, ECHO GPIO_10
static uint32_t next;
static void start(void) {
    R(0x10012004) = 1 << 9;
    R(0x10012010) = 1 << 9; // Pull-up
    R(0x10012008) = 1 << 5 | 1 << 10;
    R(0x10013008) = 1;
    next = R(0x0200BFF8);
}
static void wait(void) { // The clock of the time of day has 32768 ticks in a second.
    next += 33;
    while ((int32_t)(R(0x0200BFF8) - next) < 0) {
    }
}
static void led(int on) { R(0x1001200C) = (R(0x1001200C) & ~(1U << 5)) | (uint32_t)on << 5; }
static int button(void) { return R(0x10012000) >> 9 & 1; }
static void echo(int on) { R(0x1001200C) = (R(0x1001200C) & ~(1U << 10)) | (uint32_t)on << 10; }
static void put(char c) {
    while (R(0x10013000) & 0x80000000) {
    }
    R(0x10013000) = c;
}
static int analog(void) { return -1; }
#endif
