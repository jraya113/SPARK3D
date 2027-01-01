// 3D printing: which places of a part need support, and how it gets into the program of the printer.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "spark3d/inspection/surface_checks.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "surface_painting.hpp"

#if defined(SPARK3D_HAS_PRESENTATION)
#include "spark3d/io/slicer_project.hpp"
#endif

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>

#include <cmath>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;

constexpr double kUsualAngle = 45.0;

#if defined(SPARK3D_HAS_PRESENTATION)
constexpr QLatin1String kFolderStart("SPARK3D-print-");
constexpr qint64 kDaysToKeep = 7; // The project can stay open in the other program for a while.

/// Where Flatpak puts the starters of its programs, for everyone and for one person
QStringList FlatpakFolders() {
    return {QStringLiteral("/var/lib/flatpak/exports/bin/"),
            QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/flatpak/exports/bin/")};
}

/// Where the project for this program goes. One from Flatpak cannot see the folder for temporary files.
QString ProjectFolder(const QString& program) {
    const auto flatpaks = FlatpakFolders();
    const bool isFlatpak = std::any_of(flatpaks.begin(), flatpaks.end(), [&](const auto& folder) { return program.startsWith(folder); });
    const QString place = isFlatpak ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : QDir::tempPath();
    QDir().mkpath(place);
    return place;
}

/// Removes what earlier parts left in this folder.
void RemoveOldFolders(const QString& place) {
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-kDaysToKeep);
    const auto folders = QDir(place).entryInfoList({kFolderStart + QLatin1Char('*')}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& folder : folders) {
        if (folder.lastModified() < oldest) {
            QDir(folder.absoluteFilePath()).removeRecursively();
        }
    }
}
#endif

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// The directions in which a part can stand: the axes, and its own flat sides with the best one first.
class Standing {
public:
    Standing(ParameterDialog& panel, const document::LengthUnit& unit) : unit_(unit) {
        choice_ = panel.AddChoice(QStringLiteral("up"), DesktopWorkspace::tr("Up in the printer:"), {});
        for (const auto& [text, up] : {std::pair{"Z", Vec3{0, 0, 1}}, std::pair{"\u2212Z", Vec3{0, 0, -1}}, std::pair{"X", Vec3{1, 0, 0}},
                                       std::pair{"\u2212X", Vec3{-1, 0, 0}}, std::pair{"Y", Vec3{0, 1, 0}}, std::pair{"\u2212Y", Vec3{0, -1, 0}}}) {
            choice_->addItem(QString::fromUtf8(text));
            ups_.push_back(up);
        }
    }

    [[nodiscard]] Vec3 Up() const { return ups_.at(static_cast<std::size_t>(std::max(0, choice_->currentIndex()))); }

    /// Offers the sides of another body, or for another angle.
    void Offer(const inspection::Surface& surface, double angle) {
        const auto places = inspection::RankPrintPlaces(surface, angle);
        const QSignalBlocker quiet(choice_);
        const int chosen = choice_->currentIndex();
        while (choice_->count() > kAxes) {
            choice_->removeItem(choice_->count() - 1);
        }
        ups_.resize(kAxes);
        for (std::size_t i = 0; i < places.size(); ++i) {
            choice_->addItem(DesktopWorkspace::tr("Flat side %1, support %2").arg(i + 1).arg(viewport::VolumeText(places[i].support, unit_, 1)));
            ups_.push_back(places[i].up);
        }
        choice_->setCurrentIndex(chosen < choice_->count() ? chosen : 0);
    }

private:
    static constexpr int kAxes = 6;
    QComboBox* choice_ = nullptr;
    document::LengthUnit unit_;
    std::vector<Vec3> ups_;
};

#if defined(SPARK3D_HAS_PRESENTATION)

struct PrintProgram {
    QString name;
    QString path; // Empty for whatever the system opens 3MF files with
    io::Slicer kind = io::Slicer::PrusaSlicer;
};

io::Slicer KindOf(const QString& path) {
    const QString name = QFileInfo(path).fileName().toLower();
    return name.contains(QLatin1String("cura"))                                               ? io::Slicer::Cura
           : name.contains(QLatin1String("orca")) || name.contains(QLatin1String("bambu"))    ? io::Slicer::OrcaSlicer
                                                                                              : io::Slicer::PrusaSlicer;
}

/// The programs for 3D printers on this computer, where their installers put them.
std::vector<PrintProgram> FindPrintPrograms() {
    std::vector<PrintProgram> found;
    const auto add = [&found](const QString& name, const QString& path) {
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            found.push_back({name, path, KindOf(path)});
        }
    };
#ifdef Q_OS_WIN
    for (const char* variable : {"ProgramW6432", "LOCALAPPDATA"}) {
        QString root = qEnvironmentVariable(variable);
        if (root.isEmpty()) {
            continue;
        }
        if (QLatin1String(variable) == QLatin1String("LOCALAPPDATA")) {
            root += QStringLiteral("/Programs");
        }
        add(QStringLiteral("PrusaSlicer"), root + QStringLiteral("/Prusa3D/PrusaSlicer/prusa-slicer.exe"));
        add(QStringLiteral("OrcaSlicer"), root + QStringLiteral("/OrcaSlicer/orca-slicer.exe"));
        add(QStringLiteral("Bambu Studio"), root + QStringLiteral("/Bambu Studio/bambu-studio.exe"));
        const auto curas = QDir(root).entryList({QStringLiteral("*Cura*")}, QDir::Dirs, QDir::Name | QDir::Reversed);
        if (!curas.isEmpty()) {
            add(QStringLiteral("Cura"), root + QLatin1Char('/') + curas.front() + QStringLiteral("/UltiMaker-Cura.exe"));
        }
    }
#else
    for (const auto& [name, programs] : {std::pair{"PrusaSlicer", QStringList{QStringLiteral("prusa-slicer"), QStringLiteral("PrusaSlicer")}},
                                         std::pair{"OrcaSlicer", QStringList{QStringLiteral("orca-slicer"), QStringLiteral("OrcaSlicer")}},
                                         std::pair{"Bambu Studio", QStringList{QStringLiteral("bambu-studio"), QStringLiteral("BambuStudio")}},
                                         std::pair{"Cura", QStringList{QStringLiteral("cura"), QStringLiteral("UltiMaker-Cura")}}}) {
        for (const auto& program : programs) {
            if (const QString path = QStandardPaths::findExecutable(program); !path.isEmpty()) {
                add(QString::fromLatin1(name), path);
                break;
            }
        }
    }
    for (const auto& [name, id] : {std::pair{"PrusaSlicer", "com.prusa3d.PrusaSlicer"}, std::pair{"OrcaSlicer", "com.orcaslicer.OrcaSlicer"},
                                   std::pair{"OrcaSlicer", "io.github.softfever.OrcaSlicer"}, std::pair{"Bambu Studio", "com.bambulab.BambuStudio"},
                                   std::pair{"Cura", "com.ultimaker.cura"}}) {
        for (const auto& folder : FlatpakFolders()) {
            add(QString::fromLatin1(name), folder + QLatin1String(id));
        }
    }
#endif
    return found;
}

#endif

} // namespace

void DesktopWorkspace::OnCheckOverhang() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Overhang Analysis"), this);
    auto* body = AddCheckedBody(panel);
    Standing standing(panel, Unit());
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Steepest without support:"), kUsualAngle, 0.0, 89.0);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    CheckedBody checked;
    std::string offered;
    double offeredAngle = -1.0;
    const auto show = [&]() {
        using inspection::Printing;
        checked.Follow(session_, *body);
        if (checked.surface && (offered != checked.id || offeredAngle != angle->value())) {
            offered = checked.id;
            offeredAngle = angle->value();
            standing.Offer(checked.surface.value, offeredAngle);
        }
        const auto check = checked.surface ? inspection::CheckOverhang(checked.surface.value, standing.Up(), angle->value())
                                           : kernel::Result<inspection::OverhangCheck>::Failure(checked.surface.error);
        panel.SetMessage(check || checked.id.empty() ? QString() : QString::fromStdString(check.error));
        note->setVisible(check.ok);
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
        }
        if (!check) {
            return;
        }
        static constexpr std::array kColors{kGood, kCavity, kWarning, kBad}; // By Printing
        if (viewport_) {
            viewport_->SetPainting(Paint(check.value.surface, [&](std::size_t i) { return kColors[static_cast<std::size_t>(check.value.printing[i])]; }));
        }
        double all = 0.0;
        for (const double area : check.value.areas) {
            all += area;
        }
        const auto share = [&](Printing p) { return Percent(all > 0.0 ? check.value.Area(p) / all : 0.0); };
        note->setText(QStringList{Legend(kBad, tr("Needs support: %1").arg(share(Printing::Overhang))),
                                  Legend(kWarning, tr("Just within the limit: %1").arg(share(Printing::Steep))),
                                  Legend(kCavity, tr("On the print bed: %1").arg(share(Printing::Bed))),
                                  Legend(kGood, tr("Prints well: %1").arg(share(Printing::Good))),
                                  tr("Space for support: %1").arg(viewport::VolumeText(check.value.support, Unit(), 1)).toHtmlEscaped(),
                                  tr("Height: %1").arg(viewport::LengthText(check.value.height, Unit(), 1)).toHtmlEscaped()}
                          .join(QStringLiteral("<br>")));
    };
    panel.OnlyClose();
    RunCheck(panel, show);
}

#if defined(SPARK3D_HAS_PRESENTATION) && QT_CONFIG(process)

/// Sends a part to the program of a 3D printer
class PrinterSending {
public:
    PrinterSending(DesktopWorkspace& workspace, const QString& key) : workspace_(workspace), key_(key) {}

    void Run();

private:
    bool Ask();
    void TurnUpward();
    void WriteFile();

    DesktopWorkspace& workspace_;
    const QString& key_;
    QSettings settings_ = Settings();
    std::vector<PrintProgram> programs_;
    QString last_;
    std::optional<ParameterDialog> panel_;
    std::optional<Standing> standing_;
    QSpinBox* infill_ = nullptr;
    CheckedBody checked_;
    kernel::Result<kernel::Shape> shape_;
    PrintProgram chosen_;
    io::SlicerProject project_;
};

void PrinterSending::Run() {
    programs_ = FindPrintPrograms();
    last_ = settings_.value(key_).toString(); // Chosen by the user in this window before
    if (!last_.isEmpty() && QFileInfo(last_).isFile() &&
        std::none_of(programs_.begin(), programs_.end(), [this](const auto& p) { return p.path == last_; })) {
        programs_.push_back({QFileInfo(last_).completeBaseName(), last_, KindOf(last_)});
    }
    programs_.push_back({DesktopWorkspace::tr("Default 3MF program"), {}, io::Slicer::PrusaSlicer});

    if (!Ask()) {
        return;
    }

    project_.name = workspace_.NameOfPart(checked_.id).toStdString();
    project_.body = io::SurfaceForPrinting(shape_.value);
    project_.infill = infill_->value() / 100.0;
    TurnUpward();

    WriteFile();
}

bool PrinterSending::Ask() {
    panel_.emplace(DesktopWorkspace::tr("Send to 3D Printing"), &workspace_);
    auto* body = workspace_.AddCheckedBody((*panel_));
    standing_.emplace((*panel_), workspace_.Unit());
    infill_ = panel_->AddCount(QStringLiteral("infill"), DesktopWorkspace::tr("Infill in percent:"), 20, 0, 100);
    QStringList names;
    int start = 0;
    for (std::size_t i = 0; i < programs_.size(); ++i) {
        names << programs_[i].name;
        if (!last_.isEmpty() && programs_[i].path == last_) {
            start = static_cast<int>(i);
        }
    }
    names << DesktopWorkspace::tr("Another program\u2026");
    auto* program = panel_->AddChoice(QStringLiteral("program"), DesktopWorkspace::tr("Open in:"), names);
    program->setCurrentIndex(start);
    std::string offered;
    const auto offer = [&]() {
        checked_.Follow(workspace_.session_, *body);
        if (checked_.surface && offered != checked_.id) {
            offered = checked_.id;
            standing_->Offer(checked_.surface.value, kUsualAngle);
        }
    };
    QObject::connect(&(*panel_), &ParameterDialog::ValueChanged, &(*panel_), offer);
    QObject::connect(&(*panel_), &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_->ActiveField()); });
    offer();
    const bool accepted = panel_->Run();
    workspace_.ResetPicking();
    if (!accepted) {
        return false;
    }
    shape_ = workspace_.session_.GetBodyShape(checked_.id);
    if (!shape_) {
        workspace_.Refuse(QString::fromStdString(shape_.error));
        return false;
    }
    if (const auto index = static_cast<std::size_t>(program->currentIndex()); index < programs_.size()) {
        chosen_ = programs_[index];
    } else {
        const QString path = files::OpenFileName(&workspace_, DesktopWorkspace::tr("Program for the 3D Printer"), {},
                                                 DesktopWorkspace::tr("All Files (*)"));
        if (path.isEmpty()) {
            return false;
        }
        chosen_ = {QFileInfo(path).completeBaseName(), path, KindOf(path)};
    }
    return true;
}

void PrinterSending::TurnUpward() {
    // As the part stands on the bed, with the X axis of the model along that of the bed where that is possible
    const Vec3 up = standing_->Up();
    const Vec3 beside = std::abs(up.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const double along = Dot(beside, up);
    Vec3 first{beside.x - along * up.x, beside.y - along * up.y, beside.z - along * up.z};
    const double length = std::sqrt(Dot(first, first));
    first = {first.x / length, first.y / length, first.z / length};
    const Vec3 second{up.y * first.z - up.z * first.y, up.z * first.x - up.x * first.z, up.x * first.y - up.y * first.x};
    for (auto& p : project_.body.points) {
        p = {Dot(p, first), Dot(p, second), Dot(p, up)};
    }
}

void PrinterSending::WriteFile() {
    // The other program reads the file after this command has ended, so it stays there for some days.
    const QString place = ProjectFolder(chosen_.path);
    RemoveOldFolders(place);
    QTemporaryDir folder(place + QLatin1Char('/') + kFolderStart + QStringLiteral("XXXXXX"));
    folder.setAutoRemove(false);
    static const QRegularExpression kUnsafe(QStringLiteral("[^\\w .-]"), QRegularExpression::UseUnicodePropertiesOption);
    QString name = QString::fromStdString(project_.name).replace(kUnsafe, QStringLiteral("_")).trimmed();
    if (name.isEmpty() || name.startsWith(QLatin1Char('.')) || name.startsWith(QLatin1Char('-'))) {
        name = QStringLiteral("part");
    }
    const QString file = folder.filePath(name + QStringLiteral(".3mf"));
    const auto written = folder.isValid() ? io::WriteSlicerProject(project_, chosen_.kind, ToPath(file))
                                          : kernel::Result<bool>::Failure("The folder for temporary files cannot be written to");
    if (!written) {
        workspace_.Refuse(DesktopWorkspace::tr("%1.").arg(QString::fromStdString(written.error)));
        return;
    }
    const bool started = chosen_.path.isEmpty() ? QDesktopServices::openUrl(QUrl::fromLocalFile(file))
                                                : QProcess::startDetached(chosen_.path, {file});
    if (!started) {
        QDir(folder.path()).removeRecursively();
        workspace_.Refuse(
            chosen_.path.isEmpty()
                ? DesktopWorkspace::tr("No program on this computer opens 3MF files. Choose one with Another program.")
                : DesktopWorkspace::tr("%1 did not start.").arg(chosen_.name));
        return;
    }
    settings_.setValue(key_, chosen_.path);
    emit workspace_.StatusMessage(
        chosen_.path.isEmpty()
            ? DesktopWorkspace::tr("Sent the part to the program for 3MF files.")
            : DesktopWorkspace::tr("Sent the part to %1. Choose your printer and material there.").arg(chosen_.name));
}

#endif

void DesktopWorkspace::OnSendToPrinter() {
#if defined(SPARK3D_HAS_PRESENTATION) && QT_CONFIG(process)
    if (!RequireBodies()) {
        return;
    }
    const QString key = QStringLiteral("print/program");
    PrinterSending(*this, key).Run();
#else
    Refuse(tr("This build cannot send parts to a 3D printing program."));
#endif
}

} // namespace spark3d::ui::desktop
