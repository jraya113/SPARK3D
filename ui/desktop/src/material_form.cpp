#include "material_catalog.hpp"
#include "materials_window.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// Accepts "68.9" everywhere, and "68,9" where people write it so.
std::optional<double> ToNumber(const QString& text) {
    bool ok = false;
    double value = QLocale::c().toDouble(text, &ok);
    if (!ok) {
        value = QLocale().toDouble(text, &ok);
    }
    return ok ? std::optional(value) : std::nullopt;
}

} // namespace

namespace {

/// The window with the values of an own material
class MaterialForm {
public:
    MaterialForm(materials::Material material, const std::function<QString(const materials::Material&)>& problemWith,
                 QWidget* parent)
        : material_(std::move(material)), problemWith_(problemWith), parent_(parent) {}

    std::optional<materials::Material> Run();

private:
    void BuildFields();
    void OnAccepted();

    materials::Material material_;
    const std::function<QString(const materials::Material&)>& problemWith_;
    QWidget* parent_;
    QDialog dialog_{parent_};
    QWidget* page_ = nullptr;
    QFormLayout* form_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* category_ = nullptr;
    QLineEdit* designation_ = nullptr;
    QLineEdit* condition_ = nullptr;
    QComboBox* finish_ = nullptr;
    QLineEdit* density_ = nullptr;
    std::vector<QLineEdit*> numbers_;
    QLineEdit* source_ = nullptr;
    QLineEdit* note_ = nullptr;
    QLabel* problem_ = nullptr;
    materials::Material before_;
};

std::optional<materials::Material> MaterialForm::Run() {
    dialog_.setWindowTitle(MaterialsWindow::tr("Material"));
    dialog_.setObjectName(QStringLiteral("materialForm"));
    dialog_.resize(440, 560);
    auto* layout = new QVBoxLayout(&dialog_);
    auto* area = new QScrollArea(&dialog_);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    page_ = new QWidget(area);
    form_ = new QFormLayout(page_);
    area->setWidget(page_);
    layout->addWidget(area);

    BuildFields();

    problem_ = new QLabel(MaterialsWindow::tr("Only the name and the density are needed."), &dialog_);
    problem_->setObjectName(QStringLiteral("materialProblem"));
    problem_->setWordWrap(true);
    layout->addWidget(problem_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog_);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog_, &QDialog::reject);

    before_ = material_;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog_, [this] { OnAccepted(); });
    name_->setFocus();
    return dialog_.exec() == QDialog::Accepted ? std::optional(std::move(material_)) : std::nullopt;
}

void MaterialForm::BuildFields() {
    const auto addField = [this, page = page_, form = form_](const char* name, const QString& label, const QString& text) {
        auto* field = new QLineEdit(text, page);
        field->setObjectName(QString::fromLatin1(name));
        form->addRow(label, field);
        return field;
    };
    name_ = addField("name", MaterialsWindow::tr("Name"), QString::fromStdString(material_.name));
    category_ = new QComboBox(page_);
    category_->setObjectName(QStringLiteral("category"));
    category_->setEditable(true);
    for (const auto& known : materials::Categories()) {
        category_->addItem(QString::fromStdString(known));
    }
    category_->setCurrentText(QString::fromStdString(material_.category));
    form_->addRow(MaterialsWindow::tr("Category"), category_);
    designation_ = addField("designation", MaterialsWindow::tr("Standard or number"), QString::fromStdString(material_.designation));
    condition_ = addField("condition", MaterialsWindow::tr("Condition"), QString::fromStdString(material_.condition));
    finish_ = new QComboBox(page_);
    finish_->setObjectName(QStringLiteral("appearance"));
    finish_->addItem(MaterialsWindow::tr("Default"), QStringLiteral("default"));
    for (const auto& preset : viewport::GetMaterialPresets()) {
        finish_->addItem(QString::fromStdString(preset.displayName), QString::fromStdString(preset.id));
    }
    finish_->setCurrentIndex(qMax(0, finish_->findData(QString::fromStdString(material_.appearance))));
    form_->addRow(MaterialsWindow::tr("Appearance"), finish_);
    density_ =
        addField("density", MaterialsWindow::tr("Density (kg/m³)"), material_.density > 0.0 ? NumberText(material_.density) : QString());
    for (const auto& property : materials::Properties()) {
        const QString unit = QString::fromUtf8(property.unit);
        const QString label = MaterialsWindow::tr(property.label);
        const auto& value = material_.*property.value;
        numbers_.push_back(addField(property.key, unit.isEmpty() ? label : QStringLiteral("%1 (%2)").arg(label, unit),
                                    value ? NumberText(*value * property.scale) : QString()));
    }
    source_ = addField("source", MaterialsWindow::tr("Source of the values"), QString::fromStdString(materials::SourceText(material_)));
    note_ = addField("note", MaterialsWindow::tr("Note"), QString::fromStdString(material_.note));
}

void MaterialForm::OnAccepted() {
    QString wrong;
    // A field that was not touched keeps every digit of its value.
    const auto read = [&wrong](const QLineEdit* field, const QString& label, double scale, std::optional<double> old) {
        const QString text = field->text().trimmed();
        if (text.isEmpty()) {
            return std::optional<double>();
        }
        if (!field->isModified()) {
            return old;
        }
        const auto value = ToNumber(text);
        if (!value && wrong.isEmpty()) {
            wrong = MaterialsWindow::tr("%1 is not a number.").arg(label);
        }
        return value ? std::optional(*value / scale) : value;
    };
    material_.name = name_->text().trimmed().toStdString();
    material_.category = category_->currentText().trimmed().toStdString();
    material_.designation = designation_->text().trimmed().toStdString();
    material_.condition = condition_->text().trimmed().toStdString();
    material_.appearance = finish_->currentData().toString().toStdString();
    material_.source = source_->text().trimmed().toStdString();
    material_.note = note_->text().trimmed().toStdString();
    material_.density = read(density_, MaterialsWindow::tr("Density"), 1.0, before_.density).value_or(0.0);
    std::size_t i = 0;
    for (const auto& property : materials::Properties()) {
        material_.*property.value = read(numbers_[i++], MaterialsWindow::tr(property.label), property.scale, before_.*property.value);
    }
    if (wrong.isEmpty()) {
        wrong = QString::fromStdString(materials::Problem(material_));
    }
    if (wrong.isEmpty()) {
        wrong = problemWith_(material_);
    }
    if (wrong.isEmpty()) {
        dialog_.accept();
    } else {
        problem_->setProperty("missing", true);
        problem_->style()->polish(problem_);
        problem_->setText(wrong);
    }
}

} // namespace

std::optional<materials::Material> EditMaterial(materials::Material material,
                                                const std::function<QString(const materials::Material&)>& problemWith, QWidget* parent) {
    return MaterialForm(std::move(material), problemWith, parent).Run();
}

} // namespace spark3d::ui::desktop
