#include "spark3d/electronics/kicad_project.hpp"

#include "spark3d/process/process_runner.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

// The file versions of KiCad 10
constexpr const char* kSchematicVersion = "20260306";
constexpr const char* kBoardVersion = "20260206";
constexpr kernel::Vec2 kMiddleOfA4{148.5, 105.0};
constexpr double kSmallest = 1.0;
constexpr double kLargest = 1000.0;

/// A random UUID of version 4, as KiCad marks its objects with
std::string NewId() {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::random_device random;
    std::uniform_int_distribution<std::size_t> digit(0, 15);
    std::string id = "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx";
    for (char& c : id) {
        if (c == 'x') {
            c = kDigits[digit(random)];
        } else if (c == 'y') {
            c = kDigits[8 + digit(random) % 4];
        }
    }
    return id;
}

/// With a dot, whatever the language of the computer
std::string Millimeters(double value) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), std::round(value * 1e4) / 1e4);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

std::string Point(const char* name, double x, double y) {
    return std::string("(") + name + " " + Millimeters(x) + " " + Millimeters(y) + ")";
}

std::string Project(const fs::path& file) {
    const nlohmann::json project{{"meta", {{"filename", process::PathToUtf8(file.filename())}, {"version", 3}}}};
    return project.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

std::string Schematic() {
    return std::string("(kicad_sch\n\t(version ") + kSchematicVersion + ")\n\t(generator \"eeschema\")\n\t(generator_version \"10.0\")\n\t(uuid \"" +
           NewId() +
           "\")\n\t(paper \"A4\")\n\t(lib_symbols)\n\t(sheet_instances\n\t\t(path \"/\"\n\t\t\t(page \"1\")\n\t\t)\n\t)\n\t(embedded_fonts no)\n)\n";
}

std::string Board(const kernel::Vec2& size) {
    const double left = kMiddleOfA4.u - size.u / 2.0;
    const double top = kMiddleOfA4.v - size.v / 2.0;
    return std::string("(kicad_pcb\n\t(version ") + kBoardVersion +
           ")\n\t(generator \"pcbnew\")\n\t(generator_version \"10.0\")\n\t(gr_rect\n\t\t" + Point("start", left, top) + "\n\t\t" +
           Point("end", left + size.u, top + size.v) +
           "\n\t\t(stroke\n\t\t\t(width 0.05)\n\t\t\t(type default)\n\t\t)\n\t\t(fill no)\n\t\t(layer \"Edge.Cuts\")\n\t\t(uuid \"" + NewId() + "\")\n\t)\n)\n";
}

} // namespace

kernel::Result<bool> MakeKicadProject(const fs::path& project, const kernel::Vec2& size) {
    using Res = kernel::Result<bool>;
    if (project.extension() != ".kicad_pro" || project.stem().empty()) {
        return Res::Failure("The file of a KiCad project ends in .kicad_pro");
    }
    const auto fits = [](double length) { return length >= kSmallest && length <= kLargest; };
    if (!fits(size.u) || !fits(size.v)) {
        return Res::Failure("A board can be 1 mm to 1000 mm long and wide");
    }
    auto schematic = project;
    schematic.replace_extension(".kicad_sch");
    auto board = project;
    board.replace_extension(".kicad_pcb");
    std::error_code ec;
    for (const auto& file : {project, schematic, board}) {
        if (fs::exists(file, ec) || ec) {
            return Res::Failure(process::PathToUtf8(file.filename()) + " is there already. Choose another name");
        }
    }
    fs::create_directories(project.parent_path(), ec);
    if (ec) {
        return Res::Failure("The folder of the circuit could not be made");
    }
    // The project comes last, so that one that can be opened is complete.
    for (const auto& [file, text] : {std::pair{schematic, Schematic()}, std::pair{board, Board(size)}, std::pair{project, Project(project)}}) {
        std::ofstream out(file, std::ios::binary);
        out << text;
        out.close();
        if (!out) {
            return Res::Failure(process::PathToUtf8(file.filename()) + " could not be written");
        }
    }
    return Res::Success(true);
}

fs::path KicadProjectOf(const fs::path& file) {
    auto project = file;
    project.replace_extension(".kicad_pro");
    std::error_code ec;
    return fs::is_regular_file(project, ec) ? project : fs::path();
}

} // namespace spark3d::electronics
