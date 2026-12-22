#pragma once

#include "avr_bridge.h"

#include <filesystem>
#include <type_traits>
#include <string>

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

/// The library that runs programs of microcontrollers. It is loaded only when a circuit has one.
struct AvrLibrary {
    spark3d_avr_create_fn create = nullptr;
    spark3d_avr_destroy_fn destroy = nullptr;
    spark3d_avr_reset_fn reset = nullptr;
    spark3d_avr_set_supply_fn setSupply = nullptr;
    spark3d_avr_set_pin_fn setPin = nullptr;
    spark3d_avr_set_analog_fn setAnalog = nullptr;
    spark3d_avr_run_fn run = nullptr;
    spark3d_avr_pin_fn pin = nullptr;
    spark3d_avr_serial_fn serial = nullptr;
    spark3d_avr_listen_fn listen = nullptr;
    spark3d_avr_watch_pin_fn watchPin = nullptr;
    spark3d_avr_watch_i2c_fn watchI2c = nullptr;

    /// Loads it from the folder of this program, and stays loaded until the program ends.
    bool Load() {
#ifdef _WIN32
        std::wstring name(32768, L'\0');
        name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
        const auto file = std::filesystem::path(name).parent_path() / L"spark3d-avr.dll";
        const HMODULE library = LoadLibraryExW(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto find = [library](const char* function) { return reinterpret_cast<void*>(GetProcAddress(library, function)); };
#else
        std::error_code ec;
        const auto file = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path() / "spark3d-avr.so";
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
        return load(create, "spark3d_avr_create") && load(destroy, "spark3d_avr_destroy") && load(reset, "spark3d_avr_reset") &&
               load(setSupply, "spark3d_avr_set_supply") && load(setPin, "spark3d_avr_set_pin") && load(setAnalog, "spark3d_avr_set_analog") &&
               load(run, "spark3d_avr_run") && load(pin, "spark3d_avr_pin") && load(serial, "spark3d_avr_serial") &&
               load(listen, "spark3d_avr_listen") && load(watchPin, "spark3d_avr_watch_pin") && load(watchI2c, "spark3d_avr_watch_i2c");
    }
};
