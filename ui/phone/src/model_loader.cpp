#include "spark3d/ui/phone/model_loader.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/finishes.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::phone {

namespace fs = std::filesystem;
using document::DocumentState;
using document::FeatureNode;
using document::FeatureType;
using kernel::KernelAdapter;

namespace {

std::string NameOf(const fs::path& file) {
    const auto name = file.stem().u8string();
    return {name.begin(), name.end()};
}

std::string EndingOf(const fs::path& file) {
    std::string ending = file.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ending;
}

bool IsDocument(const fs::path& file) {
    return EndingOf(file) == document::kDocumentFileExtension;
}

bool IsPresentation(const fs::path& file) {
    return EndingOf(file) == document::kPresentationFileExtension;
}

kernel::Result<DocumentState> ReadForeign(const fs::path& file) {
    using Out = kernel::Result<DocumentState>;
    const auto* format = io::FormatOf(file);
    if (!format) {
        return Out::Failure("SPARK3D cannot open this kind of file");
    }
    std::vector<FeatureNode> parts;
    std::vector<std::optional<std::array<double, 3>>> colors; // One for each part
    std::string error;
    const auto add = [&](const std::string& name, const kernel::Result<kernel::Shape>& shape, const std::optional<std::array<double, 3>>& color = std::nullopt) {
        auto part = shape ? document::MakeImportedBody(name, shape.value) : kernel::Result<FeatureNode>::Failure(shape.error);
        if (part) {
            parts.push_back(std::move(part.value));
            colors.push_back(color);
        } else if (error.empty()) {
            error = part.error;
        }
    };
    if (format->isMesh) {
        const auto read = io::ReadMeshFile(file);
        if (!read) {
            return Out::Failure(read.error);
        }
        for (const auto& part : read.value) {
            add(part.name.empty() ? NameOf(file) : part.name, kernel::MakeMeshShape(part.mesh));
        }
    } else {
        const auto read = io::ReadExactFile(file);
        if (!read) {
            return Out::Failure(read.error);
        }
        for (const auto& part : read.value.roots) {
            add(part.name, kernel::Result<kernel::Shape>::Success(part.shape),
                part.hasColor ? std::optional(std::array{part.color.r, part.color.g, part.color.b}) : std::nullopt);
        }
    }
    if (!error.empty()) {
        return Out::Failure(error);
    }
    if (parts.empty()) {
        return Out::Failure("The file has no parts");
    }
    auto state = document::DocumentOf(std::move(parts));
    document::BrowserNotes notes;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        if (colors[i]) {
            notes.bodyColors[state.features[i].outputBodyId] = *colors[i];
        }
    }
    if (!notes.bodyColors.empty()) {
        state.records[std::string(document::kBrowserRecord)] = document::BrowserRecord(notes);
    }
    return Out::Success(std::move(state));
}

/// The colors that the desktop shows too: those of bodies, of the active view and of painted faces.
std::vector<viewport::BodyLook> LooksOf(const document::ICommandSession& session) {
    std::map<std::string, viewport::BodyLook> looks;
    for (const auto& [body, color] : document::ReadBrowserNotes(session).bodyColors) {
        looks[body].color = color;
    }
    const auto representations = document::ReadRepresentations(session);
    if (const auto* view = representations.ActiveView()) {
        for (const auto& [body, color] : view->bodyColors) {
            looks[body].color = color;
        }
    }
    for (const auto& finish : document::FinishesOf(session)) {
        const auto part = [&finish](int shift) { return ((finish.color >> shift) & 0xFF) / 255.0; };
        for (const int face : finish.faces) {
            looks[finish.bodyId].faces[face] = {part(16), part(8), part(0)};
        }
    }
    std::vector<viewport::BodyLook> out;
    for (auto& [body, look] : looks) {
        look.bodyId = body;
        out.push_back(std::move(look));
    }
    return out;
}

kernel::Result<LoadedModel> Show(const DocumentState& state) {
    using Out = kernel::Result<LoadedModel>;
    LoadedModel model;
#ifdef SPARK3D_HAS_SKETCH
    model.session.SetSketchSolver(sketch::SolveConstraints, [](document::SpaceSketch& space) { return sketch::SolveSpaceConstraints(space); });
#endif
    if (const auto loaded = model.session.LoadState(state); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    for (const auto& feature : model.session.ListFeatures()) {
        model.failedSteps += feature.type != FeatureType::Component && !feature.error.empty() ? 1 : 0;
    }
    model.bodies = viewport::CaptureBodies(model.session);
    viewport::PrepareForDisplay(model.bodies);
    model.looks = LooksOf(model.session);
    const auto property = [&state](const char* name) {
        const auto it = state.properties.find(name);
        return it == state.properties.end() ? std::string() : it->second;
    };
    model.finish = property("appearance");
    model.material = property("material");
    model.materialData = property("materialData");
    model.hasDrawing = sheets::HasDrawing(state.properties);
    return Out::Success(std::move(model));
}

std::vector<fs::path> PartsIn(const DocumentState& state, const fs::path& folder) {
    std::vector<fs::path> out;
    for (const auto& feature : state.features) {
        if (!feature.componentFile.empty() && !generators::IsLibraryKey(feature.componentFile)) {
            out.push_back((folder / document::ComponentPath(feature.componentFile)).lexically_normal());
        }
    }
    return out;
}

} // namespace

bool IsOwnFile(const fs::path& file) {
    return IsDocument(file) || IsPresentation(file) || sheets::IsDrawingFile(file);
}

bool CanLoad(const fs::path& file) {
    return IsDocument(file) || sheets::IsDrawingFile(file) || io::FormatOf(file);
}

kernel::Result<LoadedModel> LoadModel(const fs::path& file) {
    const auto state = IsDocument(file) ? document::LoadDocument(file) : ReadForeign(file);
    return state ? Show(state.value) : kernel::Result<LoadedModel>::Failure(state.error);
}

std::vector<fs::path> PartFiles(const fs::path& file) {
    if (sheets::IsDrawingFile(file)) {
        std::vector<fs::path> out;
        if (const auto drawing = document::LoadSheetFile(file)) {
            for (const auto& [id, model] : drawing.value.models) {
                out.push_back(document::ComponentPath(model).lexically_normal());
            }
        }
        return out;
    }
    if (IsPresentation(file)) {
        const auto presentation = document::LoadPresentation(file);
        return presentation ? std::vector<fs::path>{document::ComponentPath(presentation.value.model).lexically_normal()} : std::vector<fs::path>{};
    }
    if (!IsDocument(file)) {
        return {};
    }
    const auto text = document::ReadDocumentText(file);
    const auto state = document::ParseDocument(text ? text.value : std::string());
    return state ? PartsIn(state.value, file.parent_path()) : std::vector<fs::path>{};
}

std::vector<fs::path> MissingParts(const fs::path& assembly) {
    std::vector<fs::path> missing;
    std::set<fs::path> seen{assembly.lexically_normal()};
    std::deque<fs::path> open{assembly};
    while (!open.empty()) {
        const auto parts = PartFiles(open.front());
        open.pop_front();
        for (const auto& part : parts) {
            if (!seen.insert(part).second) {
                continue;
            }
            std::error_code failed;
            if (fs::exists(part, failed)) {
                open.push_back(part);
            } else {
                missing.push_back(part);
            }
        }
    }
    return missing;
}

kernel::Result<LoadedModel> LoadExample() {
    using Out = kernel::Result<LoadedModel>;
    constexpr double kLength = 120.0;
    constexpr double kWidth = 80.0;
    constexpr double kThick = 12.0;
    constexpr std::array<kernel::Vec3, 4> kHoles{{{15.0, 15.0, 0.0}, {105.0, 15.0, 0.0}, {15.0, 65.0, 0.0}, {105.0, 65.0, 0.0}}};
    const auto cylinder = [](double radius, double height, const kernel::Vec3& at, const kernel::Vec3& along) {
        return KernelAdapter::MakeCylinder(radius, height, {at, along});
    };
    std::string error;
    const auto combine = [&error](kernel::Result<kernel::Shape>& to, const kernel::Result<kernel::Shape>& with, kernel::BooleanOp op) {
        if (to && with) {
            to = KernelAdapter::Boolean(to.value, with.value, op);
        }
        if (!to || !with) {
            error = to ? with.error : to.error;
        }
    };
    const kernel::Vec3 up{0.0, 0.0, 1.0};
    const kernel::Vec3 back{0.0, 1.0, 0.0};
    const kernel::Vec3 center{60.0, 0.0, 90.0}; // Of the shaft, at the front

    auto plate = KernelAdapter::MakeBox(kLength, kWidth, kThick);
    auto foot = KernelAdapter::MakeBox(kLength, kWidth, 10.0, {0.0, 0.0, kThick});
    for (const auto& hole : kHoles) {
        combine(plate, cylinder(4.5, kThick, hole, up), kernel::BooleanOp::Cut);
        combine(foot, cylinder(4.5, 10.0, {hole.x, hole.y, kThick}, up), kernel::BooleanOp::Cut);
    }
    combine(foot, KernelAdapter::MakeBox(64.0, 30.0, center.z - 22.0, {28.0, 25.0, 22.0}), kernel::BooleanOp::Fuse);
    combine(foot, cylinder(32.0, 30.0, {center.x, 25.0, center.z}, back), kernel::BooleanOp::Fuse);
    combine(foot, cylinder(20.0, 40.0, {center.x, 20.0, center.z}, back), kernel::BooleanOp::Cut);
    auto bush = cylinder(20.0, 34.0, {center.x, 23.0, center.z}, back);
    combine(bush, cylinder(12.0, 40.0, {center.x, 20.0, center.z}, back), kernel::BooleanOp::Cut);
    auto shaft = cylinder(12.0, 110.0, {center.x, -15.0, center.z}, back);
    combine(shaft, cylinder(17.0, 8.0, {center.x, 57.0, center.z}, back), kernel::BooleanOp::Fuse);
    if (!error.empty()) {
        return Out::Failure(error);
    }

    std::vector<FeatureNode> features;
    const std::array<std::pair<const char*, const kernel::Result<kernel::Shape>*>, 4> modeled{
        {{"Base plate", &plate}, {"Bearing block", &foot}, {"Bush", &bush}, {"Shaft", &shaft}}};
    for (const auto& [name, shape] : modeled) {
        auto part = document::MakeImportedBody(name, shape->value);
        if (!part) {
            return Out::Failure(part.error);
        }
        features.push_back(std::move(part.value));
    }
    document::ComponentLibrary library;
    const auto place = [&](const generators::LibraryItem& item, double z, bool turned) {
        int number = 0;
        for (const auto& hole : kHoles) {
            FeatureNode f;
            f.type = FeatureType::Component;
            f.componentFile = generators::LibraryKey(item);
            f.component = library.Load(f.componentFile);
            f.name = f.component->name + ":" + std::to_string(++number);
            f.plane = {{hole.x, hole.y, z}, {0.0, 0.0, turned ? -1.0 : 1.0}, {1.0, 0.0, 0.0}};
            features.push_back(std::move(f));
        }
    };
    place({"iso-4017", "M8", 35.0}, 22.0, false);
    place({"iso-4032", "M8", 0.0}, 0.0, true);
    return Show(document::DocumentOf(std::move(features)));
}

} // namespace spark3d::ui::phone
