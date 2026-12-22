// Simulates one circuit with ngspice and writes the signals to a file.
//
// This is a program of its own because ngspice keeps its state in global variables and ends the
// process when it runs into certain errors. Here that cannot harm the open document.

#include <nlohmann/json.hpp>

#include <ngspice/sharedspice.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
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

int OnExit(int, NG_BOOL, NG_BOOL, int, void*) {
    std::exit(WriteError(firstError.empty() ? "The simulator stopped" : firstError));
}

int Simulate(const std::filesystem::path& job) {
    std::ifstream in(job, std::ios::binary);
    auto lines = nlohmann::json::parse(in).at("netlist").get<std::vector<std::string>>();
    std::vector<char*> circuit;
    for (auto& line : lines) {
        circuit.push_back(line.data());
    }
    circuit.push_back(nullptr);

    ngSpice_Init(OnText, nullptr, OnExit, nullptr, nullptr, nullptr, nullptr);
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
    out << nlohmann::json{{"points", points}, {"names", names}}.dump() << '\n';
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
