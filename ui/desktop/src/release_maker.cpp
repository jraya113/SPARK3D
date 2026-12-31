#include "release_maker.hpp"

#include "file_path.hpp"
#include "material_catalog.hpp"
#include "read_model.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"
#include "spark3d/ui/sheets/sheet_painter.hpp"

#ifdef SPARK3D_HAS_MODEL_EXPORT
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QCoreApplication>

#include <exception>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

namespace fs = std::filesystem;
using package::OwnFile;

QString Say(const char* text) { return QCoreApplication::translate("ReleaseMaker", text); }

QString Q(const std::string& text) { return QString::fromStdString(text); }

class Maker {
public:
    Maker(const QString& revision, const services::pdm::ReleaseKinds& kinds, fs::path released, fs::path folder,
          const std::function<bool()>& isStopped)
        : revision_(revision), kinds_(kinds), released_(std::move(released)), folder_(std::move(folder)), isStopped_(isStopped) {}

    /// `address` is the file, or a document in it. `name` is what the user calls it.
    void Make(const fs::path& address, const QString& name) {
        if (isStopped_()) {
            return;
        }
        try {
            const auto kind = package::OwnFileAt(address);
            if (kind == OwnFile::Drawing) {
                MakeSheets(address, name);
            } else if (kind == OwnFile::Presentation) {
                const auto presentation = document::LoadPresentation(address);
                if (!presentation) {
                    Miss(name, Q(presentation.error));
                } else if (sheets::HasDrawing(presentation.value.properties)) {
                    MakeSheets(address, name);
                }
            } else if (package::IsModel(kind)) {
                MakeModel(address, name);
            }
        } catch (const std::exception& error) { // Such as too little memory. The other documents may still work.
            Miss(name, QString::fromUtf8(error.what()));
        }
    }

    [[nodiscard]] MadeFiles Take() { return std::move(made_); }

private:
    void Miss(const QString& name, const QString& why) { made_.problems << QStringLiteral("%1: %2").arg(name, why); }

    /// A name that no other file here has. Capital and small letters count as the same.
    [[nodiscard]] fs::path PlaceFor(const QString& name, const QString& ending) {
        QString full = revision_.isEmpty() ? name : Say("%1 Rev %2").arg(name, revision_);
        for (int number = 2; !names_.insert((full + ending).toLower()).second; ++number) {
            full = QStringLiteral("%1 (%2)").arg(revision_.isEmpty() ? name : Say("%1 Rev %2").arg(name, revision_)).arg(number);
        }
        return folder_ / ToPath(full + ending);
    }

    void Took(const fs::path& file, const QString& name, bool ok, const std::string& error) {
        if (ok) {
            made_.files.push_back(file);
        } else {
            Miss(name, Q(error));
        }
    }

    void MakeSheets(const fs::path& address, const QString& name) {
        if (!kinds_.pdf && !kinds_.dxf) {
            return;
        }
        auto read = sheets::LoadDrawing(address, released_);
        if (!read) {
            Miss(name, Q(read.error));
            return;
        }
        for (const auto& problem : read.value.problems) {
            Miss(name, Q(problem));
        }
        if (!read.value.problems.empty()) {
            return; // A workshop must not get a sheet that lacks a model.
        }
        read.value.info.properties["REVISION"] = revision_.toStdString(); // Only for a drawing that says none itself
        std::vector<std::pair<QString, drawing::SheetGraphics>> composed;
        const auto& all = read.value.drawing.sheets;
        for (std::size_t i = 0; i < all.size() && !isStopped_(); ++i) {
            if (all[i].isPrinted && sheets::HasContent(all[i])) {
                composed.emplace_back(Say("%1 Sheet %2").arg(name).arg(i + 1), read.value.Compose(i));
            }
        }
        if (composed.empty() || isStopped_()) {
            return;
        }
        if (kinds_.pdf) {
            std::vector<drawing::SheetGraphics> pages;
            for (const auto& sheet : composed) {
                pages.push_back(sheet.second);
            }
            const auto file = PlaceFor(name, QStringLiteral(".pdf"));
            const auto written = sheets::WriteSheetsPdf(pages, QString::fromStdU16String(file.u16string()), name);
            Took(file, name, written.ok, written.error);
        }
        if (kinds_.dxf) {
            for (const auto& [sheetName, sheet] : composed) {
                const auto file = PlaceFor(composed.size() == 1 ? name : sheetName, QStringLiteral(".dxf"));
                const auto written = drawing::ExportDxf(sheet, file);
                Took(file, sheetName, written.ok, written.error);
            }
        }
    }

    void MakeModel(const fs::path& address, const QString& name) {
        document::DocumentSession session;
        const auto state = ReadModel(address, session, released_);
        if (!state) {
            Miss(name, Q(state.error));
            return;
        }
        if (kinds_.step && !session.ListBodies().empty()) {
            MakeStep(session, state.value.properties, name);
        }
        if (sheets::HasDrawing(state.value.properties)) {
            MakeSheets(address, name);
        }
    }

    void MakeStep([[maybe_unused]] const document::DocumentSession& session, [[maybe_unused]] const std::map<std::string, std::string>& properties,
                  const QString& name) {
#ifdef SPARK3D_HAS_MODEL_EXPORT
        const auto features = session.ListFeatures();
        const auto own = document::BodyMaterials(session);
        const auto materialOf = [&](const std::string& body) {
            const auto placed = document::ComponentOfBody(features, body);
            std::optional<materials::Material> material;
            if (placed.component && placed.component->component) {
                material = MaterialOf(placed.component->component->properties);
            } else if (const auto found = own.find(body); found != own.end()) {
                material = MaterialOf(properties, found->second);
            } else {
                material = MaterialOf(properties);
            }
            return material.value_or(materials::Material{});
        };
        const auto model = AnnotatedAssemblyOf(session, name.toStdString(), {}, materialOf);
        const auto file = PlaceFor(name, QStringLiteral(".step"));
        const auto written = io::IoPipeline::ExportStep(model, file);
        Took(file, name, written.ok, written.error);
#else
        Miss(name, Say("This program cannot write STEP files."));
#endif
    }

    QString revision_;
    services::pdm::ReleaseKinds kinds_;
    fs::path released_;
    fs::path folder_;
    const std::function<bool()>& isStopped_;
    std::set<QString> names_;
    MadeFiles made_;
};

} // namespace

MadeFiles MakeReleaseFiles(const fs::path& file, const QString& revision, const services::pdm::ReleaseKinds& kinds, const fs::path& released,
                           const fs::path& folder, const std::function<bool()>& isStopped) {
    Maker maker(revision, kinds, released, folder, isStopped);
    const QString name = QString::fromStdU16String(file.stem().u16string());
    const auto documents = package::DocumentsIn(file);
    if (documents.empty()) { // An old file, which holds one document as text
        maker.Make(file, name);
    }
    for (const auto& each : documents) {
        maker.Make(package::AddressOf({file, each.inside}), each.inside.empty() ? name : Q(package::FitName(each.name)));
    }
    return maker.Take();
}

} // namespace spark3d::ui::desktop
