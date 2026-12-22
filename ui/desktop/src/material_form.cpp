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

std::optional<materials::Material> EditMaterial(materials::Material material,
                                                const std::function<QString(const materials::Material&)>& problemWith, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle(MaterialsWindow::tr("Material"));
    dialog.setObjectName(QStringLiteral("materialForm"));
    dialog.resize(440, 560);
    auto* layout = new QVBoxLayout(&dialog);
    auto* area = new QScrollArea(&dialog);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget(area);
    auto* form = new QFormLayout(page);
    area->setWidget(page);
    layout->addWidget(area);

    const auto addField = [page, form](const char* name, const QString& label, const QString& text) {
        auto* field = new QLineEdit(text, page);
        field->setObjectName(QString::fromLatin1(name));
        form->addRow(label, field);
        return field;
    };
    auto* name = addField("name", MaterialsWindow::tr("Name"), QString::fromStdString(material.name));
    auto* category = new QComboBox(page);
    category->setObjectName(QStringLiteral("category"));
    category->setEditable(true);
    for (const auto& known : materials::Categories()) {
        category->addItem(QString::fromStdString(known));
    }
    category->setCurrentText(QString::fromStdString(material.category));
    form->addRow(MaterialsWindow::tr("Category"), category);
    auto* designation = addField("designation", MaterialsWindow::tr("Standard or number"), QString::fromStdString(material.designation));
    auto* condition = addField("condition", MaterialsWindow::tr("Condition"), QString::fromStdString(material.condition));
    auto* finish = new QComboBox(page);
    finish->setObjectName(QStringLiteral("appearance"));
    finish->addItem(MaterialsWindow::tr("Default"), QStringLiteral("default"));
    for (const auto& preset : viewport::GetMaterialPresets()) {
        finish->addItem(QString::fromStdString(preset.displayName), QString::fromStdString(preset.id));
    }
    finish->setCurrentIndex(qMax(0, finish->findData(QString::fromStdString(material.appearance))));
    form->addRow(MaterialsWindow::tr("Appearance"), finish);
    auto* density =
        addField("density", MaterialsWindow::tr("Density (kg/m³)"), material.density > 0.0 ? NumberText(material.density) : QString());
    std::vector<QLineEdit*> numbers;
    for (const auto& property : materials::Properties()) {
        const QString unit = QString::fromUtf8(property.unit);
        const QString label = MaterialsWindow::tr(property.label);
        const auto& value = material.*property.value;
        numbers.push_back(addField(property.key, unit.isEmpty() ? label : QStringLiteral("%1 (%2)").arg(label, unit),
                                   value ? NumberText(*value * property.scale) : QString()));
    }
    auto* source = addField("source", MaterialsWindow::tr("Source of the values"), QString::fromStdString(materials::SourceText(material)));
    auto* note = addField("note", MaterialsWindow::tr("Note"), QString::fromStdString(material.note));

    auto* problem = new QLabel(MaterialsWindow::tr("Only the name and the density are needed."), &dialog);
    problem->setObjectName(QStringLiteral("materialProblem"));
    problem->setWordWrap(true);
    layout->addWidget(problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const auto before = material;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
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
        material.name = name->text().trimmed().toStdString();
        material.category = category->currentText().trimmed().toStdString();
        material.designation = designation->text().trimmed().toStdString();
        material.condition = condition->text().trimmed().toStdString();
        material.appearance = finish->currentData().toString().toStdString();
        material.source = source->text().trimmed().toStdString();
        material.note = note->text().trimmed().toStdString();
        material.density = read(density, MaterialsWindow::tr("Density"), 1.0, before.density).value_or(0.0);
        std::size_t i = 0;
        for (const auto& property : materials::Properties()) {
            material.*property.value = read(numbers[i++], MaterialsWindow::tr(property.label), property.scale, before.*property.value);
        }
        if (wrong.isEmpty()) {
            wrong = QString::fromStdString(materials::Problem(material));
        }
        if (wrong.isEmpty()) {
            wrong = problemWith(material);
        }
        if (wrong.isEmpty()) {
            dialog.accept();
        } else {
            problem->setProperty("missing", true);
            problem->style()->polish(problem);
            problem->setText(wrong);
        }
    });
    name->setFocus();
    return dialog.exec() == QDialog::Accepted ? std::optional(std::move(material)) : std::nullopt;
}

} // namespace spark3d::ui::desktop
