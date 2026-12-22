// The boundary between SPARK3D's circuit program and simavr.
//
// simavr is written for GCC, and the circuit program is built with Microsoft's compiler on Windows.
// So simavr is in a shared library of its own, and only plain C types cross the boundary.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _WIN32
#define SPARK3D_AVR_API __declspec(dllexport)
#else
#define SPARK3D_AVR_API __attribute__((visibility("default")))
#endif

typedef struct spark3d_avr spark3d_avr;

/// What a pin does to the circuit.
enum spark3d_avr_pin_state {
    SPARK3D_AVR_FLOATING = 0,
    SPARK3D_AVR_PULLED_UP = 1,
    SPARK3D_AVR_LOW = 2,
    SPARK3D_AVR_HIGH = 3,
    SPARK3D_AVR_NO_PIN = 4
};

/// Makes a stopped chip with this program in its memory, or returns null when the chip is unknown
/// or the program does not fit.
typedef spark3d_avr* (*spark3d_avr_create_fn)(const char* chip, double hertz, const unsigned char* program, size_t size);
SPARK3D_AVR_API spark3d_avr* spark3d_avr_create(const char* chip, double hertz, const unsigned char* program, size_t size);

typedef void (*spark3d_avr_destroy_fn)(spark3d_avr* avr);
SPARK3D_AVR_API void spark3d_avr_destroy(spark3d_avr* avr);

/// Starts the program from its beginning, as after switching on.
typedef void (*spark3d_avr_reset_fn)(spark3d_avr* avr);
SPARK3D_AVR_API void spark3d_avr_reset(spark3d_avr* avr);

/// The supply, and the voltage that analog values are compared with.
typedef void (*spark3d_avr_set_supply_fn)(spark3d_avr* avr, double volts, double reference);
SPARK3D_AVR_API void spark3d_avr_set_supply(spark3d_avr* avr, double volts, double reference);

/// The voltage at a pin of port 'A' to 'L'. Pins that the program drives ignore it.
typedef void (*spark3d_avr_set_pin_fn)(spark3d_avr* avr, char port, int bit, double volts);
SPARK3D_AVR_API void spark3d_avr_set_pin(spark3d_avr* avr, char port, int bit, double volts);

/// The voltage at an input of the analog converter.
typedef void (*spark3d_avr_set_analog_fn)(spark3d_avr* avr, int channel, double volts);
SPARK3D_AVR_API void spark3d_avr_set_analog(spark3d_avr* avr, int channel, double volts);

/// Runs the program for this long. Returns 0 when it has ended or crashed.
typedef int (*spark3d_avr_run_fn)(spark3d_avr* avr, double seconds);
SPARK3D_AVR_API int spark3d_avr_run(spark3d_avr* avr, double seconds);

typedef int (*spark3d_avr_pin_fn)(const spark3d_avr* avr, char port, int bit);
SPARK3D_AVR_API int spark3d_avr_pin(const spark3d_avr* avr, char port, int bit);

/// Copies what the program has sent through its first serial port since the last call.
typedef size_t (*spark3d_avr_serial_fn)(spark3d_avr* avr, char* text, size_t size);
SPARK3D_AVR_API size_t spark3d_avr_serial(spark3d_avr* avr, char* text, size_t size);

#ifdef __cplusplus
}
#endif
