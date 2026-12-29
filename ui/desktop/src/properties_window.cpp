// The Properties windows of a document, of a body and of a part of an assembly.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/viewport/measurement.hpp"

#include "document_address.hpp"
#include "theme.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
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

/// A property with its label in the language of the user.
struct Entry {
    std::string document::ProjectProperties::*text;
    QString label;
    const char* object;
};

/// The table of the properties that the user named, and of the parameters that are properties as well.
class OwnProperties {
public:
    OwnProperties(QTabWidget* pages, const std::vector<document::OwnProperty>& own, const document::PropertyTexts& exported) {
        auto* page = new QWidget(pages);
        auto* column = new QVBoxLayout(page);
        table_ = new QTableWidget(0, 2, page);
        table_->setObjectName(QStringLiteral("ownProperties"));
        table_->setHorizontalHeaderLabels({QObject::tr("Name"), QObject::tr("Value")});
        table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table_->verticalHeader()->hide();
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        column->addWidget(table_);
        for (const auto& each : own) {
            Add(QString::fromStdString(each.name), QString::fromStdString(each.value));
        }
        for (const auto& [name, value] : exported) {
            Add(QString::fromStdString(name), QString::fromStdString(value));
            for (int cell = 0; cell < 2; ++cell) {
                auto* item = table_->item(table_->rowCount() - 1, cell);
                item->setFlags(Qt::ItemIsSelectable);
                item->setToolTip(QObject::tr("Comes from the Parameters window"));
            }
        }
        auto* buttons = new QHBoxLayout;
        auto* add = new QPushButton(QObject::tr("Add"), page);
        add->setObjectName(QStringLiteral("addProperty"));
        auto* remove = new QPushButton(QObject::tr("Delete"), page);
        remove->setObjectName(QStringLiteral("deleteProperty"));
        for (auto* button : {add, remove}) {
            button->setAutoDefault(false);
            buttons->addWidget(button);
        }
        buttons->addStretch();
        column->addLayout(buttons);
        QObject::connect(add, &QPushButton::clicked, table_, [this]() {
            Add({}, {});
            const int row = table_->rowCount() - 1;
            table_->setCurrentCell(row, 0);
            table_->editItem(table_->item(row, 0));
        });
        QObject::connect(remove, &QPushButton::clicked, table_, [this]() {
            if (const int row = table_->currentRow(); row >= 0 && IsOwn(row)) {
                table_->removeRow(row);
            }
        });
        pages->addTab(page, QObject::tr("Custom"));
    }

    /// Without the rows that are empty.
    [[nodiscard]] std::vector<document::OwnProperty> Get() const {
        std::vector<document::OwnProperty> out;
        for (int row = 0; row < table_->rowCount(); ++row) {
            const auto text = [&](int cell) { return table_->item(row, cell)->text().trimmed().toStdString(); };
            if (IsOwn(row) && !(text(0).empty() && text(1).empty())) {
                out.push_back({text(0), text(1)});
            }
        }
        return out;
    }

private:
    void Add(const QString& name, const QString& value) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        table_->setItem(row, 0, new QTableWidgetItem(name));
        table_->setItem(row, 1, new QTableWidgetItem(value));
    }
    [[nodiscard]] bool IsOwn(int row) const { return table_->item(row, 0)->flags().testFlag(Qt::ItemIsEditable); }

    QTableWidget* table_ = nullptr;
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
        dialog.resize(480, 460);
        auto* column = new QVBoxLayout(&dialog);
        pages = new QTabWidget(&dialog);
        column->addWidget(pages);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        note = new QLabel(&dialog);
        note->setObjectName(QStringLiteral("propertiesNote"));
        note->setWordWrap(true);
        note->hide();
        column->addWidget(note);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [this]() {
            const QString problem = check ? check() : QString();
            if (problem.isEmpty()) {
                dialog.accept();
            } else {
                note->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
                Say(problem);
            }
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        column->addWidget(buttons);
    }
    void Say(const QString& text) {
        note->setText(text);
        note->show();
    }
    QDialog dialog;
    QTabWidget* pages = nullptr;
    QLabel* note = nullptr;
    std::function<QString()> check; // What is wrong with what was typed, or nothing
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
        general.Add(tr("Folder:"), QDir::toNativeSeparators(FolderWith(file.filePath())));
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
    if (presentation_ || drawingFile_) {
        if (!ids.empty()) {
            AddPhysicalPage(window.pages, ids);
        }
        window.dialog.exec();
        return;
    }
    using P = document::ProjectProperties;
    std::vector<std::pair<std::string P::*, QLineEdit*>> fields;
    const auto addPage = [&](const QString& name, const std::vector<Entry>& entries) {
        Facts page(window.pages, name);
        for (const auto& entry : entries) {
            fields.emplace_back(entry.text, page.AddField(entry.label, before.*entry.text, entry.object));
        }
        return page;
    };
    addPage(tr("Project"), {{&P::partNumber, tr("Part number:"), "propertiesPartNumber"},
                            {&P::stockNumber, tr("Stock number:"), "propertiesStockNumber"},
                            {&P::description, tr("Description:"), "propertiesDescription"},
                            {&P::revision, tr("Revision:"), "propertiesRevision"},
                            {&P::project, tr("Project:"), "propertiesProject"},
                            {&P::designer, tr("Designer:"), "propertiesDesigner"},
                            {&P::engineer, tr("Engineer:"), "propertiesEngineer"},
                            {&P::vendor, tr("Vendor:"), "propertiesVendor"},
                            {&P::cost, tr("Cost:"), "propertiesCost"},
                            {&P::created, tr("Created:"), "propertiesCreated"},
                            {&P::link, tr("Web link:"), "propertiesLink"}});
    fields.front().second->setPlaceholderText(documentName_);
    fields.front().second->setToolTip(tr("Assemblies show it in their bill of materials and parts list"));
    Facts summary = addPage(tr("Summary"), {{&P::title, tr("Title:"), "propertiesTitle"},
                                            {&P::company, tr("Company:"), "propertiesCompany"},
                                            {&P::keywords, tr("Keywords:"), "propertiesKeywords"}});
    auto* comments = summary.AddText(tr("Comments:"), before.comments, "propertiesComments");
    addPage(tr("Status"), {{&P::status, tr("Status:"), "propertiesStatus"},
                           {&P::checkedBy, tr("Checked by:"), "propertiesCheckedBy"},
                           {&P::approvedBy, tr("Approved by:"), "propertiesApprovedBy"}});
    document::PropertyTexts exported;
    const auto all = document::PropertiesOf(session_);
    for (const auto& name : document::ExportedNames(document::ReadParameterNotes(session_))) {
        exported.emplace_back(name, document::TextOf(all, name));
    }
    const OwnProperties own(window.pages, before.own, exported);
    if (!ids.empty()) {
        AddPhysicalPage(window.pages, ids);
    }
    window.Say(tr("A text such as =Plate <Width> mm takes the value of a parameter or another property."));

    P after;
    window.check = [&]() {
        for (const auto& [text, field] : fields) {
            after.*text = field->text().trimmed().toStdString();
        }
        after.comments = comments->toPlainText().trimmed().toStdString();
        after.own = own.Get();
        return QString::fromStdString(document::CheckProperties(after));
    };
    if (window.dialog.exec() == QDialog::Accepted && window.check().isEmpty() && after != before) {
        Report(document::StoreProjectProperties(session_, after), tr("Changed the properties."));
        RefreshDrawing(); // Its title block shows them.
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
        for (const auto& [label, value] : document::PropertiesOf(*part)) {
            general.Add(QString::fromStdString(label) + QLatin1Char(':'), QString::fromStdString(value));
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
