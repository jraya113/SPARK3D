// Programs for the tests of ESP32 chips, made by build_esp32_programs.sh. The chip starts them in
// place of the start program that ESP-IDF or the Arduino IDE adds. They use only the functions that
// each chip holds from the factory.
//
// GPIO5 changes every millisecond. GPIO4 has the resistor to the supply in the chip switched on,
// and GPIO18 repeats it. GPIO19 is high for a quarter of the time, 4883 times a second. The serial
// port gets "Ready", then on the ESP32-C3 a line with the measured value of GPIO2.
#include <stdint.h>

extern int esp_rom_printf(const char* format, ...);
extern void esp_rom_delay_us(uint32_t us);
extern void esp_rom_gpio_pad_select_gpio(uint32_t pin);
extern void esp_rom_gpio_connect_out_signal(uint32_t pin, uint32_t signal, _Bool invert, _Bool enableInvert);

#define REG(address) (*(volatile uint32_t*)(address))
#define FIELD(value, bit) ((uint32_t)(value) << (bit))

#if defined(ESP32)
#define GPIO 0x3FF44000
#define PULL_UP_OF_4() (REG(0x3FF48494) = FIELD(1, 27)) // This pin has its resistor among the analog pads.
#define INPUT_OF_4() (REG(0x3FF49048) |= FIELD(1, 9))
#define LEDC 0x3FF59000
#define LEDC_CHANNEL (LEDC + 0xA0)
#define LEDC_TIMER (LEDC + 0x160)
#define LEDC_CLOCK (LEDC + 0x190)
#define LEDC_SHIFT 1
#define LEDC_SOURCE FIELD(1, 25)
#define LEDC_SIGNAL 79
#define LEDC_ON() (REG(0x3FF000C0) |= FIELD(1, 11), REG(0x3FF000C4) &= ~FIELD(1, 11))
#elif defined(ESP32C6)
#define GPIO 0x60091000
#define PULL_UP_OF_4() (REG(0x60090014) |= FIELD(1, 8))
#define INPUT_OF_4() (REG(0x60090014) |= FIELD(1, 9))
#else
#define GPIO 0x60004000
#define PULL_UP_OF_4() (REG(0x60009014) |= FIELD(1, 8))
#define INPUT_OF_4() (REG(0x60009014) |= FIELD(1, 9))
#define LEDC 0x60019000
#define LEDC_CHANNEL LEDC
#define LEDC_TIMER (LEDC + 0xA0)
#define LEDC_CLOCK (LEDC + 0xD0)
#define LEDC_SHIFT 0
#define LEDC_SOURCE 0
#define LEDC_ON() (REG(0x600C0018 - LEDC_OLD) |= FIELD(1, 11), REG(0x600C0020 - LEDC_OLD) &= ~FIELD(1, 11))
#if defined(ESP32C3)
#define LEDC_OLD 8
#define LEDC_SIGNAL 45
#else
#define LEDC_OLD 0
#define LEDC_SIGNAL 73
#endif
#endif

// The delays count the clock. esp32sim runs the ESP32 at the clock that the program sets, here the
// 40 MHz of the start, and the others always at their highest one.
#if defined(ESP32)
extern uint32_t g_ticks_per_us_pro;
#define SET_CLOCK() (g_ticks_per_us_pro = 40)
#else
extern void esp_rom_set_cpu_ticks_per_us(uint32_t ticks);
#if defined(ESP32S3)
#define SET_CLOCK() esp_rom_set_cpu_ticks_per_us(240)
#else
#define SET_CLOCK() esp_rom_set_cpu_ticks_per_us(160)
#endif
#endif

static void StartPwm(void) {
#if defined(LEDC)
    LEDC_ON();
    REG(LEDC_CLOCK) = 1; // 80 MHz
    const uint32_t timer = 10 | FIELD(16 << 8, 4 + LEDC_SHIFT) | LEDC_SOURCE; // 1024 steps, each of 16 clocks
    REG(LEDC_TIMER) = timer | FIELD(1, 23 + LEDC_SHIFT);
    REG(LEDC_TIMER) = timer | FIELD(1, 25 + LEDC_SHIFT);
    REG(LEDC_CHANNEL + 4) = 0;
    REG(LEDC_CHANNEL + 8) = 256 << 4;
    REG(LEDC_CHANNEL + 12) = FIELD(1, 31) | FIELD(1, 30) | FIELD(1, 20) | FIELD(1, 10);
    REG(LEDC_CHANNEL) = FIELD(1, 2) | FIELD(1, 4);
    esp_rom_gpio_pad_select_gpio(19);
    REG(GPIO + 0x24) = FIELD(1, 19);
    esp_rom_gpio_connect_out_signal(19, LEDC_SIGNAL, 0, 0);
#endif
}

static void Measure(void) {
#if defined(ESP32C3)
    REG(0x600C0010) |= FIELD(1, 28);
    REG(0x600C0018) &= ~FIELD(1, 28);
    REG(0x60040054) = FIELD(2, 21) | FIELD(1, 20) | 15;
    const uint32_t sample = FIELD(1, 31) | FIELD(2, 25) | FIELD(3, 23);
    REG(0x60040020) = sample;
    REG(0x60040020) = sample | FIELD(1, 29);
    esp_rom_delay_us(50);
    esp_rom_printf("%d\n", (int)(REG(0x6004002C) & 0xFFF));
#endif
}

void Main(void) {
    SET_CLOCK();
    esp_rom_printf("Ready\n");
    esp_rom_gpio_pad_select_gpio(5);
    esp_rom_gpio_pad_select_gpio(18);
    esp_rom_gpio_pad_select_gpio(4);
    INPUT_OF_4();
    PULL_UP_OF_4();
    REG(GPIO + 0x24) = FIELD(1, 5) | FIELD(1, 18);
    StartPwm();
    Measure();
    for (int isOn = 1;; isOn = !isOn) {
        REG(GPIO + (isOn ? 0x8 : 0xC)) = FIELD(1, 5);
        for (int i = 0; i < 20; ++i) {
            REG(GPIO + (REG(GPIO + 0x3C) & FIELD(1, 4) ? 0x8 : 0xC)) = FIELD(1, 18);
            esp_rom_delay_us(50);
        }
    }
}
