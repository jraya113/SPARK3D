#include "model_files.hpp"

#include "mesh_conversion.hpp"
#include "model_file_parts.hpp"
#include "background_work.hpp"
#include "file_dialogs.hpp"
#include "material_catalog.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "weld_commands.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/mbd/step_product.hpp"
#include "spark3d/process/native_cad_reader.hpp"
#include "spark3d/process/temporary_folder.hpp"
#ifdef SPARK3D_HAS_RECOGNITION
#include "spark3d/recognition/design_history.hpp"
#endif
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/file_formats.hpp"
#endif

#include <QComboBox>
#include <QCoreApplication>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

#ifdef SPARK3D_HAS_PRESENTATION
std::string AddBody(const std::string& name, const kernel::Shape& shape, std::vector<document::FeatureNode>& out) {
    auto body = document::MakeImportedBody(name, shape);
    if (body) {
        out.push_back(std::move(body.value));
    }
    return body.error;
}

/// Length of 1 in the file, in millimeters.
struct Unit {
    const char* name;
    double length;
};
constexpr std::array kUnits{
    Unit{QT_TRANSLATE_NOOP("spark3d::ui::desktop::DesktopWorkspace", "Millimeters"), 1.0},
    Unit{QT_TRANSLATE_NOOP("spark3d::ui::desktop::DesktopWorkspace", "Centimeters"), 10.0},
    Unit{QT_TRANSLATE_NOOP("spark3d::ui::desktop::DesktopWorkspace", "Meters"), 1000.0},
    Unit{QT_TRANSLATE_NOOP("spark3d::ui::desktop::DesktopWorkspace", "Inches"), 25.4},
};

struct MeshSummary {
    std::size_t triangles = 0;
    kernel::Vec3 size{};
};

MeshSummary Summarize(const std::vector<io::MeshPart>& parts) {
    MeshSummary out;
    bool first = true;
    kernel::Vec3 low;
    kernel::Vec3 high;
    for (const auto& part : parts) {
        out.triangles += part.mesh.corners.size();
        for (const auto& p : part.mesh.points) {
            low = first ? p : kernel::Vec3{std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = first ? p : kernel::Vec3{std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            first = false;
        }
    }
    out.size = {high.x - low.x, high.y - low.y, high.z - low.z};
    return out;
}
#endif

} // namespace

/// The parts of other programs that cadmpeg reads
const QStringList& NativeEndings() {
    static const QStringList kEndings{QStringLiteral("sldprt"), QStringLiteral("ipt")};
    return kEndings;
}

QString OpenFilter(bool withDocuments) {
    QStringList all;
    QStringList single;
    if (withDocuments) {
        all << ModelPatterns();
        single << ModelFilter();
        if (kCoreCanOpenPickedFiles) { // Its model is in another file.
            all << PresentationPatterns();
            single << Tr("Spark Designer Presentations (%1)").arg(PresentationPatterns());
            all << DrawingPatterns();
            single << Tr("Spark Designer Drawings (%1)").arg(DrawingPatterns());
        }
        all << QStringLiteral("*.ork");
        single << Tr("OpenRocket Designs (*.ork)");
#ifdef SPARK3D_HAS_BUILDINGS
        all << QStringLiteral("*.ifc");
        single << Tr("Buildings (*.ifc)");
#endif
    }
#ifdef SPARK3D_HAS_PRESENTATION
    for (const auto& format : io::FileFormats()) {
        all << Patterns(format);
        single << Tr("%1 Files (%2)").arg(Text(format.name), Patterns(format));
    }
    if (kCoreCanOpenPickedFiles) { // cadmpeg is a program of its own, which tablets don't allow.
        all << QStringLiteral("*.sldprt") << QStringLiteral("*.ipt");
        single << Tr("SolidWorks Parts (*.sldprt)") << Tr("Inventor Parts (*.ipt)");
    }
    all << QStringLiteral("*.kicad_pcb");
    single << Tr("KiCad Boards (*.kicad_pcb)");
#endif
    single.prepend(Tr("All Supported Files (%1)").arg(all.join(QLatin1Char(' '))));
    return single.join(QStringLiteral(";;"));
}

#ifdef SPARK3D_HAS_PRESENTATION
QString DesktopWorkspace::TakeLooks(const io::AssemblyDocument& file, ImportedParts& out) {
    std::set<QString> unknown;
    for (const auto& part : file.roots) {
        auto& look = out.looks.emplace_back();
        if (part.hasColor) {
            look.color = std::array{part.color.r, part.color.g, part.color.b};
        }
        look.material = MaterialFromOtherProgram(part.material, part.density);
        if (!look.material && NamesMaterial(part.material)) {
            unknown.insert(QString::fromStdString(part.material));
        }
    }
    return unknown.empty() ? QString()
                           : tr("Spark Designer does not know these materials of the file, which has no density for them: %1.")
                                 .arg(QStringList(unknown.begin(), unknown.end()).join(QStringLiteral(", ")));
}

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportNativePart(const QString& file, const document::ICommandSession* into) {
    using Out = kernel::Result<DesktopWorkspace::ImportedParts>;
    auto program = cadmpegProgram_;
    if (program.empty()) {
#ifdef Q_OS_WIN
        constexpr const char* kProgram = "/cadmpeg.exe";
#else
        constexpr const char* kProgram = "/cadmpeg";
#endif
        program = ToPath(QCoreApplication::applicationDirPath() + QString::fromLatin1(kProgram));
    }
    if (std::error_code ec; !std::filesystem::is_regular_file(program, ec)) {
        return Out::Failure("This device cannot read files of SolidWorks and Inventor. Save the part as STEP in that program, and open the STEP file");
    }

    constexpr auto kLongest = std::chrono::minutes(2); // For cadmpeg. Usual parts take a second.
    std::string error;
    io::AssemblyDocument model;
#ifdef SPARK3D_HAS_RECOGNITION
    recognition::RecognitionOptions options;
    options.secondsAtMost = 90.0;
    if (into) {
        const auto state = into->ExportState();
        options.firstFeatureNumber = state.nextFeatureNum;
        options.bodyId = "body_" + std::to_string(state.nextBodyNum);
    }
    auto history = kernel::Result<recognition::RebuiltHistory>::Failure("The file has no design history");
#else
    static_cast<void>(into);
#endif
    const auto work = [&](const std::atomic<bool>& canceled) {
        const process::TemporaryFolder folder("spark3d_native_");
        if (folder.Path().empty()) {
            error = "No temporary folder could be created";
            return;
        }
        process::NativeCadFiles files;
        error = process::ReadNativeCad(program, ToPath(file), folder.Path(), kLongest, files);
        if (!error.empty() || canceled) {
            return;
        }
        auto read = io::ReadExactFile(files.shape);
        if (!read) {
            error = read.error;
            return;
        }
        model = std::move(read.value);
#ifdef SPARK3D_HAS_RECOGNITION
        if (model.roots.size() != 1 || files.history.empty()) {
            return;
        }
        std::ifstream in(files.history, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        options.cancelled = &canceled;
        history = recognition::RebuildHistory(text, model.roots.front().shape, options);
#endif
    };
    if (!RunInBackground(this, tr("Open Part"), tr("Reading the part and rebuilding its steps…"), QStringLiteral("nativePartProgress"), work)) {
        return Out::Success({}); // The user changed their mind.
    }
    if (!error.empty()) {
        return Out::Failure(std::move(error));
    }
    if (model.roots.empty()) {
        return Out::Failure("The file has no parts");
    }

    ImportedParts out;
    const QString materials = TakeLooks(model, out);
    if (mbd::HasDefinition(model)) {
        out.annotated = std::make_shared<const io::AssemblyDocument>(model);
    }
#ifdef SPARK3D_HAS_RECOGNITION
    if (history && history.value.complete) {
        out.hasSteps = true;
        out.features = std::move(history.value.features);
        out.repairs = QLatin1Char(' ') + tr("Its %n step(s) can be edited, and the shape is the same as in the file.", nullptr, history.value.rebuilt);
        if (history.value.suppressed > 0) {
            out.repairs += QLatin1Char(' ') + tr("%n step(s) that are switched off in the file or change nothing were left out.", nullptr, history.value.suppressed);
        }
        out.note = materials;
        return Out::Success(std::move(out));
    }
    QString why = QString::fromStdString(history ? history.value.problem : history.error);
    if (history && !history.value.problemStep.empty()) {
        why = tr("Step \"%1\" could not be rebuilt: %2").arg(QString::fromStdString(history.value.problemStep), why);
    }
#else
    const QString why = tr("This build cannot rebuild steps");
#endif
    const std::string name = QFileInfo(file).completeBaseName().toStdString();
    for (const auto& part : model.roots) {
        if (auto failed = AddBody(model.roots.size() == 1 || part.name.empty() ? name : part.name, part.shape, out.features); !failed.empty()) {
            return Out::Failure(std::move(failed));
        }
    }
    out.note = tr("The shape is exact, but its steps cannot be edited. %1.").arg(why) + (materials.isEmpty() ? QString() : QLatin1Char(' ') + materials);
    return Out::Success(std::move(out));
}
#endif

/// Reads a file into bodies or a mesh
class FileImport {
public:
    FileImport(DesktopWorkspace& workspace, const QString& file, const document::ICommandSession* into)
        : workspace_(workspace), file_(file), into_(into) {}

    kernel::Result<DesktopWorkspace::ImportedParts> Run();

private:
    using Out = kernel::Result<DesktopWorkspace::ImportedParts>;

    std::optional<kernel::Result<DesktopWorkspace::ImportedParts>> ReadSolids();
    std::optional<kernel::Result<DesktopWorkspace::ImportedParts>> Ask();
    void Build(const std::atomic<bool>& stop);
    kernel::Result<DesktopWorkspace::ImportedParts> Finish();

    DesktopWorkspace& workspace_;
    const QString& file_;
    const document::ICommandSession* into_;
    std::filesystem::path path_;
    const io::FileFormat* format_ = nullptr;
    std::string fileName_;
    DesktopWorkspace::ImportedParts out_;
    kernel::Result<std::vector<io::MeshPart>> read_;
    MeshSummary summary_;
    std::size_t faces_ = 0;
    bool tooManyFaces_ = false;
    std::optional<ParameterDialog> dlg_;
    bool wantsSolid_ = false;
    double factor_ = 0.0;
    std::size_t target_ = 0;
    std::size_t trianglesAfter_ = 0;
    std::size_t facesLeft_ = 0;
    int kept_ = 0;
    kernel::ClosedGaps gaps_;
    std::string reason_;
    std::vector<kernel::Result<kernel::Shape>> shapes_;
};

kernel::Result<DesktopWorkspace::ImportedParts> FileImport::Run() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (NativeEndings().contains(QFileInfo(file_).suffix(), Qt::CaseInsensitive)) {
        return workspace_.ImportNativePart(file_, into_);
    }
    if (QFileInfo(file_).suffix().compare(QStringLiteral("kicad_pcb"), Qt::CaseInsensitive) == 0) {
        return workspace_.ImportKicadBoard(file_);
    }
    path_ = ToPath(file_);
    format_ = io::FormatOf(path_);
    if (!format_) {
        return Out::Failure("Spark Designer cannot open this kind of file");
    }
    fileName_ = QFileInfo(file_).completeBaseName().toStdString();
    if (auto early = ReadSolids()) {
        return std::move(*early);
    }

    read_ = [this]() {
        const WaitCursor wait;
        return io::ReadMeshFile(path_);
    }();
    if (!read_) {
        return Out::Failure(read_.error);
    }
    summary_ = Summarize(read_.value);
    faces_ = [this]() {
        const WaitCursor wait;
        if (summary_.triangles <= kernel::kMaxFacesOfMeshSolid) {
            return summary_.triangles;
        }
        std::size_t sum = 0;
        for (const auto& part : read_.value) {
            sum += kernel::EstimateFaces(part.mesh);
        }
        return sum;
    }();
    tooManyFaces_ = faces_ > kernel::kMaxFacesOfMeshSolid;

    if (auto early = Ask()) {
        return std::move(*early);
    }
    return Finish();
#else
    static_cast<void>(file);
    static_cast<void>(into);
    return Out::Failure("This build can only open Spark Designer documents");
#endif
}

std::optional<kernel::Result<DesktopWorkspace::ImportedParts>> FileImport::ReadSolids() {
    if (!format_->isMesh) {
        const WaitCursor wait;
        const auto read = io::ReadExactFile(path_);
        if (!read) {
            return Out::Failure(read.error);
        }
        for (const auto& part : read.value.roots) {
            if (auto error = AddBody(part.name, part.shape, out_.features); !error.empty()) {
                return Out::Failure(std::move(error));
            }
        }
        out_.note = DesktopWorkspace::TakeLooks(read.value, out_);
        if (mbd::HasDefinition(read.value)) {
            out_.annotated = std::make_shared<const io::AssemblyDocument>(read.value);
        }
        return out_.features.empty() ? Out::Failure("The file has no parts") : Out::Success(std::move(out_));
    }
    return std::nullopt;
}

std::optional<kernel::Result<DesktopWorkspace::ImportedParts>> FileImport::Ask() {
    dlg_.emplace(DesktopWorkspace::tr("Import Mesh"), &workspace_);
    const auto* result = dlg_->AddChoice(QStringLiteral("result"), DesktopWorkspace::tr("Import as:"),
                                         {DesktopWorkspace::tr("Solid"), DesktopWorkspace::tr("Mesh")});
    const QComboBox* unit = nullptr;
    if (!format_->knowsUnits) {
        QStringList names;
        for (const auto& u : kUnits) {
            names << Tr(u.name);
        }
        unit = dlg_->AddChoice(QStringLiteral("unit"), DesktopWorkspace::tr("Units in the file:"), names);
    }
    const auto scale = [&unit]() {
        return unit ? kUnits[static_cast<std::size_t>(std::max(0, unit->currentIndex()))].length : 1.0;
    };
    const SimplifyInputs simplify = AddSimplify((*dlg_), summary_.triangles, tooManyFaces_);
    if (simplify.on && tooManyFaces_) {
        // Only a solid needs fewer triangles.
        QObject::connect(result, &QComboBox::currentIndexChanged, simplify.on,
                         [on = simplify.on](int index) { on->setChecked(index == 0); });
    }
    auto* note = dlg_->AddNote(QStringLiteral("meshSize"));
    const auto describe = [&]() {
        const std::array size{summary_.size.x * scale(), summary_.size.y * scale(), summary_.size.z * scale()};
        QString text = DesktopWorkspace::tr("%1 triangles\n%2")
                           .arg(QLocale().toString(static_cast<qulonglong>(summary_.triangles)), viewport::SizeText(size, workspace_.Unit(), 1));
        if (tooManyFaces_ && result->currentIndex() == 0) {
            text += QLatin1Char('\n') + DescribeTooManyFaces(faces_);
        }
        note->setText(text);
    };
    describe();
    QObject::connect(&(*dlg_), &ParameterDialog::ValueChanged, note, describe);
    if (!dlg_->Run()) {
        return Out::Success({});
    }

    wantsSolid_ = result->currentIndex() == 0;
    factor_ = scale();
    target_ = simplify.Target();
    facesLeft_ = kernel::kMaxFacesOfMeshSolid;
    return std::nullopt;
}

void FileImport::Build(const std::atomic<bool>& stop) {
    for (auto& part : read_.value) {
        if (stop) {
            return;
        }
        for (auto& p : part.mesh.points) {
            p = {p.x * factor_, p.y * factor_, p.z * factor_};
        }
        if (target_ > 0) {
            // Each part keeps its share, and enough for a simple shape.
            constexpr double kFewestOfPart = 12.0;
            const double share = static_cast<double>(part.mesh.corners.size()) / static_cast<double>(summary_.triangles);
            part.mesh = kernel::SimplifyMesh(
                part.mesh, static_cast<std::size_t>(std::max(kFewestOfPart, share * static_cast<double>(target_))));
            trianglesAfter_ += part.mesh.corners.size();
        }
        kernel::Result<kernel::Shape> shape;
        if (wantsSolid_) {
            kernel::ClosedGaps closed;
            shape = kernel::SolidFromMesh(part.mesh, facesLeft_, &closed);
            if (shape) {
                gaps_.count += closed.count;
                gaps_.largest = std::max(gaps_.largest, closed.largest);
                facesLeft_ -= std::min(facesLeft_, kernel::KernelAdapter::EnumerateFaces(shape.value).size());
            } else {
                ++kept_;
                reason_ = reason_.empty() ? shape.error : reason_;
            }
        }
        shapes_.push_back(shape ? std::move(shape) : kernel::MakeMeshShape(part.mesh));
    }
}

kernel::Result<DesktopWorkspace::ImportedParts> FileImport::Finish() {
    if (!BuildSolids(&workspace_, DesktopWorkspace::tr("Import Mesh"), wantsSolid_ ? summary_.triangles : 0,
                     [this](const std::atomic<bool>& stop) { Build(stop); })) {
        return Out::Success({});
    }
    const WaitCursor wait;
    for (std::size_t i = 0; i < shapes_.size(); ++i) {
        const auto& part = read_.value[i];
        const auto& shape = shapes_[i];
        auto error = shape ? AddBody(part.name.empty() ? fileName_ : part.name, shape.value, out_.features) : shape.error;
        if (!error.empty()) {
            return Out::Failure(std::move(error));
        }
    }
    out_.repairs = (target_ > 0 ? DescribeSimplified(summary_.triangles, trianglesAfter_) : QString()) + DescribeGaps(gaps_, workspace_.Unit());
    if (kept_ > 0) {
        const QString why = QString::fromStdString(reason_);
        out_.note = read_.value.size() == 1
                        ? DesktopWorkspace::tr("Imported as a mesh, not as a solid. %1.").arg(why)
                        : DesktopWorkspace::tr("%1 of %2 parts stay a mesh. %3.").arg(kept_).arg(read_.value.size()).arg(why);
    }
    return Out::Success(std::move(out_));
}

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportFile(const QString& file, const document::ICommandSession* into) {
    return FileImport(*this, file, into).Run();
}

int DesktopWorkspace::AddFileAnnotations(const ImportedParts& parts, const std::vector<std::string>& bodies, document::ICommandSession& session) {
#ifdef SPARK3D_HAS_PRESENTATION
    return parts.annotated ? TakeAnnotations(*parts.annotated, bodies, session) : 0;
#else
    static_cast<void>(parts);
    static_cast<void>(bodies);
    static_cast<void>(session);
    return 0;
#endif
}

QString DesktopWorkspace::LeftOutAnnotations(int count) {
    return tr("%n annotation(s) of the file were left out or read only in part, because Spark Designer cannot take over everything that they say.", nullptr, count);
}

document::CommandResult DesktopWorkspace::AddFileLooks(const ImportedParts& parts, const std::vector<std::string>& bodies, document::ICommandSession& session) {
    auto notes = document::ReadBrowserNotes(session);
    std::map<std::string, std::vector<std::string>> made; // The bodies of each material
    for (std::size_t i = 0; i < std::min(parts.looks.size(), bodies.size()); ++i) {
        const auto& look = parts.looks[i];
        if (look.color) {
            notes.bodyColors[bodies[i]] = *look.color;
        }
        if (look.material) {
            made[look.material->name].push_back(bodies[i]);
            const auto same = [&look](const auto& other) { return other.name == look.material->name; };
            if (std::none_of(materialsInFile_.begin(), materialsInFile_.end(), same)) {
                materialsInFile_.push_back(*look.material); // Its values go into the file.
            }
        }
    }
    auto done = notes == document::ReadBrowserNotes(session) ? document::CommandResult::Success("Import") : document::StoreBrowserNotes(session, notes);
    for (const auto& [name, of] : made) {
        done = done.ok ? document::SetBodyMaterials(session, of, name) : done;
    }
    return done;
}

void DesktopWorkspace::AddFileLooks(const ImportedParts& parts, document::DocumentState& state) {
    document::BrowserNotes notes;
    std::map<std::string, std::string> ofBodies;
    std::vector<materials::Material> used;
    const auto bodies = document::BodiesMadeBy(state.features);
    for (std::size_t i = 0; i < std::min(parts.looks.size(), bodies.size()); ++i) {
        const auto& look = parts.looks[i];
        const auto& body = bodies[i];
        if (look.color) {
            notes.bodyColors[body] = *look.color;
        }
        if (look.material) {
            ofBodies[body] = look.material->name;
            const auto same = [&look](const auto& other) { return other.name == look.material->name; };
            if (std::none_of(used.begin(), used.end(), same)) {
                used.push_back(*look.material);
            }
        }
    }
    if (!notes.bodyColors.empty()) {
        state.records[std::string(document::kBrowserRecord)] = document::BrowserRecord(notes);
    }
    if (used.empty()) {
        return;
    }
    state.properties[kMaterialDataKey] = materials::WriteCsv(used);
    if (used.size() == 1 && ofBodies.size() == bodies.size()) {
        state.properties[kMaterialKey] = used.front().name; // All of the document is made of it.
    } else {
        document::SetBodyMaterials(state.records, ofBodies);
    }
}

void DesktopWorkspace::OnImport() {
    if (byTouch_) {
        OnImportHere(); // A tablet has no tabs.
        return;
    }
    const QString file = files::OpenFileName(this, tr("Import"), QString(), OpenFilter(false));
    if (!file.isEmpty() && OpenInTab(file)) {
        LeaveDrawing(); // Shows the model, not its empty sheet
    }
}

void DesktopWorkspace::OnImportHere() {
    const QString file = files::OpenFileName(this, tr("Import into This Document"), QString(), OpenFilter(false));
    if (file.isEmpty()) {
        return;
    }
    const QString name = NameWithEnding(file);
    const PickedFile picked(file);
    const auto parts = picked.Error().isEmpty() ? ImportFile(picked.ReadablePath(), &session_)
                                                : kernel::Result<ImportedParts>::Failure(picked.Error().toStdString());
    if (parts && parts.value.features.empty()) {
        return;
    }
    int leftOut = 0;
    const auto add = [&]() {
        const auto& looks = parts.value.looks;
        if (!parts.value.annotated && std::none_of(looks.begin(), looks.end(), [](const auto& look) { return look.color || look.material; })) {
            return session_.AddFeatures(parts.value.features);
        }
        const auto changed = session_.Copy(); // The parts, their looks and what is written on them are one undo step.
        const auto made = changed->AddFeatures(parts.value.features);
        if (!made.ok) {
            return made;
        }
        leftOut = AddFileAnnotations(parts.value, made.affectedBodyIds, *changed);
        const auto looked = AddFileLooks(parts.value, made.affectedBodyIds, *changed);
        return looked.ok ? session_.Adopt("Import", *changed) : looked;
    };
    const auto added = parts ? add() : document::CommandResult::Failure("Import", parts.error);
    if (!added.ok) {
        const QString reason = tr("%1 was not imported. %2").arg(name, QString::fromStdString(added.error));
        Refuse(reason);
        QMessageBox::critical(this, tr("Import"), reason);
        return;
    }
    ShowHome(false);
    ClearError();
    emit DocumentMutated();
    if (parts.value.device) {
        Refuse(tr("Imported the shape of %1. Open the board as its own document to keep its connectors and components.")
                   .arg(name));
        return;
    }
    if (!parts.value.note.isEmpty()) {
        Refuse(parts.value.note);
        return;
    }
    if (leftOut > 0) {
        Refuse(LeftOutAnnotations(leftOut));
        return;
    }
    emit StatusMessage(tr("Imported %n part(s) from %1.", nullptr, static_cast<int>(document::BodiesMadeBy(parts.value.features).size())).arg(name) +
                       parts.value.repairs);
}

} // namespace spark3d::ui::desktop
