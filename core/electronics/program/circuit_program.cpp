// Simulates one circuit with ngspice and writes the signals to a file.
//
// This is a program of its own because ngspice keeps its state in global variables and ends the
// process when it runs into certain errors. Here that cannot harm the open document.

#include "avr_library.hpp"
#include "chip_controller.hpp"
#include "circuit_display.hpp"
#include "esp32_controller.hpp"
#include "pi_controller.hpp"
#include "pico_controller.hpp"
#include "plc_controller.hpp"
#include "renode_controller.hpp"

#include <nlohmann/json.hpp>

#include <ngspice/sharedspice.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

std::filesystem::path resultFile;
std::string firstError;

int WriteError(const std::string& message) {
    std::ofstream out(resultFile, std::ios::binary);
    out << nlohmann::json{{"error", message}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    return 1;
}

int OnText(char* text, int, void*) {
    std::string line = text ? text : "";
    if (const auto space = line.find(' '); line.starts_with("std") && space != std::string::npos) {
        line.erase(0, space + 1); // "stderr " or "stdout "
    }
    // The first complaint is the cause. The ones after it are mostly its consequences.
    if (firstError.empty() && (line.find("rror") != std::string::npos || line.find("too small") != std::string::npos ||
                               line.find("ingular matrix") != std::string::npos)) {
        firstError = line;
    }
    return 0;
}

/// An 8-bit AVR chip, which simavr simulates.
class AvrController : public ChipController {
public:
    AvrController(const AvrLibrary& library, const nlohmann::json& j) : ChipController(j), library_(library) {
        const auto program = j.at("program").get<std::vector<unsigned char>>();
        const auto chip = j.at("chip").get<std::string>();
        avr_ = library_.create(chip.c_str(), j.at("hertz").get<double>(), program.data(), program.size());
        if (!avr_) {
            throw std::runtime_error("The program of " + Reference() + " is too large for its chip, or the chip is unknown");
        }
    }
    ~AvrController() override { library_.destroy(avr_); }
    AvrController(const AvrController&) = delete;
    AvrController& operator=(const AvrController&) = delete;

    void AddDisplay(const nlohmann::json& j) override {
        displays_.emplace_back(j);
        const auto& display = displays_.back();
        if (display.Address() >= 0) {
            library_.watchI2c(avr_, display.Address());
        } else {
            library_.watchPin(avr_, display.EnablePort(), display.EnableBit(), static_cast<int>(displays_.size()) - 1);
        }
        library_.listen(avr_, &AvrController::OnEvent, this);
    }
    void Advance(double from, double to, const std::vector<double>& values) override {
        for (auto& display : displays_) {
            display.Supply(values);
        }
        Run(from, to, values);
        for (auto& display : displays_) {
            display.Look(to);
        }
    }

private:
    static void OnEvent(void* user, int event, int a, int b) {
        auto& self = *static_cast<AvrController*>(user);
        if (event == SPARK3D_AVR_PIN_CHANGED) {
            self.displays_[static_cast<std::size_t>(a)].EnableChanged(
                b, [&self](char port, int bit) { return self.library_.pin(self.avr_, port, bit) == SPARK3D_AVR_HIGH; });
            return;
        }
        for (auto& display : self.displays_) {
            event == SPARK3D_AVR_I2C_START ? display.Start(a) : display.Byte(a, b);
        }
    }

    void Run(double from, double to, const std::vector<double>& values) {
        const auto volts = Measure(values);
        if (volts.supply < (isOn_ ? 2.5 : 2.7)) {
            isOn_ = false;
            Release();
            return;
        }
        library_.setSupply(avr_, volts.supply, volts.reference > 0.5 ? volts.reference : volts.supply);
        if (!isOn_) {
            isOn_ = true;
            isEnded_ = false;
            library_.reset(avr_);
        }
        for (const auto& pin : pins_) {
            if (pin.bit >= 0) {
                library_.setPin(avr_, pin.port, pin.bit, pin.volts);
            }
            if (pin.channel >= 0) {
                library_.setAnalog(avr_, pin.channel, pin.volts);
            }
        }
        if (!isEnded_ && !library_.run(avr_, to - from)) {
            isEnded_ = true;
            notes_.push_back("The program of " + Reference() + " ended after " + std::to_string(to * 1000.0) + " ms.");
        }
        for (auto& pin : pins_) {
            if (pin.bit >= 0) {
                const int state = library_.pin(avr_, pin.port, pin.bit);
                pin.highConducts = state == SPARK3D_AVR_HIGH ? kStrong : state == SPARK3D_AVR_PULLED_UP ? kWeak : 0.0;
                pin.lowConducts = state == SPARK3D_AVR_LOW ? kStrong : 0.0;
            }
        }
        char text[256];
        while (const std::size_t length = library_.serial(avr_, text, sizeof(text))) {
            AddSerial({text, length});
        }
    }

    const AvrLibrary& library_;
    spark3d_avr* avr_ = nullptr;
    bool isOn_ = false;
    bool isEnded_ = false;
};

std::vector<std::unique_ptr<ChipController>> controllers;
double acceptedTime = 0.0;

int OnSource(double* value, double, char* name, int, void*) {
    *value = 0.0;
    for (const auto& controller : controllers) {
        if (controller->Source(name, *value)) {
            break;
        }
    }
    return 0;
}

int timePlace = 0;

int OnStart(pvecinfoall all, int, void*) {
    std::vector<std::string> names;
    for (int i = 0; i < all->veccount; ++i) {
        names.emplace_back(all->vecs[i]->vecname);
    }
    timePlace = static_cast<int>(std::ranges::find(names, "time") - names.begin());
    for (const auto& controller : controllers) {
        controller->FindNodes(names);
    }
    return 0;
}

int OnStep(pvecvaluesall all, int, int, void*) {
    if (controllers.empty() || timePlace >= all->veccount) {
        return 0;
    }
    static std::vector<double> values;
    values.resize(static_cast<std::size_t>(all->veccount));
    for (int i = 0; i < all->veccount; ++i) {
        values[static_cast<std::size_t>(i)] = all->vecsa[i]->creal;
    }
    const double time = values[static_cast<std::size_t>(timePlace)];
    if (time > acceptedTime) {
        for (const auto& controller : controllers) {
            controller->Advance(acceptedTime, time, values);
        }
        acceptedTime = time;
    }
    return 0;
}

int OnExit(int, NG_BOOL, NG_BOOL, int, void*) {
    std::exit(WriteError(firstError.empty() ? "The simulator stopped" : firstError));
}

/// Starts a controller for each chip. False when the library for AVR chips is missing.
bool AddControllers(const nlohmann::json& content, AvrLibrary& library) {
    bool isLoaded = false;
    for (const auto& controller : content.at("controllers")) {
        const auto addDisplays = [&content, &controller](ChipController& to) {
            for (const auto& display : content.at("displays")) {
                if (display.at("controller") == controller.at("reference")) {
                    to.AddDisplay(display);
                }
            }
        };
        if (controller.contains("pi")) {
            controllers.push_back(std::make_unique<PiController>(controller));
            addDisplays(*controllers.back());
            continue;
        }
        if (controller.contains("renode")) {
            controllers.push_back(std::make_unique<RenodeController>(controller));
            continue;
        }
        if (controller.contains("pico")) {
            controllers.push_back(std::make_unique<PicoController>(controller));
            continue;
        }
        if (controller.contains("plc")) {
            controllers.push_back(std::make_unique<PlcController>(controller));
            continue;
        }
        if (controller.contains("esp32")) {
            controllers.push_back(std::make_unique<Esp32Controller>(controller));
            continue;
        }
        if (!isLoaded && !library.Load()) {
            return false;
        }
        isLoaded = true;
        controllers.push_back(std::make_unique<AvrController>(library, controller));
        addDisplays(*controllers.back());
    }
    return true;
}

int WriteResult(int points, const std::vector<std::string>& names, const std::vector<const double*>& values) {
    std::ofstream out(resultFile, std::ios::binary);
    nlohmann::json header{{"points", points}, {"names", names}, {"serial", nlohmann::json::object()}, {"notes", nlohmann::json::array()},
                          {"screens", nlohmann::json::array()}};
    for (const auto& controller : controllers) {
        controller->Finish();
        if (!controller->Serial().empty()) {
            header["serial"][controller->Reference()] = controller->Serial();
        }
        for (const auto& note : controller->Notes()) {
            header["notes"].push_back(note);
        }
    }
    for (const auto& controller : controllers) {
        for (auto& display : controller->Displays()) {
            header["screens"].push_back(display.Result());
        }
    }
    // A program can send any byte, also ones that are no text.
    out << header.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    for (const double* signal : values) {
        out.write(reinterpret_cast<const char*>(signal), static_cast<std::streamsize>(points) * static_cast<std::streamsize>(sizeof(double)));
    }
    return out ? 0 : 1;
}

int Simulate(const std::filesystem::path& job) {
    std::ifstream in(job, std::ios::binary);
    const auto content = nlohmann::json::parse(in);
    auto lines = content.at("netlist").get<std::vector<std::string>>();
    AvrLibrary library;
    // They use the library, so they go before it.
    struct Clear {
        ~Clear() { controllers.clear(); }
    } clear;
    if (!AddControllers(content, library)) {
        return WriteError("The part that runs programs of microcontrollers is missing");
    }
    std::vector<char*> circuit;
    for (auto& line : lines) {
        circuit.push_back(line.data());
    }
    circuit.push_back(nullptr);

    ngSpice_Init(OnText, nullptr, OnExit, OnStep, OnStart, nullptr, nullptr);
    ngSpice_Init_Sync(OnSource, nullptr, nullptr, nullptr, nullptr);
    std::string run = "run";
    if (ngSpice_Circ(circuit.data()) != 0 || ngSpice_Command(run.data()) != 0) {
        return WriteError(firstError.empty() ? "The simulator did not accept the circuit" : firstError);
    }

    const std::string plot = ngSpice_CurPlot();
    std::string plotName = plot;
    std::vector<std::string> names;
    std::vector<const double*> values;
    int points = 0;
    for (char** name = ngSpice_AllVecs(plotName.data()); name && *name; ++name) {
        std::string full = plot + "." + *name;
        const auto* vector = ngGet_Vec_Info(full.data());
        if (!vector || !vector->v_realdata) {
            continue;
        }
        if (points == 0) {
            points = vector->v_length;
        }
        if (vector->v_length == points) {
            names.emplace_back(*name);
            values.push_back(vector->v_realdata);
        }
    }
    if (points < 2 || !firstError.empty()) {
        return WriteError(firstError.empty() ? "There is no result" : firstError);
    }
    return WriteResult(points, names, values);
}

int Run(const std::filesystem::path& job, const std::filesystem::path& result) {
    resultFile = result;
    try {
        return Simulate(job);
    } catch (const std::exception& e) {
        return WriteError(e.what());
    }
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
#else
int main(int argc, char* argv[]) {
#endif
    return argc == 3 ? Run(argv[1], argv[2]) : 2;
}
