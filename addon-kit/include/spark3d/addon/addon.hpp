#pragma once

#include "spark3d/addon/addon.h"

#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

/// Write an add-on as a class and name it with SPARK3D_ADDON. This file needs nothing but the standard library.
///
///     class Tools final : public spark3d::addon::Addon {
///     public:
///         using Addon::Addon;
///         void Run(std::string_view command, const std::string& values) override {
///             host.Call("model.add_feature", R"({"type": "box", ...})");
///         }
///     };
///     SPARK3D_ADDON(Tools)
namespace spark3d::addon {

/// Why something did not work, in words for the person who uses the add-on
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void TakeText(void* to, const char* text, size_t size) {
    static_cast<std::string*>(to)->assign(text, size);
}

class Host {
public:
    explicit Host(const Spark3dHost& host) : host_(&host) {}

    /// Calls a function of SPARK3D. Arguments and answer are JSON. Throws Error when it does not work.
    std::string Call(const std::string& function, const std::string& arguments = "{}") const {
        std::string answer;
        if (!host_->call(host_->context, function.c_str(), arguments.c_str(), &TakeText, &answer)) {
            throw Error(answer);
        }
        return answer;
    }
    /// Shows a QWidget beside the 3D view. SPARK3D owns it from then on, and deletes it before the add-on.
    void ShowPanel(const std::string& id, const std::string& title, void* widget) const {
        if (!host_->showPanel(host_->context, id.c_str(), title.c_str(), widget)) {
            throw Error("addon.json has to say with which \"qt\" the add-on was built");
        }
    }
    /// A QWidget, as the parent of windows
    [[nodiscard]] void* MainWindow() const { return host_->mainWindow; }

private:
    const Spark3dHost* host_;
};

class Addon {
public:
    explicit Addon(const Host& spark3d) : host(spark3d) {}
    virtual ~Addon() = default; // The add-on was switched off, or SPARK3D closes.
    Addon(const Addon&) = delete;
    Addon& operator=(const Addon&) = delete;

    /// Runs a command of addon.json. An exception shows its text, and the model stays as it was.
    virtual void Run(std::string_view command, const std::string& values) = 0;
    /// `what` is "document" or "selection".
    virtual void Changed(std::string_view what) { static_cast<void>(what); }

protected:
    Host host;
};

/// Exceptions must not leave the library, because SPARK3D may come from another compiler.
template <typename Work>
int Guarded(Spark3dTake take, void* to, const Work& work) {
    std::string reason = "The add-on failed for an unknown reason";
    try {
        work();
        return 1;
    } catch (const std::exception& problem) {
        reason = problem.what();
    } catch (...) {
        static_cast<void>(reason); // Says that it is unknown
    }
    take(to, reason.data(), reason.size());
    return 0;
}

inline void Ignore(void*, const char*, size_t) {}

template <typename Made>
int Start(const Spark3dHost* host, Spark3dAddon* addon, Spark3dTake take, void* to) {
    return Guarded(take, to, [&]() {
        std::unique_ptr<Addon> made = std::make_unique<Made>(Host(*host));
        addon->run = [](void* self, const char* command, const char* values, Spark3dTake tell, void* listener) {
            return Guarded(tell, listener, [&]() { static_cast<Addon*>(self)->Run(command, values); });
        };
        addon->changed = [](void* self, const char* what) {
            Guarded(&Ignore, nullptr, [&]() { static_cast<Addon*>(self)->Changed(what); });
        };
        addon->stop = [](void* self) { delete static_cast<Addon*>(self); };
        addon->self = made.release();
    });
}

} // namespace spark3d::addon

/// Put this once into a .cpp file, outside every namespace.
#define SPARK3D_ADDON(Class)                                                                                                            \
    extern "C" SPARK3D_ADDON_EXPORT int spark3d_addon_start(const Spark3dHost* host, Spark3dAddon* addon, Spark3dTake take, void* to) { \
        return spark3d::addon::Start<Class>(host, addon, take, to);                                                                     \
    }
