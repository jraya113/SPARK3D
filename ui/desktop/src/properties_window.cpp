// The Properties windows of a document, of a body and of a part of an assembly.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

namespace spark3d::ui::desktop {

namespace {

/// A page of names and values. The values can be selected and copied.
class Facts {
public:
    Facts(QTabWidget* pages, const QString& title)
        : page_(new QWidget(pages)),
          rows_(new QFormLayout(page_)) {
        rows_->setLabelAlignment(Qt::AlignLeft);
        pages->addTab(page_, title);
    }
    void Add(const QString& name, const QString& value, const char* object = nullptr) {
        auto* label = new QLabel(value, page_);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setWordWrap(true);
        if (object) {
            label->setObjectName(QString::fromLatin1(object));
        }
        rows_->addRow(name, label);
    }
    QLineEdit* AddField(const QString& name, const std::string& value, const char* object) {
        auto* field = new QLineEdit(QString::fromStdString(value), page_);
        field->setObjectName(QString::fromLatin1(object));
        rows_->addRow(name, field);
        return field;
    }
    QPlainTextEdit* AddText(const QString& name, const std::string& value, const char* object) {
        auto* field = new QPlainTextEdit(QString::fromStdString(value), page_);
        field->setObjectName(QString::fromLatin1(object));
        field->setMaximumHeight(90);
        field->setTabChangesFocus(true);
        rows_->addRow(name, field);
        return field;
    }

private:
    QWidget* page_;
    QFormLayout* rows_;
};

QString Size(double x, double y, double z, document::LengthUnit unit) {
    return QStringLiteral("%1 × %2 × %3").arg(viewport::LengthText(x, unit), viewport::LengthText(y, unit), viewport::LengthText(z, unit));
}

/// A window with pages, and OK and Cancel.
struct Window {
    Window(QWidget* parent, const QString& title)
        : dialog(parent) {
        dialog.setObjectName(QStringLiteral("propertiesWindow"));
        dialog.setWindowTitle(title);
        dialog.resize(460, 380);
        auto* column = new QVBoxLayout(&dialog);
        pages = new QTabWidget(&dialog);
        column->addWidget(pages);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        column->addWidget(buttons);
    }
    QDialog dialog;
    QTabWidget* pages = nullptr;
};

} // namespace

void DesktopWorkspace::AddPhysicalPage(QTabWidget* pages, const std::vector<std::string>& bodies) const {
    Facts facts(pages, tr("Physical"));
    const auto mass = MassOfBodies(bodies);
    if (!mass) {
        facts.Add(tr("Mass:"), QString::fromStdString(mass.error));
        return;
    }
    std::set<QString> names;
    for (const auto& body : bodies) {
        names.insert(QString::fromStdString(MaterialOfBody(body).name));
    }
    const auto& m = mass.value;
    const auto unit = Unit();
    facts.Add(tr("Material:"), QStringList(names.begin(), names.end()).join(QStringLiteral(", ")));
    facts.Add(tr("Mass:"), m.kg < 0.1 ? tr("%1 g").arg(QLocale::c().toString(m.kg * 1000.0, 'g', 5)) : tr("%1 kg").arg(QLocale::c().toString(m.kg, 'g', 5)),
              "propertiesMass");
    facts.Add(tr("Volume:"), viewport::VolumeText(m.volume, unit));
    facts.Add(tr("Surface:"), viewport::AreaText(m.area, unit));
    facts.Add(tr("Center of mass:"),
              QStringLiteral("%1, %2, %3").arg(viewport::LengthText(m.center.x, unit), viewport::LengthText(m.center.y, unit), viewport::LengthText(m.center.z, unit)));
    if (!m.withoutMass.empty()) {
        facts.Add(tr("Left out:"), tr("%n body(ies) without a closed volume", nullptr, static_cast<int>(m.withoutMass.size())));
    }
}

void DesktopWorkspace::ShowDocumentProperties() {
    Window window(this, tr("Properties of %1").arg(documentName_));
    const auto bodies = session_.ListBodies();
    std::vector<std::string> ids;
    for (const auto& body : bodies) {
        ids.push_back(body.id);
    }

    Facts general(window.pages, tr("General"));
    general.Add(tr("Name:"), documentName_);
    general.Add(tr("Kind:"), presentation_ ? tr("Presentation") : drawingFile_ ? tr("Drawing") : IsAssembly() ? tr("Assembly") : tr("Part"), "propertiesKind");
    if (const QFileInfo file(documentPath_); !documentPath_.isEmpty() && file.exists()) {
        general.Add(tr("Folder:"), QDir::toNativeSeparators(file.absolutePath()));
        general.Add(tr("Size on disk:"), QLocale().formattedDataSize(file.size()));
        general.Add(tr("Saved:"), QLocale().toString(file.lastModified(), QLocale::ShortFormat));
    } else {
        general.Add(tr("File:"), tr("Not saved yet"));
    }
    if (!drawingFile_) {
        general.Add(tr("Bodies:"), QString::number(bodies.size()));
        general.Add(tr("Steps:"), QString::number(session_.ListFeatures().size()));
    }

    const auto before = document::ParseProjectProperties(session_.Record(document::kProjectRecord));
    QLineEdit* number = nullptr;
    QLineEdit* revision = nullptr;
    QLineEdit* title = nullptr;
    QLineEdit* description = nullptr;
    QPlainTextEdit* comments = nullptr;
    if (!presentation_ && !drawingFile_) {
        Facts project(window.pages, tr("Project"));
        number = project.AddField(tr("Part number:"), before.partNumber, "propertiesPartNumber");
        number->setPlaceholderText(documentName_);
        number->setToolTip(tr("Assemblies show it in their bill of materials and parts list"));
        revision = project.AddField(tr("Revision:"), before.revision, "propertiesRevision");
        title = project.AddField(tr("Title:"), before.title, "propertiesTitle");
        description = project.AddField(tr("Description:"), before.description, "propertiesDescription");
        comments = project.AddText(tr("Comments:"), before.comments, "propertiesComments");
    }
    if (!ids.empty()) {
        AddPhysicalPage(window.pages, ids);
    }
    if (window.dialog.exec() != QDialog::Accepted || !number) {
        return;
    }
    const document::ProjectProperties after{number->text().trimmed().toStdString(), revision->text().trimmed().toStdString(),
                                            title->text().trimmed().toStdString(), description->text().trimmed().toStdString(),
                                            comments->toPlainText().trimmed().toStdString()};
    if (after != before) {
        Report(document::StoreProjectProperties(session_, after), tr("Changed the properties."));
    }
}

void DesktopWorkspace::ShowBodyProperties(const std::string& bodyId) {
    const auto bodies = session_.ListBodies();
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& each) { return each.id == bodyId; });
    if (body == bodies.end()) {
        return;
    }
    const auto features = session_.ListFeatures();
    const auto placed = document::ComponentOfBody(features, bodyId);
    const QString name = NameOfPart(bodyId);
    Window window(this, tr("Properties of %1").arg(name));
    Facts general(window.pages, tr("General"));
    QLineEdit* field = nullptr;
    if (placed.component || presentation_) {
        general.Add(tr("Name:"), name);
    } else {
        field = general.AddField(tr("Name:"), name.toStdString(), "propertiesName");
    }
    if (const auto* part = placed.component && placed.component->component ? placed.component->component.get() : nullptr) {
        if (generators::IsLibraryKey(part->file)) {
            general.Add(tr("Standard part:"), QString::fromStdString(part->name));
        } else {
            general.Add(tr("File:"), QDir::toNativeSeparators(QString::fromStdString(part->file)));
        }
        if (!part->shownConfiguration.empty()) {
            general.Add(tr("Version:"), QString::fromStdString(part->shownConfiguration));
        }
        if (const auto record = part->records.find(std::string(document::kProjectRecord)); record != part->records.end()) {
            const auto project = document::ParseProjectProperties(record->second);
            for (const auto& [label, value] : std::initializer_list<std::pair<QString, const std::string&>>{
                     {tr("Part number:"), project.partNumber}, {tr("Revision:"), project.revision}, {tr("Description:"), project.description}}) {
                if (!value.empty()) {
                    general.Add(label, QString::fromStdString(value));
                }
            }
        }
    }
    general.Add(tr("Outer size:"), Size(body->bounds.SizeX(), body->bounds.SizeY(), body->bounds.SizeZ(), Unit()), "propertiesSize");
    general.Add(tr("Faces:"), QString::number(body->faceCount));
    general.Add(tr("Edges:"), QString::number(body->edgeCount));
    AddPhysicalPage(window.pages, {bodyId});
    if (window.dialog.exec() == QDialog::Accepted && field && field->text().trimmed() != name) {
        RenameBody(bodyId, field->text().trimmed());
    }
}

} // namespace spark3d::ui::desktop
