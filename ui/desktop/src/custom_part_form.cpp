#include "custom_part_form.hpp"

#include "material_catalog.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

CustomPartForm::CustomPartForm(const QString& title, const document::CustomPart& start, const QStringList& processes, bool hasName, QWidget* parent)
    : QDialog(parent), start_(start), hasName_(hasName) {
    setObjectName(QStringLiteral("customPartForm"));
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    const auto line = [&](const char* id, const QString& label, const std::string& text) {
        auto* input = new QLineEdit(QString::fromStdString(text), this);
        input->setObjectName(QString::fromLatin1(id));
        input->setMinimumWidth(280);
        form->addRow(label, input);
        return input;
    };
    name_ = line("customName", tr("Name:"), start.name);
    form->setRowVisible(name_, hasName);
    process_ = new QComboBox(this);
    process_->setObjectName(QStringLiteral("customProcess"));
    process_->setEditable(true);
    process_->addItems(processes);
    process_->setCurrentText(QString::fromStdString(start.process));
    process_->lineEdit()->setPlaceholderText(tr("How the part is made"));
    process_->setToolTip(tr("Choose a process or type your own"));
    form->addRow(tr("Process:"), process_);
    number_ = line("customNumber", tr("Part number:"), start.number);
    form->setRowVisible(number_, hasName);
    supplier_ = line("customSupplier", tr("Supplier:"), start.supplier);
    material_ = line("customMaterial", tr("Material:"), start.material);
    material_->setPlaceholderText(tr("As in the file"));
    QStringList materials;
    for (const auto& own : OwnMaterials()) {
        materials << QString::fromStdString(own.name);
    }
    for (const auto& each : materials::Library()) {
        materials << QString::fromStdString(each.name);
    }
    auto* completer = new QCompleter(materials, material_);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    material_->setCompleter(completer);
    notes_ = new QPlainTextEdit(QString::fromStdString(start.notes), this);
    notes_->setObjectName(QStringLiteral("customNotes"));
    notes_->setTabChangesFocus(true);
    notes_->setMaximumHeight(80);
    form->addRow(tr("Notes:"), notes_);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("customProblem"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    layout->addWidget(message_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &CustomPartForm::Accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

document::CustomPart CustomPartForm::Part() const {
    auto part = start_;
    part.name = name_->text().trimmed().toStdString();
    part.process = process_->currentText().trimmed().toStdString();
    part.number = number_->text().trimmed().toStdString();
    part.supplier = supplier_->text().trimmed().toStdString();
    part.notes = notes_->toPlainText().trimmed().toStdString();
    return part;
}

std::optional<materials::Material> CustomPartForm::Material() const {
    const QString name = material_->text().trimmed();
    return name.isEmpty() || name.toStdString() == start_.material ? std::nullopt : FindMaterial(name);
}

void CustomPartForm::Accept() {
    auto part = Part();
    if (!hasName_) {
        part.name = "-"; // Each file gives its own.
    }
    const QString material = material_->text().trimmed();
    if (const auto problem = document::ProblemWith(part); !problem.empty()) {
        message_->setText(QString::fromStdString(problem));
    } else if (!material.isEmpty() && material.toStdString() != start_.material && !Material()) {
        message_->setText(tr("There is no material named %1. Materials lists all of them, and there you can make your own.").arg(material));
    } else {
        accept();
    }
}

} // namespace spark3d::ui::desktop
