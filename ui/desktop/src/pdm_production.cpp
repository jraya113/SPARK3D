// Production Files and Vault Settings of the Spark Vault tab.
#include "pdm_production.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "pdm_release_files.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <limits>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr const char* kUsualPattern = "P-#####";

QString Q(const std::string& text) { return QString::fromStdString(text); }

#ifndef Q_OS_ANDROID // Nothing is opened there.
/// Others put these files into the vault, so only kinds that no computer runs are opened.
bool IsHarmless(const QString& name) {
    static const QStringList kEndings{QStringLiteral("pdf"), QStringLiteral("dxf"), QStringLiteral("step")};
    return kEndings.contains(QFileInfo(name).suffix().toLower());
}
#endif

} // namespace

// ---------------------------------------------------------------------------------------------
// The files of a release

PdmProductionDialog::PdmProductionDialog(PdmSession& session, PdmReleaseFiles& maker, FileInfo file, bool mayMake, QWidget* parent)
    : PdmListDialog("pdmProductionDialog", tr("Production Files of %1").arg(Q(file.name)), session, parent), maker_(maker), file_(std::move(file)),
      mayMake_(mayMake) {
    table_ = AddTable("pdmProductionFiles", {tr("File"), tr("Revision"), tr("Version"), tr("Size"), tr("Made"), tr("By")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->setMinimumHeight(200);
    form_->addRow(table_);
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("pdmProductionAbout"));
    about_->setTextFormat(Qt::PlainText);
    about_->setWordWrap(true);
    form_->addRow(about_);
    auto* row = new QHBoxLayout;
    AddFileButtons(*row);
    row->addStretch();
    form_->addRow(row);
    AddState("pdmProductionState");
    Finish();
    resize(720, sizeHint().height());
    connect(&maker_, &PdmReleaseFiles::Made, this, [this](Id made) {
        if (made == file_.id) {
            Read(said_); // Reading the list again would wipe the message.
        }
    });
    connect(&maker_, &PdmReleaseFiles::Message, this, [this](const QString& text) {
        said_ = text;
        Say(text, false);
    });
    Read({});
}

void PdmProductionDialog::AddFileButtons(QHBoxLayout& row) {
    const auto one = [this]() { return ChosenLines().size() == 1; };
#ifndef Q_OS_ANDROID // Its apps do not see each other's files, and its folders are no places to write to.
    AddButton(row, "pdmProductionOpen", tr("Open"), [this, one]() { return one() && IsHarmless(Q(ChosenLines().front().file.name)); }, [this]() { Open(); });
#endif
    AddButton(row, "pdmProductionSave", tr("Save As..."), one, [this]() { SaveAs(); });
#ifndef Q_OS_ANDROID
    AddButton(row, "pdmProductionSaveAll", tr("Save All..."), [this]() { return !lines_.empty(); }, [this]() { SaveAll(); });
#endif
    AddButton(row, "pdmProductionMake", tr("Make Again"), [this]() { return mayMake_ && newest_.version > 0 && maker_.IsIdle(); }, [this]() { MakeAgain(); });
}

void PdmProductionDialog::Read(const QString& done) {
    Load<FileDetails>([id = file_.id](PdmSession::Access& access) { return access.client->Details(id); },
                      [this](const FileDetails& details) { Show(details); }, done);
}

void PdmProductionDialog::Show(const FileDetails& details) {
    table_->setRowCount(0);
    lines_.clear();
    newest_ = {};
    for (const auto& version : details.versions) {
        if (version.released && version.number > newest_.version) {
            newest_ = {details.file.id, details.file.path, version.number, version.revision};
        }
    }
    QStringList problems;
    for (const auto& set : details.releases) {
        for (const auto& file : set.files) {
            if (NameProblem(file.name)) {
                continue; // Such a name could lead out of the folder that the user chooses.
            }
            AddLine(*table_,
                    {Q(file.name), Q(set.revision), QString::number(set.version), QLocale().formattedDataSize(file.size),
                     QLocale().toString(QDateTime::fromSecsSinceEpoch(set.time), QLocale::ShortFormat), Q(set.author)},
                    static_cast<Id>(lines_.size()));
            lines_.push_back({file, set.version});
        }
        if (!set.problem.empty()) {
            problems << tr("Revision %1: %2").arg(Q(set.revision), Q(set.problem));
        }
    }
    FitColumns(*table_);
    if (newest_.version == 0) {
        problems << tr("This file was not released yet. Releasing it makes PDF, DXF and STEP files of it.");
    } else if (details.releases.empty()) {
        problems << tr("Nobody has made files of this release yet.");
    }
    about_->setText(problems.join(QLatin1Char('\n')));
    about_->setVisible(!problems.isEmpty());
}

std::vector<PdmProductionDialog::Line> PdmProductionDialog::ChosenLines() const {
    std::vector<Line> chosen;
    for (const Id id : Chosen(*table_)) {
        if (static_cast<std::size_t>(id) < lines_.size()) {
            chosen.push_back(lines_[static_cast<std::size_t>(id)]);
        }
    }
    return chosen;
}

void PdmProductionDialog::Save(const std::vector<std::pair<std::string, QString>>& files, const QString& done, std::function<void()> then) {
    Load<bool>(
        [files](PdmSession::Access& access) {
            const QTemporaryDir folder;
            if (!folder.isValid()) {
                throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
            }
            for (const auto& [content, place] : files) {
                const QString arrived = folder.filePath(Q(content));
                access.client->Download(content, ToPath(arrived));
                // Android's window for files returns an address, which only QFile can write to.
                QFile from(arrived);
                QFile to(place);
                if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly | QIODevice::Truncate) || to.write(from.readAll()) != from.size() ||
                    !to.flush()) {
                    throw VaultError("The file " + place.toStdString() + " could not be written. " + to.errorString().toStdString());
                }
            }
            return true;
        },
        [then = std::move(then)](bool) {
            if (then) {
                then();
            }
        },
        done);
}

void PdmProductionDialog::Open() {
    if (!opened_) {
        // It stays until the program ends, because the other program may still read from it when this window closes.
        static const auto kFolder = std::make_shared<QTemporaryDir>();
        opened_ = kFolder;
    }
    const auto line = ChosenLines().front();
    const QString place = opened_->filePath(QString::fromStdString(line.file.content).left(12) + QLatin1Char('/') + Q(line.file.name));
    if (!opened_->isValid() || !QDir().mkpath(QFileInfo(place).absolutePath())) {
        Say(tr("There is no place for temporary files."), true);
        return;
    }
    const auto open = [place]() { QDesktopServices::openUrl(QUrl::fromLocalFile(place)); };
    if (QFileInfo::exists(place)) {
        open();
    } else {
        Save({{line.file.content, place}}, tr("Opened %1.").arg(Q(line.file.name)), open);
    }
}

void PdmProductionDialog::SaveAs() {
    const auto line = ChosenLines().front();
    const QString place = files::SaveFileName(this, tr("Save As"), Q(line.file.name));
    if (!place.isEmpty()) {
        Save({{line.file.content, place}}, tr("Saved %1.").arg(Q(line.file.name)));
    }
}

void PdmProductionDialog::SaveAll() {
    const auto chosen = ChosenLines();
    std::vector<Line> wanted = chosen.empty() ? lines_ : chosen;
    if (chosen.empty()) { // Those of the newest release
        const int newest = std::ranges::max(lines_, {}, &Line::version).version;
        std::erase_if(wanted, [newest](const Line& line) { return line.version != newest; });
    }
    const QString folder = files::ExistingDirectory(this, tr("Save All"));
    if (folder.isEmpty()) {
        return;
    }
    std::vector<std::pair<std::string, QString>> files;
    QStringList there;
    for (const auto& line : wanted) {
        const QString place = QDir(folder).filePath(Q(line.file.name));
        files.emplace_back(line.file.content, place);
        if (QFileInfo::exists(place)) {
            there << Q(line.file.name);
        }
    }
    if (!there.isEmpty() &&
        QMessageBox::question(this, tr("Save All"), tr("Replace these files? %1").arg(there.join(QStringLiteral(", ")))) != QMessageBox::Yes) {
        return;
    }
    Save(files, files.size() == 1 ? tr("Saved 1 file.") : tr("Saved %1 files.").arg(files.size()));
}

void PdmProductionDialog::MakeAgain() {
    Say(tr("Making the files..."), false);
    maker_.MakeAgain(newest_);
}

// ---------------------------------------------------------------------------------------------
// Settings

PdmVaultSettingsDialog::PdmVaultSettingsDialog(const VaultSettings& settings, PdmVaultChoices choices, QWidget* parent)
    : PdmDialog("pdmVaultSettingsDialog", tr("Vault Settings"), tr("Save"), parent), settings_(settings) {
    gives_ = new QCheckBox(tr("Give each new part and assembly a part number"), this);
    gives_->setObjectName(QStringLiteral("pdmGivesNumbers"));
    gives_->setChecked(!settings.numbers.pattern.empty());
    form_->addRow(gives_);
    pattern_ = new QLineEdit(settings.numbers.pattern.empty() ? QString::fromLatin1(kUsualPattern) : Q(settings.numbers.pattern), this);
    pattern_->setObjectName(QStringLiteral("pdmNumberPattern"));
    pattern_->setMaxLength(40);
    form_->addRow(tr("Pattern, # for a digit"), pattern_);
    next_ = new QSpinBox(this);
    next_->setObjectName(QStringLiteral("pdmNextNumber"));
    next_->setRange(1, std::numeric_limits<int>::max());
    next_->setValue(static_cast<int>(std::min<std::int64_t>(settings.numbers.next, next_->maximum())));
    form_->addRow(tr("Next number"), next_);
    example_ = new QLabel(this);
    example_->setObjectName(QStringLiteral("pdmNumberExample"));
    example_->setTextFormat(Qt::PlainText);
    form_->addRow(QString(), example_);
    const auto kind = [this](const char* name, const QString& text, bool on) {
        auto* box = new QCheckBox(text, this);
        box->setObjectName(QString::fromLatin1(name));
        box->setChecked(on);
        form_->addRow(box);
        return box;
    };
    form_->addRow(new QLabel(tr("Files that each release makes:"), this));
    pdf_ = kind("pdmReleasePdf", tr("PDF files of drawings"), settings.releases.pdf);
    dxf_ = kind("pdmReleaseDxf", tr("DXF files of drawings, one for each sheet"), settings.releases.dxf);
    step_ = kind("pdmReleaseStep", tr("STEP files of parts and assemblies"), settings.releases.step);
    maker_ = new QComboBox(this);
    maker_->setObjectName(QStringLiteral("pdmMaker"));
    maker_->setEditable(true); // A vault in Google Drive has no list of users.
    maker_->addItem(tr("The one that releases"));
    maker_->addItems(choices.makers);
    if (!settings.maker.empty()) {
        maker_->setCurrentText(Q(settings.maker));
    }
    form_->addRow(tr("Whose computer makes them"), maker_);
    form_->addRow(new QLabel(tr("Before a release:"), this));
    secondPerson_ = kind("pdmSecondPerson", tr("Someone else approves, never the person who made the change"), settings.reviews.secondPerson);
    notesDone_ = kind("pdmNotesDone", tr("All comments on the files are marked as done"), settings.reviews.notesDone);
    auto* more = new QPushButton(tr("More Patterns and States..."), this);
    more->setObjectName(QStringLiteral("pdmMoreRules"));
    more->setAutoDefault(false);
    form_->addRow(more);
    browser_ = kind("pdmBrowser", tr("Users may open the vault in a web browser"), settings.browser);
    browser_->setVisible(choices.hasServer); // Google Drive has no server that could answer.
    connect(more, &QPushButton::clicked, this, [this, folders = std::move(choices.folders)]() {
        PdmVaultRulesDialog dialog(Settings(), folders, this);
        if (dialog.exec() == QDialog::Accepted) {
            settings_ = dialog.Settings();
        }
    });
    connect(gives_, &QCheckBox::toggled, this, [this]() { ShowExample(); });
    connect(pattern_, &QLineEdit::textChanged, this, [this]() { ShowExample(); });
    connect(next_, &QSpinBox::valueChanged, this, [this]() { ShowExample(); });
    ShowExample();
    Finish();
}

void PdmVaultSettingsDialog::ShowExample() {
    const bool on = gives_->isChecked();
    pattern_->setEnabled(on);
    next_->setEnabled(on);
    const auto pattern = pattern_->text().trimmed().toStdString();
    const bool fits = on && !pattern.empty() && !PatternProblem(pattern);
    example_->setText(fits ? tr("The next part gets %1.").arg(Q(NumberFor(pattern, next_->value()))) : tr("Parts keep the numbers that they have."));
}

VaultSettings PdmVaultSettingsDialog::Settings() const {
    auto settings = settings_;
    settings.numbers = {gives_->isChecked() ? pattern_->text().trimmed().toStdString() : std::string(), next_->value()};
    settings.releases = {pdf_->isChecked(), dxf_->isChecked(), step_->isChecked()};
    settings.reviews = {secondPerson_->isChecked(), notesDone_->isChecked()};
    settings.browser = browser_->isChecked();
    const QString maker = maker_->currentText().simplified();
    settings.maker = maker == maker_->itemText(0) ? std::string() : maker.toStdString();
    return settings;
}

QString PdmVaultSettingsDialog::Problem() const {
    if (!gives_->isChecked()) {
        return {};
    }
    const auto pattern = pattern_->text().trimmed().toStdString();
    if (pattern.empty()) {
        return tr("Enter a pattern such as %1.").arg(QString::fromLatin1(kUsualPattern));
    }
    const auto problem = SettingsProblem(Settings());
    return problem ? Q(*problem) : QString();
}

} // namespace spark3d::ui::desktop
