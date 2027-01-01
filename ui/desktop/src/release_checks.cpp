#include "release_checks.hpp"

#include "material_catalog.hpp"
#include "read_model.hpp"
#include "spark3d/assembly/clearance.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/clearance_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"
#include "spark3d/viewport/measurement.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#endif

#include <QCoreApplication>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

namespace fs = std::filesystem;
using document::CheckKind;
using package::OwnFile;

constexpr std::size_t kMostPerDocument = 30;
constexpr const char* kNoMaterial = "Generic"; // What a new document has

QString Say(const char* text) { return QCoreApplication::translate("ReleaseChecks", text); }
QString Q(const std::string& text) { return QString::fromStdString(text); }

/// Checks one part or assembly.
class ModelChecker {
public:
    ModelChecker(const document::DocumentSession& session, const std::map<std::string, std::string>& properties)
        : session_(session), features_(session.ListFeatures()), own_(document::BodyMaterials(session)) {
        const auto material = properties.find(kMaterialKey);
        material_ = material == properties.end() || material->second == kNoMaterial ? std::string() : material->second;
        for (const auto& body : session.ListBodies()) {
            names_[body.id] = Q(body.name.empty() ? body.id : body.name);
        }
    }

    void Rules(const std::vector<document::ModelCheck>& rules) {
        document::CheckSources sources;
        sources.materialOf = [this](const std::string& body) { return MaterialNameOf(body); };
        sources.densityOf = [this](const std::string& body) {
            const auto material = FindMaterial(Q(MaterialNameOf(body)));
            return material ? material->density : materials::Find(kNoMaterial)->density;
        };
        for (const auto& finding : document::RunChecks(session_, rules, sources)) {
            const auto& rule = rules.at(finding.check);
            // How a placed part is made is a matter of its own file.
            const bool isGeneral = rule.kind == CheckKind::Healthy || rule.kind == CheckKind::Closed || rule.kind == CheckKind::HasMaterial;
            if (isGeneral || !PartOf(finding.bodyId)) {
                Add(finding.bodyId.empty() ? Q(finding.text) : QStringLiteral("%1: %2").arg(NameOf(finding.bodyId), Q(finding.text)), rule.isError);
            }
        }
    }

    /// Parts that take the same room. Screws in their threads and pairs that someone accepted are right.
    void Overlaps(const std::function<bool()>& goesOn) {
        if (std::ranges::none_of(features_, [](const auto& f) { return f.component != nullptr; })) {
            return;
        }
        std::vector<assembly::CheckedPart> parts;
        for (const auto& [body, name] : names_) {
            if (const auto shape = session_.GetBodyShape(body)) {
                parts.push_back({body, shape.value});
            }
        }
        auto report = assembly::CheckClearances(parts, {0.0, false, document::ReadClearanceSettings(session_).ignored}, [&goesOn](double) { return goesOn(); });
        document::LeaveOutThreads(report, session_);
        document::LeaveOutMeetingWelds(report, session_);
        const auto unit = document::UnitOf(session_);
        for (const auto& pair : report.pairs) {
            if (pair.state == assembly::PairState::Overlap) {
                const QString which = Say("%1 and %2 overlap").arg(NameOf(pair.a), NameOf(pair.b));
                Add(pair.volume > 0.0 ? Say("%1 by %2").arg(which, viewport::VolumeText(pair.volume, unit)) : which, true);
            }
        }
    }

    /// Sketches with loose ends that no feature uses. One that a feature needs closed is an error of that feature already.
    void OpenSketches() {
#ifdef SPARK3D_HAS_SKETCH
        for (const auto& sketch : features_) {
            if (!sketch.sketch || sketch.suppressed || sketch.rolledBack) {
                continue;
            }
            const bool isUsed = std::ranges::any_of(features_, [&](const auto& f) {
                return f.referenceFeatureId == sketch.id || std::ranges::find(f.referenceFeatureIds, sketch.id) != f.referenceFeatureIds.end();
            });
            if (!isUsed && !sketch::SketchEditor(*sketch.sketch).OpenEnds().empty()) {
                Add(Say("%1: the sketch is open, and nothing uses it").arg(Q(sketch.name.empty() ? sketch.id : sketch.name)), false);
            }
        }
#endif
    }

    /// A fault inside of a part can keep the files for others from being made, and shows nowhere else.
    void Refused(const fs::path& address, const fs::path& released) {
        if (std::ranges::any_of(found_, &ReleaseFinding::isError) || std::ranges::none_of(features_, [](const auto& f) { return f.component != nullptr; })) {
            return;
        }
        document::DocumentSession strict;
        if (const auto state = ReadModel(address, strict, released); !state) {
            Add(Q(state.error), true);
        }
    }

    [[nodiscard]] std::vector<ReleaseFinding> Take() { return std::move(found_); }

private:
    void Add(const QString& text, bool isError) {
        // Copies of a part have the same findings.
        if (std::ranges::none_of(found_, [&](const auto& one) { return one.text == text; })) {
            found_.push_back({text, isError});
        }
    }
    [[nodiscard]] QString NameOf(const std::string& body) const {
        const auto name = names_.find(body);
        return name == names_.end() ? Q(body) : name->second;
    }
    [[nodiscard]] const document::ComponentPart* PartOf(const std::string& body) const {
        const auto placed = document::ComponentOfBody(features_, body);
        return placed.component ? placed.component->component.get() : nullptr;
    }
    [[nodiscard]] std::string MaterialNameOf(const std::string& body) const {
        if (const auto* part = PartOf(body)) {
            const auto material = MaterialOf(part->properties);
            return !material || material->name == kNoMaterial ? std::string() : material->name;
        }
        const auto found = own_.find(body);
        return found == own_.end() ? material_ : found->second;
    }

    const document::DocumentSession& session_;
    std::vector<document::FeatureNode> features_;
    std::map<std::string, std::string> own_;
    std::map<std::string, QString> names_;
    std::string material_;
    std::vector<ReleaseFinding> found_;
};

std::vector<ReleaseFinding> CheckDrawing(const fs::path& address, const fs::path& released, bool mustHaveSheets) {
    // With a drawing inside of a model, the faults of the model are known already.
    const auto read = sheets::LoadDrawing(address, released, !mustHaveSheets);
    if (!read) {
        return {{Q(read.error), true}};
    }
    std::vector<ReleaseFinding> found;
    for (const auto& problem : read.value.problems) {
        found.push_back({Q(problem), true});
    }
    if (mustHaveSheets && std::ranges::none_of(read.value.drawing.sheets, sheets::HasContent)) {
        found.push_back({Say("There is nothing on this drawing yet"), false});
    }
    return found;
}

std::vector<ReleaseFinding> CheckModel(const fs::path& address, const std::vector<document::ModelCheck>& rules, const std::function<bool()>& goesOn,
                                       const fs::path& released) {
    document::DocumentSession session;
    const auto state = ReadModel(address, session, released, true);
    if (!state) {
        return {{Q(state.error), true}};
    }
    ModelChecker checker(session, state.value.properties);
    if (session.ListBodies().empty()) {
        if (const auto fault = document::FirstFault(session.ListFeatures()); !fault.empty()) {
            return {{Q(fault), true}};
        }
        return {{Say("There is no body in this model yet"), false}};
    }
    checker.Rules(rules);
    if (goesOn()) {
        checker.Overlaps(goesOn);
    }
    checker.OpenSketches();
    if (!released.empty() && goesOn()) {
        checker.Refused(address, released);
    }
    auto found = checker.Take();
    if (goesOn() && sheets::HasDrawing(state.value.properties)) {
        std::ranges::move(CheckDrawing(address, released, false), std::back_inserter(found));
    }
    return found;
}

std::vector<ReleaseFinding> CheckDocument(const fs::path& address, const std::vector<document::ModelCheck>& rules, const std::function<bool()>& goesOn,
                                          const fs::path& released) {
    try {
        const auto kind = package::OwnFileAt(address);
        if (kind == OwnFile::Drawing) {
            return CheckDrawing(address, released, true);
        }
        if (kind == OwnFile::Presentation) {
            const auto presentation = document::LoadPresentation(address);
            return presentation ? std::vector<ReleaseFinding>{} : std::vector<ReleaseFinding>{{Q(presentation.error), true}};
        }
        return package::IsModel(kind) ? CheckModel(address, rules, goesOn, released) : std::vector<ReleaseFinding>{};
    } catch (const std::exception& error) { // Such as too little memory. The other documents may still work.
        return {{QString::fromUtf8(error.what()), true}};
    }
}

} // namespace

std::vector<ReleaseFinding> CheckForRelease(const fs::path& file, const std::vector<document::ModelCheck>& rules, const std::function<bool()>& goesOn,
                                            const fs::path& released) {
    std::vector<ReleaseFinding> all;
    const auto take = [&all](std::vector<ReleaseFinding> found, const QString& name) {
        std::ranges::stable_partition(found, &ReleaseFinding::isError);
        const auto count = found.size();
        if (count > kMostPerDocument) {
            found.resize(kMostPerDocument);
            found.push_back({Say("%1 more findings").arg(count - kMostPerDocument), false});
        }
        for (auto& one : found) {
            all.push_back({name.isEmpty() ? one.text : QStringLiteral("%1: %2").arg(name, one.text), one.isError});
        }
    };
    const auto documents = package::DocumentsIn(file);
    if (documents.empty()) { // An old file, which holds one document as text, or a file of another program
        take(CheckDocument(file, rules, goesOn, released), {});
    }
    for (const auto& each : documents) {
        if (goesOn()) {
            take(CheckDocument(package::AddressOf({file, each.inside}), rules, goesOn, released), documents.size() == 1 ? QString() : Q(each.name));
        }
    }
    return all;
}

} // namespace spark3d::ui::desktop
