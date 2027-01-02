#include "document_exports.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/copy_names.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/mbd/annotation_views.hpp"
#include "spark3d/mbd/step_annotations.hpp"
#include "spark3d/mbd/step_product.hpp"
#include "spark3d/mbd/step_views.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "text_outlines.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kNoMaterial = "Generic"; // What a new document has

/// Those that AssemblyOf makes parts of, in the same order
std::vector<std::string> WrittenBodies(const document::ICommandSession& session, const std::vector<std::string>& chosen) {
    std::vector<std::string> out;
    for (const auto& body : session.ListBodies()) {
        if ((chosen.empty() || std::find(chosen.begin(), chosen.end(), body.id) != chosen.end()) && session.GetBodyShape(body.id)) {
            out.push_back(body.id);
        }
    }
    return out;
}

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
    const auto all = session.ListBodies();
    std::vector<std::string> ids;
    for (const auto& body : all) {
        ids.push_back(body.id);
    }
    // Other programs show these names, and "Mirror1" does not say which part it is. What the user typed comes first.
    auto names = document::NamesOfCopies(session.ListFeatures(), ids);
    for (const auto& [body, own] : notes.bodyNames) {
        names[body] = own;
    }
    for (const auto& body : all) {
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

std::vector<std::vector<kernel::Vec2>> TextAsLines(const std::string& text, double height, bool /*bold*/) {
    std::vector<std::vector<kernel::Vec2>> out;
    for (const auto& curve : TextOutlines(QString::fromStdString(text), QStringLiteral("Arial"), height)) {
        const auto& first = curve.points.front();
        if (out.empty() || std::hypot(out.back().back().u - first.u, out.back().back().v - first.v) > 1.0e-6 * height) {
            out.push_back({first});
        }
        out.back().insert(out.back().end(), curve.points.begin() + 1, curve.points.end());
    }
    return out;
}

io::AssemblyDocument AnnotatedAssemblyOf(const document::ICommandSession& session, const std::string& name, const std::vector<std::string>& bodies,
                                         const MaterialByBody& materialOf) {
    auto assembly = AssemblyOf(session, name, bodies, materialOf);
    const mbd::PartFeatures part(session);
    const auto set = mbd::AnnotationsOf(session, part);
    const auto written = WrittenBodies(session, bodies);
    mbd::AddProductToFile(session, set.value, written, assembly);
    if (!bodies.empty() || !set) {
        return assembly; // The annotations are about the whole model.
    }
    std::map<int, std::size_t> places;
    if (!set.value.items.empty() || set.value.general != mbd::GeneralTolerance::None) {
        places = mbd::AddToFile(set.value, part, TextAsLines, assembly);
    }
    const auto onParts = mbd::AddPartsToFile(mbd::ComponentAnnotations(session, true), part, written, TextAsLines, assembly);
    mbd::AddViewsToFile(document::ReadRepresentations(session), places, onParts, assembly);
    return assembly;
}

int TakeAnnotations(const io::AssemblyDocument& file, const std::vector<std::string>& bodies, document::ICommandSession& session) {
    auto set = mbd::Parse(session.Record(mbd::kAnnotationsRecord));
    if (!set) {
        return static_cast<int>(file.annotations.size());
    }
    const auto before = set.value;
    auto read = mbd::ReadFromFile(file, bodies, session, std::move(set.value));
    const bool isNew = session.ListBodies().size() == bodies.size(); // Nothing but the file is in the document.
    const bool hasData = isNew && mbd::TakeProductFromFile(file, session, read.set);
    if (read.added > 0 || hasData || read.set.general != before.general) {
        mbd::StoreInActiveView(session, read.set);
    }
    if (isNew && !file.views.empty()) { // The views of a part say nothing about the others in the document.
        auto representations = document::ReadRepresentations(session);
        mbd::TakeViewsFromFile(file, read.ids, representations);
        document::StoreRepresentations(session, representations);
    }
    return read.leftOut + read.asNotes;
}

} // namespace spark3d::ui::desktop
