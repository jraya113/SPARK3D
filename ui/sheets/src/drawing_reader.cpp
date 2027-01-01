#include "spark3d/ui/sheets/drawing_reader.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"
#endif

#include <QCoreApplication>
#include <QDate>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::ui::sheets {

namespace fs = std::filesystem;
using document::DocumentState;

namespace {

using Properties = std::map<std::string, std::string>;

std::string TextOf(const fs::path& name) {
    const auto text = name.u8string();
    return {text.begin(), text.end()};
}

std::string PropertyOf(const Properties& properties, const char* name) {
    const auto it = properties.find(name);
    return it == properties.end() ? std::string() : it->second;
}

/// The material that a file names. An older file only has the name of a material of the library.
std::optional<materials::Material> MaterialOf(const Properties& properties, const std::string& name) {
    if (auto inside = materials::ReadCsv(PropertyOf(properties, "materialData"), name)) {
        return inside;
    }
    const auto* known = materials::Find(name);
    return known ? std::optional(*known) : std::nullopt;
}

void Prepare(document::DocumentSession& session) {
#ifdef SPARK3D_HAS_SKETCH
    session.SetSketchSolver(sketch::SolveConstraints, [](document::SpaceSketch& space) { return sketch::SolveSpaceConstraints(space); });
#else
    static_cast<void>(session);
#endif
}

/// A part, an assembly or a presentation.
struct Document {
    document::DocumentSession session;
    Properties properties;
    std::optional<document::PresentationViews> views;
};

kernel::Result<Document> Read(const fs::path& file, document::ComponentLibrary& library) {
    using Out = kernel::Result<Document>;
    Document out;
    auto model = file;
    if (package::OwnFileAt(file) == package::OwnFile::Presentation) {
        auto presentation = document::LoadPresentation(file);
        if (!presentation) {
            return Out::Failure(presentation.error);
        }
        model = document::ComponentPath(presentation.value.model);
        out.views = std::move(presentation.value.views);
        out.properties = std::move(presentation.value.properties); // The drawing is that of the presentation.
    }
    auto state = library.Takes(model) ? document::LoadDocument(model, &library)
                                      : kernel::Result<DocumentState>::Failure("It does not belong to these files");
    if (!state) {
        return Out::Failure(out.views ? "Its model " + TextOf(model.filename()) + " cannot be used: " + state.error : state.error);
    }
    if (out.views) {
        for (const char* name : {"material", "materialData"}) {
            out.properties[name] = PropertyOf(state.value.properties, name);
        }
    } else {
        out.properties = state.value.properties;
    }
    Prepare(out.session);
    if (const auto loaded = out.session.LoadState(state.value); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    if (const auto fault = library.RefusesFaults() ? document::FirstFault(out.session.ListFeatures()) : std::string(); !fault.empty()) {
        return Out::Failure(fault);
    }
    return Out::Success(std::move(out));
}

/// What a drawing shows of one file.
struct Drawn {
    std::shared_ptr<drawing::Model> model;
    drawing::DocumentInfo info;
};

Drawn Take(const Document& from, const std::string& name, int source, document::LengthUnit unit) {
    const auto& plain = *materials::Find("Generic");
    const auto material = MaterialOf(from.properties, PropertyOf(from.properties, "material")).value_or(plain);
    const document::DensityOf densityOf = [&](const std::string& wanted, const document::ComponentPart* part) {
        if (!part && wanted == material.name) {
            return material.density;
        }
        return MaterialOf(part ? part->properties : from.properties, wanted).value_or(plain).density;
    };
    const auto lines = PartLines(from.session, material.name, densityOf);
    std::vector<drawing::ModelAnnotation> annotations;
    std::string tolerances;
    const mbd::PartFeatures part(from.session);
    if (const auto set = mbd::AnnotationsOf(from.session, part)) {
        annotations = mbd::Shown(set.value, part);
        tolerances = mbd::GeneralNote(set.value, document::MillimetersIn(unit)); // In the unit of the drawing
    }
    Drawn out;
    out.model = MakeModel(from.session, {ReadSpread(PropertyOf(from.properties, kExplodedProperty)), from.views, {}}, source, std::move(annotations));
    out.info = InfoOf(from.session, name, material.name, material.density, lines, densityOf);
    out.info.tolerances = std::move(tolerances);
    drawing::SetSource(source, out.info);
    return out;
}

/// A drawing in a file of its own shows several others.
kernel::Result<ReadDrawing> ReadSheetFile(const fs::path& file, document::ComponentLibrary& library) {
    using Out = kernel::Result<ReadDrawing>;
    auto read = document::LoadSheetFile(file);
    if (!read) {
        return Out::Failure(read.error);
    }
    auto parsed = drawing::Parse(PropertyOf(read.value.properties, kDrawingProperty));
    if (!parsed) {
        return Out::Failure(parsed.error);
    }
    document::DocumentSession own; // Reads the records
    auto empty = document::DocumentOf({});
    empty.records = std::move(read.value.records);
    if (const auto loaded = own.LoadState(empty); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    const auto unit = document::UnitOf(own);

    ReadDrawing out;
    out.drawing = std::move(parsed.value);
    out.drawing.sources.clear();
    out.info.title = TextOf(file.stem());
    out.info.date = QDate::currentDate().toString(Qt::ISODate).toStdString();
    out.info.unit = document::MillimetersIn(unit);
    std::map<int, drawing::ModelSource> all;
    bool isFirst = true;
    for (const auto& [id, name] : read.value.models) {
        out.drawing.sources.push_back({id, name});
        const auto path = document::ComponentPath(name);
        const QString shown = QString::fromStdString(TextOf(path.filename()));
        auto& source = all[id];
        std::error_code failed;
        if (!fs::exists(path, failed)) {
            source.error = QCoreApplication::translate("Sheets", "%1 is not where the drawing expects it").arg(shown).toStdString();
        } else if (const auto document = Read(path, library); !document) {
            source.error = QCoreApplication::translate("Sheets", "%1 cannot be used: %2").arg(shown, QString::fromStdString(document.error)).toStdString();
        } else {
            auto drawn = Take(document.value, TextOf(path.stem()), id, unit);
            if (drawn.model->Empty()) {
                source.error = QCoreApplication::translate("Sheets", "%1 has no body that a drawing can show").arg(shown).toStdString();
            } else {
                source.model = drawn.model;
            }
            if (std::exchange(isFirst, false)) { // The title block speaks of the first model.
                out.info.material = drawn.info.material;
                out.info.tolerances = drawn.info.tolerances;
                out.info.properties = drawn.info.properties;
            }
            out.info.sources[id] = {std::move(drawn.info.parts), drawn.info.density, std::move(drawn.info.versions), std::move(drawn.info.cuts), std::move(drawn.info.weldDensities)};
            out.info.harnesses.insert(out.info.harnesses.end(), drawn.info.harnesses.begin(), drawn.info.harnesses.end());
        }
        if (!source.error.empty()) {
            out.problems.push_back(source.error);
        }
    }
    out.model = drawing::Model::Of(std::move(all));
    return Out::Success(std::move(out));
}

} // namespace

bool HasContent(const drawing::Sheet& sheet) {
    return !sheet.views.empty() || !sheet.tables.empty() || !sheet.notes.empty() || !sheet.sketches.empty() || !sheet.pictures.empty();
}

bool IsDrawingFile(const fs::path& file) {
    return package::OwnFileAt(file) == package::OwnFile::Drawing;
}

bool HasDrawing(const Properties& properties) {
    const auto text = PropertyOf(properties, kDrawingProperty);
    const auto drawing = text.empty() ? kernel::Result<drawing::Drawing>::Failure({}) : drawing::Parse(text);
    return drawing && std::any_of(drawing.value.sheets.begin(), drawing.value.sheets.end(), HasContent);
}

kernel::Result<ReadDrawing> LoadDrawing(const fs::path& file, const fs::path& released, bool keepsFaults) {
    using Out = kernel::Result<ReadDrawing>;
    auto library = released.empty() ? document::ComponentLibrary() : document::ComponentLibrary::OnlyFrom(released, keepsFaults);
    if (IsDrawingFile(file)) {
        return ReadSheetFile(file, library);
    }
    const auto document = Read(file, library);
    if (!document) {
        return Out::Failure(document.error);
    }
    const auto text = PropertyOf(document.value.properties, kDrawingProperty);
    if (text.empty()) {
        return Out::Failure(QCoreApplication::translate("Sheets", "This file has no drawing").toStdString());
    }
    auto parsed = drawing::Parse(text);
    if (!parsed) {
        return Out::Failure(parsed.error);
    }
    auto drawn = Take(document.value, TextOf(file.stem()), 0, document::UnitOf(document.value.session));
    return Out::Success({std::move(parsed.value), std::move(drawn.model), std::move(drawn.info), {}});
}

} // namespace spark3d::ui::sheets
