// Simulates one circuit with ngspice and writes the signals to a file.
//
// This is a program of its own because ngspice keeps its state in global variables and ends the
// process when it runs into certain errors. Here that cannot harm the open document.

#include "avr_library.hpp"
#include "chip_controller.hpp"
#include "display_memory.hpp"
#include "esp32_controller.hpp"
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
#include <optional>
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

/// A display that a program writes to.
class Display {
public:
    explicit Display(const nlohmann::json& j)
        : reference_(j.at("reference").get<std::string>()), supply_(j.at("supply").get<std::string>()), ground_(j.at("ground").get<std::string>()),
          address_(j.at("address").get<int>()) {
        const int rows = j.at("rows").get<int>();
        if (j.at("isText").get<bool>()) {
            text_.emplace(j.at("columns").get<int>(), rows);
        } else {
            pixels_.emplace(rows, j.at("isSh1106").get<bool>());
        }
        for (const auto& pin : j.at("pins")) {
            const auto port = pin.at("port").get<std::string>();
            pins_.push_back({port.empty() ? '\0' : port[0], pin.at("bit").get<int>()});
        }
        frames_.push_back({0.0, Content()});
    }

    void Watch(const AvrLibrary& library, spark3d_avr* avr, int number) const {
        if (address_ >= 0) {
            library.watchI2c(avr, address_);
        } else {
            library.watchPin(avr, pins_[kEnable].port, pins_[kEnable].bit, number);
        }
    }

    void PinChanged(const AvrLibrary& library, const spark3d_avr* avr, int level) {
        const bool falls = wasEnabled_ && level == 0;
        wasEnabled_ = level != 0;
        const auto isHigh = [&](std::size_t pin) { return pins_[pin].port != '\0' && library.pin(avr, pins_[pin].port, pins_[pin].bit) == SPARK3D_AVR_HIGH; };
        if (!falls || !isOn_ || isHigh(kReadWrite)) {
            return;
        }
        unsigned data = 0;
        for (std::size_t bit = 0; bit < 8; ++bit) {
            data |= isHigh(kData + bit) ? 1U << bit : 0U;
        }
        text_->Strobe(isHigh(kSelect), static_cast<std::uint8_t>(data));
        isChanged_ = true;
    }

    void Start(int address) {
        if (address == address_ && pixels_) {
            pixels_->Start();
        }
    }

    void Byte(int address, int byte) {
        if (address != address_ || !isOn_) {
            return;
        }
        if (pixels_) {
            pixels_->Write(static_cast<std::uint8_t>(byte));
        } else {
            onI2c_.Write(*text_, static_cast<std::uint8_t>(byte));
        }
        isChanged_ = true;
    }

    void FindNodes(const std::vector<std::string>& names) {
        const auto place = [&names](const std::string& node) { return static_cast<std::size_t>(std::ranges::find(names, node) - names.begin()); };
        supplyPlace_ = place(supply_);
        groundPlace_ = place(ground_);
    }

    /// Before the program runs on, because it sends its first commands soon after switching on.
    void Supply(const std::vector<double>& values) {
        const auto at = [&](std::size_t place) { return place < values.size() ? values[place] : 0.0; };
        const double volts = at(supplyPlace_) - at(groundPlace_);
        const bool isOn = volts > (isOn_ ? 2.2 : 2.5);
        if (isOn != isOn_) {
            isOn_ = isOn;
            wasEnabled_ = false;
            onI2c_.Reset();
            text_ ? text_->Reset() : pixels_->Reset();
            isChanged_ = true;
        }
    }

    /// Keeps what it shows once the program has written all of it.
    void Look(double time) {
        if (isChanged_) {
            isChanged_ = false;
            lastChange_ = time;
            if (!isOpen_) {
                isOpen_ = true;
                firstChange_ = time;
            }
        } else if (isOpen_ && (time - lastChange_ > 0.005 || time - firstChange_ > 0.05)) {
            Keep(lastChange_);
        }
    }

    [[nodiscard]] nlohmann::json Result() {
        if (isOpen_ || isChanged_) {
            Keep(lastChange_);
        }
        nlohmann::json out{{"reference", reference_}, {"frames", nlohmann::json::array()}};
        for (const auto& [seconds, content] : frames_) {
            out["frames"].push_back({{"seconds", seconds}, {"content", content}});
        }
        return out;
    }

private:
    static constexpr std::size_t kSelect = 0;
    static constexpr std::size_t kReadWrite = 1;
    static constexpr std::size_t kEnable = 2;
    static constexpr std::size_t kData = 3;
    static constexpr std::size_t kMostFrames = 1000;

    struct Pin {
        char port;
        int bit;
    };
    struct Frame {
        double seconds;
        std::string content;
    };

    [[nodiscard]] std::string Content() const { return text_ ? text_->Content() : pixels_->Content(); }

    void Keep(double time) {
        isOpen_ = false;
        auto content = Content();
        if (content == frames_.back().content) {
            return;
        }
        if (frames_.size() < kMostFrames) {
            frames_.push_back({time, std::move(content)});
        } else {
            frames_.back() = {time, std::move(content)}; // At least the last picture is right.
        }
    }

    std::string reference_;
    std::string supply_;
    std::string ground_;
    int address_;
    std::vector<Pin> pins_;
    std::optional<TextMemory> text_;
    std::optional<PixelMemory> pixels_;
    TextOnI2c onI2c_;
    std::size_t supplyPlace_ = 0;
    std::size_t groundPlace_ = 0;
    bool isOn_ = false;
    bool wasEnabled_ = false;
    bool isChanged_ = false;
    bool isOpen_ = false; // It has changed since the last frame.
    double firstChange_ = 0.0;
    double lastChange_ = 0.0;
    std::vector<Frame> frames_;
};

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

    void AddDisplay(const nlohmann::json& j) {
        displays_.emplace_back(j);
        displays_.back().Watch(library_, avr_, static_cast<int>(displays_.size()) - 1);
        library_.listen(avr_, &AvrController::OnEvent, this);
    }
    [[nodiscard]] std::vector<Display>& Displays() { return displays_; }

    void FindNodes(const std::vector<std::string>& names) override {
        ChipController::FindNodes(names);
        for (auto& display : displays_) {
            display.FindNodes(names);
        }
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
            self.displays_[static_cast<std::size_t>(a)].PinChanged(self.library_, self.avr_, b);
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
    std::vector<Display> displays_;
};

std::vector<std::unique_ptr<ChipController>> controllers;
std::vector<AvrController*> avrControllers; // Those of them that can have displays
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

int Simulate(const std::filesystem::path& job) {
    std::ifstream in(job, std::ios::binary);
    const auto content = nlohmann::json::parse(in);
    auto lines = content.at("netlist").get<std::vector<std::string>>();
    AvrLibrary library;
    // They use the library, so they go before it.
    struct Clear {
        ~Clear() {
            avrControllers.clear();
            controllers.clear();
        }
    } clear;
    for (const auto& controller : content.at("controllers")) {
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
        if (avrControllers.empty() && !library.Load()) {
            return WriteError("The part that runs programs of microcontrollers is missing");
        }
        auto avr = std::make_unique<AvrController>(library, controller);
        for (const auto& display : content.at("displays")) {
            if (display.at("controller") == controller.at("reference")) {
                avr->AddDisplay(display);
            }
        }
        avrControllers.push_back(avr.get());
        controllers.push_back(std::move(avr));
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
    for (auto* controller : avrControllers) {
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
