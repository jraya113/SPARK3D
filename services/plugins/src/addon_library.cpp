#include "spark3d/services/plugins/addon_library.hpp"

#include <system_error>
#include <utility>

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

namespace spark3d::services::plugins {

namespace {

constexpr const char* kStart = "spark3d_addon_start";

void TakeText(void* to, const char* text, std::size_t size) {
    static_cast<std::string*>(to)->assign(text, size);
}

/// The function that starts the add-on. `error` says why there is none.
Spark3dAddonStart FindStart(const std::filesystem::path& file, std::string& error) {
#ifdef _WIN32
    // Libraries beside the add-on and beside SPARK3D count, but not those in the folder where the program was started.
    HMODULE library = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library) {
        error = std::system_category().message(static_cast<int>(GetLastError()));
        return nullptr;
    }
    const auto found = GetProcAddress(library, kStart);
#else
    void* library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char* const reason = dlerror();
        error = reason ? reason : "unknown reason";
        return nullptr;
    }
    void* const found = dlsym(library, kStart);
#endif
    if (!found) {
        error = std::string("it has no function ") + kStart;
    }
    return reinterpret_cast<Spark3dAddonStart>(found); // Safe: addon.h says what this name has to be.
}

/// An exception must not come out of an add-on. When one does, it ends here.
template <typename Work>
std::string Guarded(const Work& work) {
    try {
        return work();
    } catch (const std::exception& problem) {
        return problem.what();
    } catch (...) {
        return "The add-on failed for an unknown reason";
    }
}

std::string ReasonOr(std::string reason) {
    return reason.empty() ? "The add-on gave no reason" : std::move(reason);
}

} // namespace

kernel::Result<std::shared_ptr<AddonLibrary>> AddonLibrary::Load(const std::filesystem::path& file, const Spark3dHost& host) {
    using Out = kernel::Result<std::shared_ptr<AddonLibrary>>;
    std::string problem;
    const auto start = FindStart(file, problem);
    if (!start) {
        return Out::Failure("The library of the add-on cannot be loaded: " + problem);
    }
    std::shared_ptr<AddonLibrary> library(new AddonLibrary); // The constructor is private.
    library->addon_.size = sizeof(Spark3dAddon);
    problem = Guarded([&]() {
        std::string reason;
        return start(&host, &library->addon_, &TakeText, &reason) ? std::string() : ReasonOr(std::move(reason));
    });
    if (!problem.empty()) {
        library->addon_ = {}; // It has not started, so there is nothing to stop.
        return Out::Failure(std::move(problem));
    }
    return Out::Success(std::move(library));
}

AddonLibrary::~AddonLibrary() {
    if (addon_.stop) {
        static_cast<void>(Guarded([this]() {
            addon_.stop(addon_.self);
            return std::string();
        }));
    }
}

std::string AddonLibrary::Run(const std::string& command, const std::string& values) {
    if (!addon_.run) {
        return "This add-on has no commands";
    }
    return Guarded([&]() {
        std::string reason;
        return addon_.run(addon_.self, command.c_str(), values.c_str(), &TakeText, &reason) ? std::string() : ReasonOr(std::move(reason));
    });
}

void AddonLibrary::Changed(const char* what) {
    if (addon_.changed) {
        static_cast<void>(Guarded([&]() {
            addon_.changed(addon_.self, what);
            return std::string();
        }));
    }
}

} // namespace spark3d::services::plugins
