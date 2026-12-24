#include "document_exports.hpp"

#include "part_number.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/mbd/step_annotations.hpp"
#include "text_outlines.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kNoMaterial = "Generic"; // What a new document has

} // namespace

kernel::Result<kernel::Shape> AllBodies(const document::ICommandSession& session) {
    std::vector<kernel::Shape> shapes;
    for (const auto& body : session.ListBodies()) {
        auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape;
        }
        shapes.push_back(std::move(shape.value));
    }
    return kernel::MakeCompound(shapes);
}

io::AssemblyDocument AssemblyOf(const document::ICommandSession& session, const std::string& name, const std::vector<std::string>& bodies,
                                const MaterialByBody& materialOf) {
    io::AssemblyDocument assembly;
    assembly.name = name;
    const auto notes = document::ReadBrowserNotes(session);
    const auto& names = notes.bodyNames;
    for (const auto& body : session.ListBodies()) {
        if (!bodies.empty() && std::find(bodies.begin(), bodies.end(), body.id) == bodies.end()) {
            continue;
        }
        if (auto shape = session.GetBodyShape(body.id)) {
            const auto own = names.find(body.id);
            assembly.roots.push_back({own != names.end() ? own->second : body.name.empty() ? body.id : body.name, std::move(shape.value), {}, false, {}, {}});
            auto& part = assembly.roots.back();
            if (const auto color = notes.bodyColors.find(body.id); color != notes.bodyColors.end()) {
                part.hasColor = true;
                part.color = {color->second[0], color->second[1], color->second[2], 1.0};
            }
            if (const auto material = materialOf ? materialOf(body.id) : materials::Material{}; !material.name.empty() && material.name != kNoMaterial) {
                part.material = material.name;
                part.density = material.density;
            }
        }
    }
    return assembly;
}

io::AssemblyDocument AnnotatedAssemblyOf(const document::ICommandSession& session, const std::string& name, const std::vector<std::string>& bodies,
                                         const MaterialByBody& materialOf) {
    auto assembly = AssemblyOf(session, name, bodies, materialOf);
    if (!bodies.empty()) {
        return assembly; // The annotations are about the whole model.
    }
    const auto set = mbd::Parse(session.Record(mbd::kAnnotationsRecord));
    if (!set || (set.value.items.empty() && set.value.general == mbd::GeneralTolerance::None)) {
        return assembly;
    }
    const auto lines = [](const std::string& text, double height, bool) {
        std::vector<std::vector<kernel::Vec2>> out;
        for (const auto& curve : TextOutlines(QString::fromStdString(text), QStringLiteral("Arial"), height)) {
            const auto& first = curve.points.front();
            if (out.empty() || std::hypot(out.back().back().u - first.u, out.back().back().v - first.v) > 1.0e-6 * height) {
                out.push_back({first});
            }
            out.back().insert(out.back().end(), curve.points.begin() + 1, curve.points.end());
        }
        return out;
    };
    mbd::AddToFile(set.value, mbd::PartFeatures(session), lines, assembly);
    return assembly;
}

int TakeAnnotations(const io::AssemblyDocument& file, const std::vector<std::string>& bodies, document::ICommandSession& session) {
    auto set = mbd::Parse(session.Record(mbd::kAnnotationsRecord));
    if (!set) {
        return static_cast<int>(file.annotations.size());
    }
    const auto general = set.value.general;
    const auto read = mbd::ReadFromFile(file, bodies, session, std::move(set.value));
    if (read.added > 0 || read.set.general != general) {
        session.SetRecord(mbd::kAnnotationsRecord, mbd::Serialize(read.set));
    }
    return read.leftOut;
}

presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material) {
    presentation::PresentationDocument doc;
    doc.title = title;
    int index = 0;
    for (const auto& body : session.ListBodies()) {
        const std::string name = body.name.empty() ? body.id : body.name;
        doc.partCatalog.push_back({body.id, name, PartNumber(body.id), material, 1});
        presentation::BuildStep step;
        step.orderIndex = ++index;
        step.id = "step_" + std::to_string(index);
        step.title = "Install " + name;
        step.instructionText = "Position and fasten " + body.id;
        step.partStates.push_back({body.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(step);
    }
    return doc;
}

} // namespace spark3d::ui::desktop
