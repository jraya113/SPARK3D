// spark3d-bim: works with buildings without a window.
#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/bim_engines/building_files.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace spark3d;

constexpr const char* kUsage = R"(Usage:
  spark3d-bim info <building.ifc>               What is in the building, and which parts collide
  spark3d-bim convert <in> <out>                From .ifc, .dxf or .dwg to .ifc, .pdf, .dxf, .step, .gltf, .obj, .stl or .html
  spark3d-bim sheets <building.ifc> <out.pdf> <number>...   Chosen sheets, such as A101 S101
  spark3d-bim compare <old.ifc> <new.ifc>       What has changed
  spark3d-bim stress <building.ifc> <kN from the side> <kPa on the floors>
  spark3d-bim example <out.ifc>                 A small office building
)";

int Fail(const std::string& error) {
    std::cerr << error << "\n";
    return 1;
}

int Info(const bim::IfcDocument& building) {
    const auto summary = bim::BimProjectReport::ComputeSummary(building);
    std::cout << building.ProjectName() << "\n"
              << "Levels: " << building.Levels().size() << "\n"
              << "Parts: " << summary.elementCount << "\n"
              << "Problems: " << summary.auditErrorCount << " errors, " << summary.auditWarningCount << " warnings\n";
    for (const auto& clash : building.DetectClashes()) {
        std::cout << "Collision: " << clash.description << "\n";
    }
    for (const auto& note : building.ImportNotes()) {
        std::cout << "Note: " << note << "\n";
    }
    return 0;
}

int Stress(const bim::IfcDocument& building, const std::string& side, const std::string& floors) {
    double loads[2]{};
    const std::string* texts[]{&side, &floors};
    for (int i = 0; i < 2; ++i) {
        const char* const last = texts[i]->data() + texts[i]->size();
        const char* const end = bim::ReadNumber(texts[i]->data(), last, loads[i]);
        if (end != last || !(loads[i] >= 0.0)) {
            return Fail("\"" + *texts[i] + "\" is no load.");
        }
    }
    const auto solver = bim_engines::MakeFeaBridge();
    if (!solver) {
        return Fail("This version of Spark Designer has no stress analysis.");
    }
    const auto result = solver->RunStatic3DAnalysis(building, loads[0], loads[1]);
    if (!result) {
        return Fail(result.error);
    }
    std::cout << result.value.reportText << "\n";
    return 0;
}

std::filesystem::path File(const std::string& utf8) {
    return std::u8string(utf8.begin(), utf8.end());
}

/// The program for DWG files is in the same folder. Empty when it is not.
std::filesystem::path DwgProgram(const std::filesystem::path& self) {
    const auto program = self.parent_path() / std::filesystem::path("spark3d-dwg").replace_extension(self.extension());
    std::error_code ec;
    return std::filesystem::is_regular_file(program, ec) ? program : std::filesystem::path();
}

int Run(const std::vector<std::string>& words, const std::filesystem::path& self) {
    const std::string command = words.empty() ? "" : words[0];
    const std::size_t count = words.size();
    if (command == "example" && count == 2) {
        const auto saved = bim_engines::SaveBuilding(bim::BimViewerSession::BuildDemoOfficeBuilding(), File(words[1]));
        return saved ? 0 : Fail(saved.error);
    }
    const bool known = (command == "info" && count == 2) || (command == "convert" && count == 3) || (command == "sheets" && count > 3) ||
                       (command == "compare" && count == 3) || (command == "stress" && count == 4);
    if (!known) {
        std::cerr << kUsage;
        return 2;
    }
    const auto building = bim_engines::OpenBuilding(File(words[1]), DwgProgram(self));
    if (!building) {
        return Fail(building.error);
    }
    if (command == "info") {
        return Info(building.value);
    }
    if (command == "stress") {
        return Stress(building.value, words[2], words[3]);
    }
    if (command == "compare") {
        const auto other = bim_engines::OpenBuilding(File(words[2]), DwgProgram(self));
        if (!other) {
            return Fail(other.error);
        }
        std::cout << bim::BimModelDiff::FormatReportText(bim::BimModelDiff::Compare(building.value, other.value)) << "\n";
        return 0;
    }
    const auto saved = command == "convert"
                           ? bim_engines::SaveBuilding(building.value, File(words[2]))
                           : bim_engines::MakeCadBridge()->ExportRichPdf(building.value, {words.begin() + 3, words.end()}, File(words[2]));
    return saved ? 0 : Fail(saved.error);
}

} // namespace

#ifdef _WIN32
int wmain(int count, wchar_t** arguments) { // main() loses letters that the code page lacks
#else
int main(int count, char** arguments) {
#endif
    try {
        std::vector<std::string> words;
        for (int i = 1; i < count; ++i) {
            words.push_back(bim::PathText(arguments[i]));
        }
        return Run(words, count > 0 ? std::filesystem::path(arguments[0]) : std::filesystem::path());
    } catch (const std::exception& error) {
        return Fail(error.what());
    }
}
