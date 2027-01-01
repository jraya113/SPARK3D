#include "model_files.hpp"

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

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

/// A sentence that goes after another one, or nothing.
QString DescribeGaps(const kernel::ClosedGaps& gaps, document::LengthUnit unit) {
    return gaps.count == 0 ? QString()
                           : QLatin1Char(' ') + Tr("Gaps closed: %1. The largest was %2 wide.")
                                                    .arg(gaps.count)
                                                    .arg(viewport::LengthText(gaps.largest, unit, 1));
}

/// The inputs that make a mesh simpler. Both are null when the mesh is too small for that.
struct SimplifyInputs {
    QCheckBox* on = nullptr;
    QSpinBox* triangles = nullptr;

    /// The number of triangles to simplify to, or 0 to keep them all.
    [[nodiscard]] std::size_t Target() const {
        return on && on->isChecked() ? static_cast<std::size_t>(triangles->value()) : 0;
    }
};

/// Commands on a solid stay quick up to about this many faces.
constexpr int kUsualTriangles = 5000;

SimplifyInputs AddSimplify(ParameterDialog& dlg, std::size_t triangles, bool on) {
    constexpr int kFewest = 100;
    if (triangles <= static_cast<std::size_t>(kFewest)) {
        return {};
    }
    const int all = static_cast<int>(std::min<std::size_t>(triangles, std::numeric_limits<int>::max()));
    SimplifyInputs out;
    out.on = dlg.AddCheck(QStringLiteral("simplify"), Tr("Simplify"), on);
    out.triangles = dlg.AddCount(QStringLiteral("triangles"), Tr("Triangles to keep:"), std::min(kUsualTriangles, all),
                                 kFewest, all);
    out.triangles->setGroupSeparatorShown(true);
    out.triangles->setSingleStep(500);
    out.triangles->setEnabled(on);
    QObject::connect(out.on, &QCheckBox::toggled, out.triangles, &QWidget::setEnabled);
    return out;
}

/// Says that a solid with this many faces is not possible. Empty when it is.
QString DescribeTooManyFaces(std::size_t faces) {
    return faces <= kernel::kMaxFacesOfMeshSolid
               ? QString()
               : Tr("A solid would have about %1 faces, and the limit is %2.")
                     .arg(QLocale().toString(static_cast<qulonglong>(faces)),
                          QLocale().toString(static_cast<qulonglong>(kernel::kMaxFacesOfMeshSolid)));
}

QString DescribeSimplified(std::size_t before, std::size_t after) {
    return Tr(" Simplified from %1 to %2 triangles.")
        .arg(QLocale().toString(static_cast<qulonglong>(before)), QLocale().toString(static_cast<qulonglong>(after)));
}

/// Runs what turns meshes into solids. With many triangles that can take a minute, so a window shows that it
/// goes on. Returns false when the user canceled.
bool BuildSolids(QWidget* parent, const QString& title, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& build) {
    constexpr std::size_t kQuick = 10000;
    if (triangles > kQuick) {
        return RunInBackground(parent, title, Tr("Turning the mesh into a solid…"), QStringLiteral("meshToSolidProgress"), build);
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    build(std::atomic<bool>(false));
    QGuiApplication::restoreOverrideCursor();
    return true;
}

#ifdef SPARK3D_HAS_PRESENTATION
QString Text(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString Patterns(const io::FileFormat& format) {
    QStringList patterns;
    for (const auto ending : format.endings) {
        patterns << QStringLiteral("*.") + Text(ending);
    }
    return patterns.join(QLatin1Char(' '));
}

/// Shows the wait cursor for as long as it lives.
class WaitCursor {
public:
    WaitCursor() { QGuiApplication::setOverrideCursor(Qt::WaitCursor); }
    ~WaitCursor() { QGuiApplication::restoreOverrideCursor(); }
    WaitCursor(const WaitCursor&) = delete;
    WaitCursor& operator=(const WaitCursor&) = delete;
};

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
            single << Tr("SPARK3D Presentations (%1)").arg(PresentationPatterns());
            all << DrawingPatterns();
            single << Tr("SPARK3D Drawings (%1)").arg(DrawingPatterns());
        }
        all << QStringLiteral("*.ork");
        single << Tr("OpenRocket Designs (*.ork)");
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
                           : tr("SPARK3D does not know these materials of the file, which has no density for them: %1.")
                                 .arg(QStringList(unknown.begin(), unknown.end()).join(QStringLiteral(", ")));
}

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportNativePart(const QString& file, const document::ICommandSession* into) {
    using Out = kernel::Result<ImportedParts>;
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
    if (!model.annotations.empty()) {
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

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportFile(const QString& file, const document::ICommandSession* into) {
    using Out = kernel::Result<ImportedParts>;
#ifdef SPARK3D_HAS_PRESENTATION
    if (NativeEndings().contains(QFileInfo(file).suffix(), Qt::CaseInsensitive)) {
        return ImportNativePart(file, into);
    }
    if (QFileInfo(file).suffix().compare(QStringLiteral("kicad_pcb"), Qt::CaseInsensitive) == 0) {
        return ImportKicadBoard(file);
    }
    const auto path = ToPath(file);
    const auto* format = io::FormatOf(path);
    if (!format) {
        return Out::Failure("SPARK3D cannot open this kind of file");
    }
    const std::string fileName = QFileInfo(file).completeBaseName().toStdString();
    ImportedParts out;
    if (!format->isMesh) {
        const WaitCursor wait;
        const auto read = io::ReadExactFile(path);
        if (!read) {
            return Out::Failure(read.error);
        }
        for (const auto& part : read.value.roots) {
            if (auto error = AddBody(part.name, part.shape, out.features); !error.empty()) {
                return Out::Failure(std::move(error));
            }
        }
        out.note = TakeLooks(read.value, out);
        if (!read.value.annotations.empty()) {
            out.annotated = std::make_shared<const io::AssemblyDocument>(read.value);
        }
        return out.features.empty() ? Out::Failure("The file has no parts") : Out::Success(std::move(out));
    }

    auto read = [&path]() {
        const WaitCursor wait;
        return io::ReadMeshFile(path);
    }();
    if (!read) {
        return Out::Failure(read.error);
    }
    const auto summary = Summarize(read.value);
    const std::size_t faces = [&read, &summary]() {
        const WaitCursor wait;
        if (summary.triangles <= kernel::kMaxFacesOfMeshSolid) {
            return summary.triangles;
        }
        std::size_t sum = 0;
        for (const auto& part : read.value) {
            sum += kernel::EstimateFaces(part.mesh);
        }
        return sum;
    }();
    const bool tooManyFaces = faces > kernel::kMaxFacesOfMeshSolid;

    ParameterDialog dlg(tr("Import Mesh"), this);
    const auto* result = dlg.AddChoice(QStringLiteral("result"), tr("Import as:"), {tr("Solid"), tr("Mesh")});
    const QComboBox* unit = nullptr;
    if (!format->knowsUnits) {
        QStringList names;
        for (const auto& u : kUnits) {
            names << Tr(u.name);
        }
        unit = dlg.AddChoice(QStringLiteral("unit"), tr("Units in the file:"), names);
    }
    const auto scale = [&unit]() {
        return unit ? kUnits[static_cast<std::size_t>(std::max(0, unit->currentIndex()))].length : 1.0;
    };
    const SimplifyInputs simplify = AddSimplify(dlg, summary.triangles, tooManyFaces);
    if (simplify.on && tooManyFaces) {
        // Only a solid needs fewer triangles.
        connect(result, &QComboBox::currentIndexChanged, simplify.on,
                [on = simplify.on](int index) { on->setChecked(index == 0); });
    }
    auto* note = dlg.AddNote(QStringLiteral("meshSize"));
    const auto describe = [&]() {
        const std::array size{summary.size.x * scale(), summary.size.y * scale(), summary.size.z * scale()};
        QString text = tr("%1 triangles\n%2")
                           .arg(QLocale().toString(static_cast<qulonglong>(summary.triangles)), viewport::SizeText(size, Unit(), 1));
        if (tooManyFaces && result->currentIndex() == 0) {
            text += QLatin1Char('\n') + DescribeTooManyFaces(faces);
        }
        note->setText(text);
    };
    describe();
    connect(&dlg, &ParameterDialog::ValueChanged, note, describe);
    if (!dlg.Run()) {
        return Out::Success({});
    }

    const bool wantsSolid = result->currentIndex() == 0;
    const double factor = scale();
    const std::size_t target = simplify.Target();
    std::size_t trianglesAfter = 0;
    std::size_t facesLeft = kernel::kMaxFacesOfMeshSolid;
    int kept = 0;
    kernel::ClosedGaps gaps;
    std::string reason;
    std::vector<kernel::Result<kernel::Shape>> shapes;
    const auto build = [&](const std::atomic<bool>& stop) {
        for (auto& part : read.value) {
            if (stop) {
                return;
            }
            for (auto& p : part.mesh.points) {
                p = {p.x * factor, p.y * factor, p.z * factor};
            }
            if (target > 0) {
                // Each part keeps its share, and enough for a simple shape.
                constexpr double kFewestOfPart = 12.0;
                const double share = static_cast<double>(part.mesh.corners.size()) / static_cast<double>(summary.triangles);
                part.mesh = kernel::SimplifyMesh(
                    part.mesh, static_cast<std::size_t>(std::max(kFewestOfPart, share * static_cast<double>(target))));
                trianglesAfter += part.mesh.corners.size();
            }
            kernel::Result<kernel::Shape> shape;
            if (wantsSolid) {
                kernel::ClosedGaps closed;
                shape = kernel::SolidFromMesh(part.mesh, facesLeft, &closed);
                if (shape) {
                    gaps.count += closed.count;
                    gaps.largest = std::max(gaps.largest, closed.largest);
                    facesLeft -= std::min(facesLeft, kernel::KernelAdapter::EnumerateFaces(shape.value).size());
                } else {
                    ++kept;
                    reason = reason.empty() ? shape.error : reason;
                }
            }
            shapes.push_back(shape ? std::move(shape) : kernel::MakeMeshShape(part.mesh));
        }
    };
    if (!BuildSolids(this, tr("Import Mesh"), wantsSolid ? summary.triangles : 0, build)) {
        return Out::Success({});
    }
    const WaitCursor wait;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto& part = read.value[i];
        const auto& shape = shapes[i];
        auto error = shape ? AddBody(part.name.empty() ? fileName : part.name, shape.value, out.features) : shape.error;
        if (!error.empty()) {
            return Out::Failure(std::move(error));
        }
    }
    out.repairs = (target > 0 ? DescribeSimplified(summary.triangles, trianglesAfter) : QString()) + DescribeGaps(gaps, Unit());
    if (kept > 0) {
        const QString why = QString::fromStdString(reason);
        out.note = read.value.size() == 1
                       ? tr("Imported as a mesh, not as a solid. %1.").arg(why)
                       : tr("%1 of %2 parts stay a mesh. %3.").arg(kept).arg(read.value.size()).arg(why);
    }
    return Out::Success(std::move(out));
#else
    static_cast<void>(file);
    static_cast<void>(into);
    return Out::Failure("This build can only open SPARK3D documents");
#endif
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
    return tr("%n annotation(s) of the file were left out or read only in part, because SPARK3D cannot take over everything that they say.", nullptr, count);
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

void DesktopWorkspace::OnMeshToSolid() {
    const auto body = TargetBody(tr("Select a mesh"));
    if (!body) {
        return;
    }
    const auto features = session_.ListFeatures();
    const auto source = std::find_if(features.begin(), features.end(), [&body](const auto& f) {
        return f.type == document::FeatureType::ImportedBody && f.outputBodyId == *body && f.importedBrep;
    });
    const auto shape = source == features.end()
                           ? kernel::Result<kernel::Shape>::Failure("not imported")
                           : kernel::KernelAdapter::DeserializeBrep(*source->importedBrep);
    if (!shape || !kernel::IsMesh(shape.value)) {
        Refuse(tr("%1 is not a mesh.").arg(QString::fromStdString(*body)));
        return;
    }

    auto mesh = kernel::TrianglesOf(shape.value);
    const std::size_t before = mesh.corners.size();
    std::size_t target = 0;
    if (before > static_cast<std::size_t>(kUsualTriangles)) {
        const std::size_t faces = kernel::EstimateFaces(mesh);
        ParameterDialog dlg(tr("Convert to Solid"), this);
        const auto simplify = AddSimplify(dlg, before, faces > kernel::kMaxFacesOfMeshSolid);
        const QString limit = DescribeTooManyFaces(faces);
        dlg.AddNote(QStringLiteral("meshSize"))
            ->setText(tr("%1 triangles").arg(QLocale().toString(static_cast<qulonglong>(before))) +
                      (limit.isEmpty() ? QString() : QLatin1Char('\n') + limit));
        if (!dlg.Run()) {
            return;
        }
        target = simplify.Target();
    }

    kernel::ClosedGaps gaps;
    auto brep = kernel::Result<std::string>::Failure({});
    const auto build = [&](const std::atomic<bool>&) {
        if (target > 0) {
            mesh = kernel::SimplifyMesh(mesh, target);
        }
        const auto solid = kernel::SolidFromMesh(mesh, kernel::kMaxFacesOfMeshSolid, &gaps);
        brep = solid ? kernel::KernelAdapter::SerializeBrep(solid.value) : kernel::Result<std::string>::Failure(solid.error);
    };
    if (!BuildSolids(this, tr("Convert to Solid"), before, build)) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto changed = document::CommandResult::Failure("Convert to Solid", brep.error);
    if (brep) {
        auto f = *source;
        f.importedBrep = std::make_shared<const std::string>(brep.value);
        changed = session_.UpdateFeature(f);
    }
    QGuiApplication::restoreOverrideCursor();
    if (!changed.ok) {
        Refuse(QString::fromStdString(changed.error));
        return;
    }
    ClearError();
    emit DocumentMutated();
    emit StatusMessage(tr("Converted %1 to a solid with %2 faces.")
                           .arg(QString::fromStdString(*body))
                           .arg(session_.ListFaces(*body).size()) +
                       (target > 0 ? DescribeSimplified(before, mesh.corners.size()) : QString()) + DescribeGaps(gaps, Unit()));
}

void DesktopWorkspace::ExportBodies(const QString& title, const QString& ending, const std::vector<std::string>& bodies) {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const auto exported = bodies.empty() ? WeldCommands(*this).BodiesToExport() : std::optional(bodies);
    if (!exported) {
        return;
    }
    QStringList filters;
    QStringList endings;
    for (const auto& format : io::FileFormats()) {
        const QString usual = Text(format.endings.front());
        if (ending.isEmpty() || ending == usual) {
            endings << usual;
            // Only the binary form of glTF is written.
            filters << tr("%1 Files (%2)").arg(Text(format.name), format.kind == io::FileKind::Gltf
                                                                      ? QStringLiteral("*.glb")
                                                                      : Patterns(format));
        }
    }
    files::Dialog dialog(this, title, QString(), filters.join(QStringLiteral(";;")));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.SetEnding(endings.front());
    connect(&dialog, &QFileDialog::filterSelected, &dialog, [&](const QString& filter) {
        const auto index = std::max<qsizetype>(0, filters.indexOf(filter));
        dialog.SetEnding(endings[index]);
        const QStringList chosen = dialog.selectedFiles();
        if (!chosen.isEmpty() && !QFileInfo(chosen.front()).isDir()) {
            dialog.selectFile(QFileInfo(chosen.front()).completeBaseName() + QLatin1Char('.') + endings[index]);
        }
    });
    static const QRegularExpression kNotInNames(QStringLiteral("[\\\\/:*?\"<>|]")); // A body can have any name.
    const QString suggested = bodies.size() == 1 ? NameOfPart(bodies.front()).section(QLatin1Char(':'), 0, 0).replace(kNotInNames, QStringLiteral("_")) : documentName_;
    dialog.selectFile(suggested + QLatin1Char('.') + endings.front());
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().front();
    const auto written = WriteBodies(file, *exported);
    if (!written) {
        Refuse(QString::fromStdString(written.error));
        return;
    }
    if (!written.value.empty()) {
        QStringList names;
        for (const auto& name : written.value) {
            names << QString::fromStdString(name);
        }
        Refuse(tr("Exported %1 without these meshes, which this format cannot hold: %2")
                   .arg(NameWithEnding(file), names.join(QStringLiteral(", "))));
        return;
    }
    ClearError();
    const auto count = exported->empty() ? session_.ListBodies().size() : exported->size();
    emit StatusMessage(count == 1 ? tr("Exported 1 body to %1.").arg(ShownFile(file)) : tr("Exported %1 bodies to %2.").arg(count).arg(ShownFile(file)));
#else
    static_cast<void>(title);
    static_cast<void>(ending);
    static_cast<void>(bodies);
    Refuse(tr("This build cannot export files."));
#endif
}

kernel::Result<std::vector<std::string>> DesktopWorkspace::WriteBodies([[maybe_unused]] const QString& file,
                                                                       [[maybe_unused]] const std::vector<std::string>& bodies) {
    using Out = kernel::Result<std::vector<std::string>>;
#ifdef SPARK3D_HAS_PRESENTATION
    const WaitCursor wait;
    std::vector<std::string> leftOut;
    const auto model = AnnotatedAssemblyOf(session_, documentName_.toStdString(), bodies, [this](const std::string& body) { return MaterialOfBody(body); });
    const auto written = WriteInBackground(this, tr("Export"), file, [&](const std::filesystem::path& path) {
        auto result = io::WriteModelFile(model, path);
        leftOut = std::move(result.value);
        return result.ok ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(result.error);
    });
    return written ? Out::Success(std::move(leftOut)) : Out::Failure(written.error);
#else
    return Out::Failure("This build cannot export files");
#endif
}

void DesktopWorkspace::OnExportModel() {
    ExportBodies(tr("Export"));
}

void DesktopWorkspace::OnExportStl() {
    ExportBodies(tr("Export STL"), QStringLiteral("stl"));
}

void DesktopWorkspace::OnExportStep() {
    ExportBodies(tr("Export STEP"), QStringLiteral("step"));
}

} // namespace spark3d::ui::desktop
