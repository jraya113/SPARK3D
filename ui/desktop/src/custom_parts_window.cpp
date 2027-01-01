#include "custom_parts_window.hpp"

#include "custom_part_files.hpp"
#include "custom_part_form.hpp"
#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "material_catalog.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using document::CustomPart;

namespace {

QString Q(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

CustomPartsWindow::CustomPartsWindow(DesktopWorkspace& workspace)
    : QDialog(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("customPartsWindow"));
    setWindowTitle(tr("Custom Parts"));
    resize(820, 460);
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Your own parts for the Content Center, sorted by how they are made. Each one is a copy with its own file, "
                                "material, part number and supplier."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("customPartList"));
    list_->setHeaderLabels({tr("Part"), tr("Part number"), tr("Supplier"), tr("Material"), tr("Notes")});
    list_->header()->resizeSection(0, 230);
    list_->header()->resizeSection(3, 170);
    layout->addWidget(list_, 1);
    place_ = new QLabel(this);
    place_->setTextFormat(Qt::PlainText);
    place_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    place_->setWordWrap(true);
    layout->addWidget(place_);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("customPartMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    layout->addWidget(message_);
    AddButtons();
    connect(list_, &QTreeWidget::itemSelectionChanged, this, &CustomPartsWindow::ShowButtons);
    connect(list_, &QTreeWidget::itemDoubleClicked, this, &CustomPartsWindow::Place);
    Load();
}

void CustomPartsWindow::AddButtons() {
    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text, void (CustomPartsWindow::*action)()) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, this, action);
        row->addWidget(made);
        return made;
    };
    addOpen_ = button("addOpenPart", tr("Add Open Part..."), &CustomPartsWindow::AddOpenPart);
    const bool canAdd = !workspace_.drawingFile_ && !workspace_.presentation_ && !workspace_.session_.ListBodies().empty();
    addOpen_->setEnabled(canAdd);
    addOpen_->setToolTip(canAdd ? tr("Adds a copy of the part or assembly that is open now") : tr("Open a part with a body first"));
    auto* files = button("addPartFiles", tr("Add Files..."), &CustomPartsWindow::AddFiles);
    files->setToolTip(tr("Adds copies of Spark Designer files. Open STEP and other files first, and then add the open part"));
    files->setVisible(kCoreCanOpenPickedFiles);
    row->addStretch();
    forOne_ = {button("placeCustomPart", tr("Place"), &CustomPartsWindow::Place), button("editCustomPart", tr("Edit..."), &CustomPartsWindow::Edit),
               button("openCustomPart", tr("Open"), &CustomPartsWindow::Open), button("removeCustomPart", tr("Remove"), &CustomPartsWindow::Remove)};
    row->addStretch();
    auto* folder = button("customPartFolder", tr("Folder..."), &CustomPartsWindow::ChooseFolder);
    folder->setToolTip(tr("Keeps the parts in another folder, for example one that you share"));
    folder->setVisible(kCoreCanOpenPickedFiles);
    auto* close = new QPushButton(tr("Close"), this);
    close->setObjectName(QStringLiteral("closeCustomParts"));
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(close);
    static_cast<QVBoxLayout*>(layout())->addLayout(row);
}

void CustomPartsWindow::Load(const std::string& file) {
    auto all = CustomParts().List();
    parts_ = std::move(all.value);
    message_->setText(all ? QString() : Q(all.error));
    place_->setText(tr("Folder: %1").arg(CustomPartsPlace()));
    list_->clear();
    QTreeWidgetItem* process = nullptr;
    for (std::size_t i = 0; i < parts_.size(); ++i) { // Sorted by process
        const auto& part = parts_[i];
        if (!process || process->text(0) != Q(part.process)) {
            process = new QTreeWidgetItem(list_, {Q(part.process)});
            process->setFirstColumnSpanned(true);
            process->setFlags(Qt::ItemIsEnabled);
            process->setExpanded(true);
        }
        auto* item = new QTreeWidgetItem(process, {Q(part.name), Q(part.number), Q(part.supplier), Q(part.material), Q(part.notes).simplified()});
        item->setData(0, Qt::UserRole, static_cast<int>(i));
        item->setToolTip(4, Qt::convertFromPlainText(Q(part.notes)));
        if (part.file == file) {
            list_->setCurrentItem(item);
        }
    }
    ShowButtons();
}

const CustomPart* CustomPartsWindow::Chosen() const {
    const auto items = list_->selectedItems();
    const auto index = items.isEmpty() ? QVariant() : items.front()->data(0, Qt::UserRole);
    return index.isValid() ? &parts_[static_cast<std::size_t>(index.toInt())] : nullptr;
}

void CustomPartsWindow::ShowButtons() {
    for (auto* button : forOne_) {
        button->setEnabled(Chosen() != nullptr);
    }
}

QStringList CustomPartsWindow::Processes() const {
    QStringList all{tr("3D printing"),       tr("Casting"),       tr("CNC machining"), tr("Composite layup"), tr("Custom extrusion"),
                    tr("Forging"),           tr("Injection molding"), tr("Laser cutting"), tr("Purchased part"),  tr("Sheet metal"),
                    tr("Stamping"),          tr("Thermoforming"), tr("Turning"),       tr("Water jet cutting"), tr("Welding"), tr("Woodworking")};
    for (const auto& part : parts_) {
        if (!all.contains(Q(part.process), Qt::CaseInsensitive)) {
            all << Q(part.process);
        }
    }
    all.sort(Qt::CaseInsensitive);
    return all;
}

void CustomPartsWindow::Tell(const QString& message) {
    message_->setText(message);
}

std::optional<QString> CustomPartsWindow::Add(document::DocumentState state, const CustomPart& part, const std::optional<materials::Material>& material) {
    const auto folder = CustomParts();
    const auto now = folder.List();
    if (!now) {
        return Q(now.error);
    }
    const auto old = std::find_if(now.value.begin(), now.value.end(), [&](const auto& each) { return Q(each.name).compare(Q(part.name), Qt::CaseInsensitive) == 0; });
    const bool isThere = old != now.value.end();
    if (isThere) {
        const auto file = document::ComponentFileName(folder.PathOf(*old));
        if (!workspace_.documentPath_.isEmpty() && document::ComponentFileName(ToPath(workspace_.documentPath_)) == file) {
            return tr("%1 is open now. Save it to change the part in the Content Center.").arg(Q(old->name));
        }
        if (QMessageBox::question(this, windowTitle(),
                                  tr("The Content Center already has %1. Replace it? Assemblies that use it can take over the new one with Update Parts.")
                                      .arg(Q(old->name).toHtmlEscaped())) != QMessageBox::Yes) {
            return std::nullopt;
        }
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto added = folder.Add(std::move(state), part, material, isThere);
    QGuiApplication::restoreOverrideCursor();
    if (!added) {
        return Q(added.error);
    }
    Load(added.value.file);
    return QString();
}

void CustomPartsWindow::AddOpenPart() {
    QStringList left;
    auto state = workspace_.WholeState(QString(), &left);
    const auto properties = document::PropertiesOf(workspace_.session_);
    CustomPart start;
    start.name = QFileInfo(workspace_.documentName_).completeBaseName().toStdString();
    start.number = document::TextOf(properties, "Part Number");
    start.supplier = document::TextOf(properties, "Vendor");
    start.notes = document::TextOf(properties, "Description");
    start.material = workspace_.activeMaterialName_.toStdString();
    CustomPartForm form(tr("Add Open Part"), start, Processes(), true, this);
    if (form.exec() != QDialog::Accepted) {
        return;
    }
    const auto part = form.Part();
    if (const auto problem = Add(std::move(state), part, form.Material())) {
        Tell(problem->isEmpty() ? tr("%1 is in the Content Center now, under Custom parts.").arg(Q(part.name)) : *problem);
    }
}

void CustomPartsWindow::AddFiles() {
    const auto files = files::OpenFileNames(this, tr("Add Files"), {}, ModelFilter());
    if (files.isEmpty()) {
        return;
    }
    CustomPart start;
    if (files.size() == 1) {
        start.name = QFileInfo(files.front()).completeBaseName().toStdString();
    }
    CustomPartForm form(files.size() == 1 ? tr("Add File") : tr("Add %1 Files").arg(files.size()), start, Processes(), files.size() == 1, this);
    if (form.exec() != QDialog::Accepted) {
        return;
    }
    int count = 0;
    QStringList problems;
    for (const QString& file : files) {
        auto part = form.Part();
        if (files.size() > 1) {
            part.name = QFileInfo(file).completeBaseName().toStdString();
        }
        if (!IsModelFile(file)) {
            problems << tr("%1 is not a part or an assembly.").arg(QFileInfo(file).fileName());
            continue;
        }
        auto state = document::LoadDocument(ToPath(file));
        if (!state) {
            problems << QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), Q(state.error));
            continue;
        }
        const auto problem = Add(std::move(state.value), part, form.Material());
        if (problem && problem->isEmpty()) {
            ++count;
        } else if (problem) {
            problems << QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), *problem);
        }
    }
    problems.prepend(count == 1 ? tr("Added 1 part.") : tr("Added %1 parts.").arg(count));
    Tell(problems.join(QLatin1Char('\n')));
}

void CustomPartsWindow::Edit() {
    const auto* chosen = Chosen();
    if (!chosen) {
        return;
    }
    CustomPartForm form(tr("Edit Part"), *chosen, Processes(), true, this);
    if (form.exec() != QDialog::Accepted) {
        return;
    }
    const auto changed = CustomParts().Change(form.Part(), form.Material());
    Load(changed.value.file);
    if (!changed) {
        Tell(Q(changed.error));
    }
}

void CustomPartsWindow::Remove() {
    const auto* chosen = Chosen();
    if (!chosen || QMessageBox::question(this, windowTitle(),
                                         tr("Take %1 out of the Content Center? Its file stays in the folder, because assemblies can use it.")
                                             .arg(Q(chosen->name).toHtmlEscaped())) != QMessageBox::Yes) {
        return;
    }
    const auto removed = CustomParts().Remove(chosen->file);
    Load();
    if (!removed) {
        Tell(Q(removed.error));
    }
}

void CustomPartsWindow::Place() {
    if (const auto* chosen = Chosen()) {
        SetLastCustomPart(Q(document::ComponentFileName(CustomParts().PathOf(*chosen))));
        accept();
        ParameterDialog::RunCommand(&workspace_, [workspace = &workspace_]() { workspace->OnPlaceFastener(); });
    }
}

void CustomPartsWindow::Open() {
    if (const auto* chosen = Chosen()) {
        const QString file = Q(document::ComponentFileName(CustomParts().PathOf(*chosen)));
        accept();
        workspace_.OpenInTab(file);
    }
}

void CustomPartsWindow::ChooseFolder() {
    const QString folder = files::ExistingDirectory(this, tr("Folder for Custom Parts"), QFileInfo::exists(CustomPartsPlace()) ? CustomPartsPlace() : QString());
    if (!folder.isEmpty()) {
        SetCustomPartsPlace(folder);
        Load();
    }
}

} // namespace spark3d::ui::desktop
