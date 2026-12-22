#include "spark3d/electronics/circuit.hpp"

#include "temporary_folder.hpp"

#include "spark3d/process/process_runner.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace spark3d::electronics {

namespace {

namespace fs = std::filesystem;

/// What the simulation program writes.
struct Output {
    std::map<std::string, std::vector<double>> signals;
    std::map<std::string, std::string> serial;
    std::vector<std::string> notes;
};
using Signals = decltype(Output::signals);

/// More points than a screen can show only take memory.
constexpr std::size_t kMostPoints = 20000;

nlohmann::json ToJson(const Controller& c) {
    nlohmann::json pins = nlohmann::json::array();
    for (const auto& p : c.pins) {
        pins.push_back({{"port", std::string(1, p.port)}, {"bit", p.bit}, {"channel", p.channel}, {"node", p.node}, {"high", p.high}, {"low", p.low}});
    }
    return {{"reference", c.reference}, {"chip", c.chip}, {"hertz", c.hertz}, {"program", c.program}, {"supply", c.supply},
            {"ground", c.ground}, {"analogReference", c.analogReference}, {"pins", pins}};
}

/// Reads the file of the simulation program: a line of JSON with the names and the number of
/// points, then the values of each signal as 8-byte numbers.
kernel::Result<Output> ReadOutput(const fs::path& file) {
    using Res = kernel::Result<Output>;
    const auto damaged = [] { return Res::Failure("The result of the simulation is not complete"); };
    std::ifstream in(file, std::ios::binary);
    std::string header;
    if (!in || !std::getline(in, header)) {
        return damaged();
    }
    try {
        const auto j = nlohmann::json::parse(header);
        if (const auto error = j.find("error"); error != j.end()) {
            return Res::Failure("The circuit could not be simulated: " + error->get<std::string>());
        }
        const auto points = j.at("points").get<std::size_t>();
        const auto names = j.at("names").get<std::vector<std::string>>();
        std::error_code ec;
        const auto size = fs::file_size(file, ec);
        if (ec || points < 2 || names.empty() || (size - header.size() - 1) / sizeof(double) / names.size() != points) {
            return damaged();
        }
        Output out;
        out.serial = j.value("serial", out.serial);
        out.notes = j.value("notes", out.notes);
        for (const auto& name : names) {
            auto& values = out.signals[name];
            values.resize(points);
            in.read(reinterpret_cast<char*>(values.data()), static_cast<std::streamsize>(points * sizeof(double)));
        }
        return in && out.signals.contains("time") ? Res::Success(std::move(out)) : damaged();
    } catch (const nlohmann::json::exception&) {
        return damaged();
    }
}

double Largest(const std::vector<double>& values) {
    double out = 0.0;
    for (const double v : values) {
        out = std::max(out, std::abs(v));
    }
    return out;
}

/// The average over the time, whose steps are not equally long.
double Average(const std::vector<double>& time, const std::vector<double>& values) {
    double sum = 0.0;
    for (std::size_t i = 1; i < time.size(); ++i) {
        sum += (time[i] - time[i - 1]) * (values[i] + values[i - 1]) / 2.0;
    }
    const double length = time.back() - time.front();
    return length > 0.0 ? sum / length : 0.0;
}

PartResult Summarize(const CircuitPart& part, const Signals& signals, const std::vector<double>& time) {
    PartResult out;
    out.reference = part.reference;
    out.description = part.description;
    out.limitOf = part.limitOf;
    out.limit = part.limit;
    const auto at = [&signals](const std::string& name) {
        const auto it = signals.find(name);
        return it == signals.end() ? nullptr : &it->second;
    };
    const auto* plus = at(part.plus);
    const auto* minus = at(part.minus);
    const auto* current = part.current.empty() ? nullptr : at(part.current);
    std::vector<double> volts(time.size());
    std::vector<double> amps(time.size());
    std::vector<double> watts(time.size());
    for (std::size_t i = 0; i < time.size(); ++i) {
        volts[i] = (plus ? (*plus)[i] : 0.0) - (minus ? (*minus)[i] : 0.0);
        amps[i] = part.resistance > 0.0 ? volts[i] / part.resistance : current ? (*current)[i] * part.currentSign : 0.0;
        watts[i] = volts[i] * amps[i];
    }
    out.peakVoltage = Largest(volts);
    out.peakCurrent = Largest(amps);
    if (part.powerKnown) {
        out.averagePower = Average(time, watts);
    }
    std::ranges::transform(amps, amps.begin(), [](double a) { return std::abs(a); });
    out.averageCurrent = Average(time, amps);
    // Heat builds up slowly, so averages count for power and current. Too much voltage harms at once.
    switch (part.limitOf) {
        case CircuitPart::Limit::Power: out.overLimit = out.averagePower.value_or(0.0) > part.limit; break;
        case CircuitPart::Limit::Current: out.overLimit = out.averageCurrent > part.limit; break;
        case CircuitPart::Limit::Voltage: out.overLimit = out.peakVoltage > part.limit; break;
        case CircuitPart::Limit::None: break;
    }
    return out;
}

} // namespace

kernel::Result<CircuitResult> RunCircuit(const fs::path& program, const Circuit& circuit, std::chrono::milliseconds timeLimit) {
    using Res = kernel::Result<CircuitResult>;
    std::error_code ec;
    const fs::path executable = fs::absolute(program, ec);
    if (ec || !fs::is_regular_file(executable, ec)) {
        return Res::Failure("The program that simulates circuits is missing. Install SPARK3D again");
    }
    const TemporaryFolder folder("spark3d_circuit_");
    if (folder.Path().empty()) {
        return Res::Failure("No temporary folder could be created");
    }
    const fs::path job = folder.Path() / "job.json";
    const fs::path result = folder.Path() / "result.bin";
    {
        std::ofstream out(job, std::ios::binary);
        nlohmann::json content{{"netlist", circuit.netlist}, {"controllers", nlohmann::json::array()}};
        for (const auto& controller : circuit.controllers) {
            content["controllers"].push_back(ToJson(controller));
        }
        out << content.dump();
        if (!out) {
            return Res::Failure("The circuit could not be written to the temporary folder");
        }
    }
    const int code = process::RunProcess(
        {process::PathToUtf8(executable), process::PathToUtf8(job), process::PathToUtf8(result)}, {timeLimit, folder.Path()});
    if (code == process::kTimedOut) {
        return Res::Failure("The simulation did not finish in time. Try a shorter time");
    }
    if (!fs::exists(result, ec)) {
        return Res::Failure("The simulation stopped without a result (exit code " + std::to_string(code) + ")");
    }
    auto output = ReadOutput(result);
    if (!output) {
        return Res::Failure(output.error);
    }
    const Signals& signals = output.value.signals;

    CircuitResult out;
    out.serial = std::move(output.value.serial);
    out.notes = std::move(output.value.notes);
    out.seconds = signals.at("time");
    for (const auto& part : circuit.parts) {
        // A current that is not there must not pass for a current of zero.
        if (!part.current.empty() && !signals.contains(part.current)) {
            return Res::Failure("The simulator gave no current for " + part.reference);
        }
        out.parts.push_back(Summarize(part, signals, out.seconds));
    }
    for (const auto& [net, node] : circuit.nodeOfNet) {
        if (node == "0") {
            out.volts[net] = std::vector<double>(out.seconds.size(), 0.0);
        } else if (const auto it = signals.find(node); it != signals.end()) {
            out.volts[net] = it->second;
        }
    }
    if (const std::size_t every = out.seconds.size() / kMostPoints + 1; every > 1) {
        const auto thin = [every](std::vector<double>& values) {
            const double last = values.back();
            for (std::size_t i = 0; i * every < values.size(); ++i) {
                values[i] = values[i * every];
            }
            values.resize((values.size() - 1) / every + 1);
            values.back() = last;
        };
        thin(out.seconds);
        for (auto& [net, volts] : out.volts) {
            thin(volts);
        }
    }
    return Res::Success(std::move(out));
}

} // namespace spark3d::electronics
