#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <type_traits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

/// The library that runs programs of ESP32 chips: ../esp32/src/lib.rs, which says what the functions
/// do. It is loaded only when a circuit has such a chip, and stays until the program ends.
struct Esp32Library {
    struct Chip;
    struct PinState {
        enum Drive : int { Open, Driven, Switched, Analog };
        int drive;
        int pullUp;
        int pullDown;
        double level;
        double hertz;
    };

    Chip* (*create)(std::uint32_t chip, const std::uint8_t* flash, std::size_t flashSize, const std::uint8_t* rom, std::size_t romSize) = nullptr;
    void (*destroy)(Chip*) = nullptr;
    void (*restart)(Chip*) = nullptr;
    const char* (*error)(const Chip*) = nullptr;
    int (*run)(Chip*, double nanoseconds) = nullptr;
    void (*setPin)(Chip*, std::uint8_t pin, int level) = nullptr;
    void (*setAnalog)(Chip*, std::uint8_t pin, float volts) = nullptr;
    PinState (*pin)(Chip*, std::uint8_t pin) = nullptr;
    const std::uint8_t* (*serial)(Chip*, int usb, std::size_t* size) = nullptr;

    bool Load(const std::filesystem::path& file) {
#ifdef _WIN32
        const HMODULE library = LoadLibraryExW(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto find = [library](const char* function) { return reinterpret_cast<void*>(GetProcAddress(library, function)); };
#else
        void* library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
        const auto find = [library](const char* function) { return dlsym(library, function); };
#endif
        if (!library) {
            return false;
        }
        const auto load = [&find](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(find(name));
            return function != nullptr;
        };
        return load(create, "spark3d_esp32_create") && load(destroy, "spark3d_esp32_destroy") && load(restart, "spark3d_esp32_restart") &&
               load(error, "spark3d_esp32_error") && load(run, "spark3d_esp32_run") && load(setPin, "spark3d_esp32_set_pin") &&
               load(setAnalog, "spark3d_esp32_set_analog") && load(pin, "spark3d_esp32_pin") && load(serial, "spark3d_esp32_serial");
    }
};
