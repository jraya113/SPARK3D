// SPDX-FileCopyrightText: 2026 The SPARK3D contributors
// SPDX-License-Identifier: MIT
#pragma once

#include "spark3d/addon/json.hpp"

#include <deque>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

/// Write an add-on as a class and name it with SPARK3D_ADDON. This needs nothing but the standard library.
///
///     class Plates final : public spark3d::addon::Addon {
///     public:
///         using Addon::Addon;
///         void Run(const std::string& command, const Json& values) override {
///             spark3d.Call("model.add_feature", {{"type", "Box"}, {"dx", 60}, {"dy", 40}, {"dz", values["thick"]}});
///         }
///     };
///     SPARK3D_ADDON(Plates)
///
/// The add-on is a program of its own. SPARK3D starts it, and talks to it through its standard input and output. So write
/// nothing else to std::cout. Lines on std::cerr are for you: SPARK3D shows the last one when the program crashes.
namespace spark3d::addon {

/// Why something did not work, in words for the person who uses the add-on
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// SPARK3D wants the program to end.
struct Over : std::exception {
    [[nodiscard]] const char* what() const noexcept override { return "Spark Designer has ended the add-on"; }
};

/// The connection to SPARK3D. Not for several threads.
class Host {
public:
    /// Calls a function of SPARK3D and waits for the answer. Throws Error when it does not work.
    Json Call(const std::string& function, const Json& arguments = Json::Object()) {
        const int id = ++lastId_;
        Send({{"jsonrpc", "2.0"}, {"id", id}, {"method", function}, {"params", arguments}});
        for (;;) {
            Json message = Read();
            if (!message["method"].IsNull()) {
                waiting_.push_back(std::move(message)); // Such as a change, which Next gives back later
            } else if (message["id"].Number() == id) {
                if (message["error"].IsObject()) {
                    throw Error(message["error"]["message"].Text());
                }
                return message["result"];
            }
        }
    }

    /// The next thing that SPARK3D wants. For Main only.
    Json Next() {
        if (waiting_.empty()) {
            return Read();
        }
        Json message = std::move(waiting_.front());
        waiting_.pop_front();
        return message;
    }
    static void Send(const Json& message) { std::cout << message.Write() + '\n' << std::flush; }

private:
    static Json Read() {
        std::string line;
        if (!std::getline(std::cin, line)) {
            throw Over();
        }
        return Json::Parse(line);
    }

    std::deque<Json> waiting_;
    int lastId_ = 0;
};

class Addon {
public:
    using Json = addon::Json;

    explicit Addon(Host& host) : spark3d(host) {}
    virtual ~Addon() = default;
    Addon(const Addon&) = delete;
    Addon& operator=(const Addon&) = delete;

    // All that Run and Pressed change is one undo step. An exception shows its text, and the model stays as it was.

    /// Runs a command of addon.json. `values` has the answers to its fields.
    virtual void Run(const std::string& command, const Json& values) = 0;
    /// A button in a panel of the add-on. `values` has what the person entered in the panel.
    virtual void Pressed(const std::string& panel, const std::string& button, const Json& values) {
        static_cast<void>(panel);
        static_cast<void>(button);
        static_cast<void>(values);
    }
    /// The document or the selection is another one now: `what` is "document" or "selection".
    virtual void Changed(const std::string& what) { static_cast<void>(what); }

protected:
    Host& spark3d;
};

/// Does what SPARK3D wants until it wants no more.
template <typename Made>
int Main() {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    Host host;
    std::unique_ptr<Addon> addon;
    try {
        for (;;) {
            const Json message = host.Next();
            const std::string method = message["method"].Text();
            const Json& params = message["params"];
            Json answer{{"jsonrpc", "2.0"}, {"id", message["id"]}, {"result", Json::Object()}};
            try {
                if (method == "start") {
                    addon = std::make_unique<Made>(host);
                } else if (!addon) {
                    throw Error("The add-on has not started");
                } else if (method == "run") {
                    addon->Run(params["command"].Text(), params["values"]);
                } else if (method == "press") {
                    addon->Pressed(params["panel"].Text(), params["button"].Text(), params["values"]);
                } else if (method == "changed") {
                    addon->Changed(params["what"].Text());
                }
            } catch (const Over&) {
                throw;
            } catch (const std::exception& problem) {
                std::cerr << problem.what() << std::endl;
                answer = {{"jsonrpc", "2.0"}, {"id", message["id"]}, {"error", {{"code", -32000}, {"message", problem.what()}}}};
            }
            if (!message["id"].IsNull()) {
                Host::Send(answer);
            }
        }
    } catch (const Over&) {
        return 0;
    }
}

} // namespace spark3d::addon

/// Put this once into a .cpp file, outside every namespace. It is the main function of the program.
#define SPARK3D_ADDON(Class)                 \
    int main() {                             \
        return spark3d::addon::Main<Class>(); \
    }
