// The window with the calculators for machine parts. It stays open beside the model.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/calculators/calculators.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "choice_search.hpp"
#include "material_catalog.hpp"
#include "theme.hpp"
#include "value_box.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QTableWidget>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using calculators::Calculator;
using calculators::Input;
using calculators::Source;
using calculators::Verdict;

constexpr int kRoleValue = Qt::UserRole;
constexpr int kLeastResults = 5; // Rows that stay in sight

/// What the window asks the workspace for.
struct CalculatorHost {
    ValueBox::Evaluator evaluate;
    std::function<materials::Material(const QString&)> material; // The one of the document for an empty name
    std::function<double()> faceDiameter;                       // 0 when no round face is selected
    std::function<double()> mass;                               // kg of all bodies, 0 when there are none
    std::function<bool(const std::string&, double)> saveParameter;
    std::function<void(const QString&)> tell;
    document::LengthUnit unit = document::LengthUnit::Millimeter;
    QStringList materials;
    bool byTouch = false;
};

/// Never narrower than its longest name.
class NameList final : public QListWidget {
public:
    using QListWidget::QListWidget;

    QSize minimumSizeHint() const override {
        return {sizeHintForColumn(0) + verticalScrollBar()->sizeHint().width() + 2 * frameWidth(), QListWidget::minimumSizeHint().height()};
    }
};

/// Never narrower than its fields, so that the results beside it cannot cut them off.
class FieldArea final : public QScrollArea {
public:
    using QScrollArea::QScrollArea;

    QSize minimumSizeHint() const override {
        const int fields = widget() ? widget()->minimumSizeHint().width() : 0;
        return {fields + verticalScrollBar()->sizeHint().width() + 2 * frameWidth(), QScrollArea::minimumSizeHint().height()};
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == widget() && event->type() == QEvent::LayoutRequest) {
            updateGeometry();
        }
        return QScrollArea::eventFilter(watched, event);
    }
};

class CalculatorWindow final : public QDialog {
public:
    CalculatorWindow(CalculatorHost host, QWidget* parent)
        : QDialog(parent),
          host_(std::move(host)) {
        setObjectName(QStringLiteral("calculatorWindow"));
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(Tr("Calculators"));
        resize(980, 680);
        auto* layout = new QVBoxLayout(this);
        auto* parts = new QSplitter(this);
        layout->addWidget(parts, 1);

        list_ = new NameList(parts);
        list_->setObjectName(QStringLiteral("calculatorList"));
        for (const auto& calculator : calculators::Calculators()) {
            auto* item = new QListWidgetItem(Tr(calculator.name.c_str()), list_);
            item->setData(kRoleValue, QString::fromStdString(calculator.id));
            item->setToolTip(Tr(calculator.about.c_str()));
        }

        BuildQuestions(parts);
        BuildResults(parts);

        parts->setStretchFactor(0, 0);
        parts->setStretchFactor(1, 1);
        parts->setStretchFactor(2, 1);
        parts->setSizes({170, 370, 440});

        BuildButtons(layout);
        ConnectInputs();
        if (host_.byTouch) {
            touch::UseByFinger(*list_);
            touch::ScrollByFinger(*scroll_);
            touch::UseByFinger(*results_);
            touch::ReadByFinger(*formulas_);
        }
        list_->setCurrentRow(0);
    }

    /// Shows the calculator with this id.
    void Choose(const QString& id) {
        for (int row = 0; row < list_->count(); ++row) {
            if (list_->item(row)->data(kRoleValue).toString() == id) {
                list_->setCurrentRow(row);
            }
        }
    }

    /// A round face that was just clicked gives its diameter.
    void TakeFace() {
        const double diameter = host_.faceDiameter();
        if (diameter <= 0.0) {
            return;
        }
        for (const auto& input : now_->inputs) {
            if (input.source == Source::FaceDiameter && calculators::Counts(input, values_[now_->id])) {
                if (auto* box = findChild<ValueBox*>(QString::fromStdString(input.key))) {
                    box->setValue(diameter);
                }
            }
        }
    }

private:
    /// The questions of a calculator
    void BuildQuestions(QWidget* parts) {
        auto* left = new QWidget(parts);
        auto* leftColumn = new QVBoxLayout(left);
        leftColumn->setContentsMargins(0, 0, 0, 0);
        about_ = new QLabel(left);
        about_->setWordWrap(true);
        leftColumn->addWidget(about_);
        materialRow_ = new QWidget(left);
        auto* materialLine = new QHBoxLayout(materialRow_);
        materialLine->setContentsMargins(0, 0, 0, 0);
        materialLine->addWidget(new QLabel(Tr("Material:"), materialRow_));
        material_ = new QComboBox(materialRow_);
        material_->setObjectName(QStringLiteral("calculatorMaterial"));
        material_->addItem(Tr("Like the document"));
        material_->addItems(host_.materials);
        SearchWhileTyping(*material_);
        material_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        material_->setMinimumContentsLength(20);
        materialLine->addWidget(material_, 1);
        leftColumn->addWidget(materialRow_);
        scroll_ = new FieldArea(left);
        scroll_->setObjectName(QStringLiteral("calculatorFields"));
        scroll_->setWidgetResizable(true);
        scroll_->setFrameShape(QFrame::NoFrame);
        leftColumn->addWidget(scroll_, 1);
    }

    /// The results, their formulas, and saving them
    void BuildResults(QWidget* parts) {
        auto* right = new QWidget(parts);
        auto* rightColumn = new QVBoxLayout(right);
        rightColumn->setContentsMargins(0, 0, 0, 0);
        results_ = new QTableWidget(0, 3, right);
        results_->setObjectName(QStringLiteral("calculatorResults"));
        results_->setHorizontalHeaderLabels({Tr("Result"), Tr("Value"), QString()});
        results_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        results_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        results_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        results_->verticalHeader()->hide();
        results_->setSelectionBehavior(QAbstractItemView::SelectRows);
        results_->setSelectionMode(QAbstractItemView::SingleSelection);
        results_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        rightColumn->addWidget(results_, 3);
        notes_ = new QLabel(right);
        notes_->setObjectName(QStringLiteral("calculatorNotes"));
        notes_->setWordWrap(true);
        notes_->setTextFormat(Qt::PlainText);
        rightColumn->addWidget(notes_);
        auto* saveRow = new QHBoxLayout;
        auto* saveText = new QLabel(Tr("Save the selected result as the parameter:"), right);
        saveText->setWordWrap(true); // Leaves room for the fields when the text is large.
        saveRow->addWidget(saveText, 1);
        name_ = new QLineEdit(right);
        name_->setObjectName(QStringLiteral("resultName"));
        name_->setPlaceholderText(Tr("Name"));
        saveRow->addWidget(name_, 1);
        save_ = new QPushButton(Tr("Save"), right);
        save_->setObjectName(QStringLiteral("saveResult"));
        save_->setAutoDefault(false);
        saveRow->addWidget(save_);
        rightColumn->addLayout(saveRow);
        auto* heading = new QLabel(Tr("Formulas"), right);
        QFont bold = heading->font();
        bold.setBold(true);
        heading->setFont(bold);
        rightColumn->addWidget(heading);
        formulas_ = new QTextEdit(right); // Scrolls, so that long ones leave room for the results
        formulas_->setObjectName(QStringLiteral("calculatorFormulas"));
        formulas_->setReadOnly(true);
        formulas_->setFrameShape(QFrame::NoFrame);
        formulas_->viewport()->setAutoFillBackground(false);
        formulas_->setMinimumHeight(4 * formulas_->fontMetrics().lineSpacing());
        rightColumn->addWidget(formulas_, 2);
    }

    void BuildButtons(QVBoxLayout* layout) {
        auto* buttons = new QHBoxLayout;
        buttons->addStretch();
        auto* copy = new QPushButton(Tr("Copy Report"), this);
        copy->setObjectName(QStringLiteral("copyReport"));
        auto* shut = new QPushButton(Tr("Close"), this);
        shut->setObjectName(QStringLiteral("closeCalculators"));
        for (auto* button : {copy, shut}) {
            button->setAutoDefault(false);
            buttons->addWidget(button);
        }
        layout->addLayout(buttons);

        connect(shut, &QPushButton::clicked, this, &QDialog::close);
        connect(copy, &QPushButton::clicked, this, [this]() {
            if (const auto answer = calculators::Calculate(*now_, values_[now_->id])) {
                QApplication::clipboard()->setText(QString::fromStdString(calculators::ReportOf(*now_, values_[now_->id], answer.value)));
                host_.tell(Tr("The report is on the clipboard."));
            }
        });
    }

    void ConnectInputs() {
        connect(save_, &QPushButton::clicked, this, [this]() { Save(); });
        connect(name_, &QLineEdit::textChanged, this, [this]() { UpdateSave(); });
        connect(results_, &QTableWidget::itemSelectionChanged, this, [this]() { UpdateSave(); });
        connect(material_, &QComboBox::activated, this, [this]() {
            TakeMaterial();
            Fill();
        });
        connect(list_, &QListWidget::currentRowChanged, this, [this](int row) { Show(row); });
    }

    static QString Tr(const char* text) { return DesktopWorkspace::tr(text); }

    void Show(int row) {
        if (row < 0) {
            return;
        }
        now_ = &calculators::Calculators()[static_cast<std::size_t>(row)];
        auto [known, isNew] = values_.try_emplace(now_->id);
        if (isNew) {
            known->second = calculators::UsualValues(*now_);
            TakeMaterial();
            TakeMass();
        }
        about_->setText(Tr(now_->about.c_str()));
        formulas_->setPlainText(QString::fromStdString(now_->formulas));
        name_->clear();
        Fill();
        if (isNew) {
            TakeFace();
        }
    }

    void TakeMaterial() {
        const int row = material_->currentIndex();
        const auto material = host_.material(row > 0 ? material_->itemText(row) : QString());
        auto& values = values_[now_->id];
        for (const auto& input : now_->inputs) {
            const auto& value = input.source == Source::Yield        ? material.yieldStrength
                                : input.source == Source::Tensile    ? material.tensileStrength
                                : input.source == Source::Elasticity ? material.youngsModulus
                                                                     : std::optional<double>();
            if (value) {
                values[input.key] = *value;
            }
        }
    }

    void TakeMass() {
        for (const auto& input : now_->inputs) {
            const double kg = input.source == Source::Mass ? host_.mass() : 0.0;
            if (kg > 0.0) {
                values_[now_->id][input.key] = std::clamp(kg, input.least, input.most);
            }
        }
    }

    /// Makes the fields of the calculator.
    void Fill() {
        auto* body = new QWidget;
        auto* rows = new QFormLayout(body);
        rows->setContentsMargins(0, 0, 4, 0);
        rows->setRowWrapPolicy(QFormLayout::WrapLongRows); // A tablet's larger text would push the fields out at the right.
        form_ = rows;
        fields_.clear();
        bool hasMaterial = false;
        for (const auto& input : now_->inputs) {
            hasMaterial = hasMaterial || input.source == Source::Yield || input.source == Source::Tensile || input.source == Source::Elasticity;
            const double value = values_[now_->id][input.key];
            QWidget* field = nullptr;
            if (!input.choices.empty()) {
                auto* choice = new QComboBox(body);
                for (const auto& text : input.choices) {
                    choice->addItem(Tr(text.c_str()));
                }
                choice->setCurrentIndex(static_cast<int>(value));
                choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                choice->setMinimumContentsLength(14);
                connect(choice, &QComboBox::currentIndexChanged, this, [this, key = input.key](int now) { Change(key, now); });
                field = choice;
            } else {
                auto* box = new ValueBox(host_.evaluate, body);
                const bool isLength = input.unit == "mm";
                box->setDecimals(6);
                if (isLength) {
                    box->ShowAsLength(host_.unit);
                }
                box->setRange(input.least, input.most);
                box->setValue(value);
                if (!isLength && !input.unit.empty()) {
                    box->setSuffix(QLatin1Char(' ') + QString::fromStdString(input.unit));
                }
                connect(box, &QDoubleSpinBox::valueChanged, this, [this, key = input.key](double now) { Change(key, now); });
                field = box;
            }
            field->setObjectName(QString::fromStdString(input.key));
            field->setToolTip(Tr(input.tip.c_str()));
            rows->addRow(Tr(input.label.c_str()) + QLatin1Char(':'), field);
            if (!input.tip.empty()) {
                rows->labelForField(field)->setToolTip(Tr(input.tip.c_str()));
            }
            fields_.emplace_back(&input, field);
        }
        if (auto* old = scroll_->takeWidget()) {
            old->hide();
            old->deleteLater(); // One of its fields may have caused this.
        }
        scroll_->setWidget(body);
        scroll_->updateGeometry();
        materialRow_->setVisible(hasMaterial);
        Update();
    }

    void Change(const std::string& key, double value) {
        values_[now_->id][key] = value;
        Update();
    }

    void Update() {
        const auto& values = values_[now_->id];
        for (const auto& [input, field] : fields_) {
            form_->setRowVisible(field, calculators::Counts(*input, values));
        }
        const auto answer = calculators::Calculate(*now_, values);
        const int selected = results_->currentRow();
        results_->setRowCount(0);
        findChild<QPushButton*>(QStringLiteral("copyReport"))->setEnabled(static_cast<bool>(answer));
        const auto& theme = CurrentTheme();
        notes_->setStyleSheet(answer ? QString() : QStringLiteral("color: %1;").arg(theme.error.name()));
        if (!answer) {
            notes_->setText(Tr(answer.error.c_str()));
            UpdateSave();
            return;
        }
        results_->setRowCount(static_cast<int>(answer.value.outputs.size()));
        int row = 0;
        for (const auto& output : answer.value.outputs) {
            auto* label = new QTableWidgetItem(Tr(output.label.c_str()));
            const QString text = !output.text.empty()  ? Tr(output.text.c_str())
                                 : output.unit == "mm" ? viewport::LengthText(output.value, host_.unit)
                                                       : NumberText(output.value) + (output.unit.empty() ? QString() : QLatin1Char(' ') + QString::fromStdString(output.unit));
            auto* value = new QTableWidgetItem(text);
            value->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (output.text.empty()) {
                value->setData(kRoleValue, output.value);
            }
            auto* verdict = new QTableWidgetItem(output.verdict == Verdict::Good  ? Tr("OK")
                                                 : output.verdict == Verdict::Bad ? Tr("Not OK")
                                                                                  : QString());
            if (output.verdict == Verdict::Bad) {
                for (auto* item : {label, value, verdict}) {
                    item->setForeground(theme.error);
                }
            }
            results_->setItem(row, 0, label);
            results_->setItem(row, 1, value);
            results_->setItem(row, 2, verdict);
            ++row;
        }
        int height = results_->horizontalHeader()->sizeHint().height() + 2 * results_->frameWidth();
        for (int i = 0; i < std::min(row, kLeastResults); ++i) {
            height += results_->rowHeight(i);
        }
        results_->setMinimumHeight(height);
        if (selected >= 0 && selected < row) {
            results_->setCurrentCell(selected, 0);
        }
        QStringList notes;
        for (const auto& note : answer.value.notes) {
            notes << Tr(note.c_str());
        }
        notes_->setText(notes.join(QLatin1Char('\n')));
        UpdateSave();
    }

    [[nodiscard]] QString NumberText(double value) const {
        const double size = std::abs(value);
        const int digits = size >= 1000.0 ? 0 : size >= 100.0 ? 1 : size >= 10.0 ? 2 : size >= 0.01 ? 3 : 6;
        QString text = locale().toString(value, 'f', digits);
        while (digits > 0 && text.endsWith(QLatin1Char('0'))) {
            text.chop(1);
        }
        if (text.endsWith(locale().decimalPoint())) {
            text.chop(locale().decimalPoint().size());
        }
        return text;
    }

    [[nodiscard]] std::optional<double> SelectedResult() const {
        const auto* item = results_->currentRow() < 0 ? nullptr : results_->item(results_->currentRow(), 1);
        const auto value = item ? item->data(kRoleValue) : QVariant();
        return value.isValid() ? std::optional(value.toDouble()) : std::nullopt;
    }

    void UpdateSave() { save_->setEnabled(SelectedResult() && !name_->text().trimmed().isEmpty()); }

    void Save() {
        if (const auto value = SelectedResult()) {
            host_.saveParameter(name_->text().trimmed().toStdString(), *value);
        }
    }

    CalculatorHost host_;
    const Calculator* now_ = nullptr;
    std::map<std::string, calculators::Values> values_; // Of each calculator, while the window is open
    std::vector<std::pair<const Input*, QWidget*>> fields_;
    QListWidget* list_ = nullptr;
    QLabel* about_ = nullptr;
    QWidget* materialRow_ = nullptr;
    QComboBox* material_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QFormLayout* form_ = nullptr;
    QTableWidget* results_ = nullptr;
    QLabel* notes_ = nullptr;
    QTextEdit* formulas_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* save_ = nullptr;
};

} // namespace

void DesktopWorkspace::OnShowCalculators(const QString& id) {
    if (auto* open = dynamic_cast<CalculatorWindow*>(findChild<QDialog*>(QStringLiteral("calculatorWindow")))) {
        open->Choose(id);
        open->show();
        open->raise();
        open->activateWindow();
        return;
    }
    CalculatorHost host;
    host.evaluate = FormulaEvaluator();
    host.unit = document::UnitOf(session_);
    host.byTouch = byTouch_;
    host.material = [this](const QString& name) {
        if (!name.isEmpty()) {
            return MaterialNamed(name.toStdString());
        }
        return selection_.bodyId.empty() ? activeMaterial_ : MaterialOfBody(selection_.bodyId);
    };
    host.faceDiameter = [this]() {
        if (selection_.kind != viewport::SelectionKind::Face) {
            return 0.0;
        }
        const auto shape = session_.GetBodyShape(selection_.bodyId);
        const auto index = session_.ResolveFaceIndex(selection_.bodyId, selection_.subId);
        if (!shape || !index) {
            return 0.0;
        }
        const auto cylinder = kernel::DescribeCylinderFace(shape.value, *index);
        return cylinder ? 2.0 * cylinder.value.radius : 0.0;
    };
    host.mass = [this]() {
        std::vector<std::string> all;
        for (const auto& body : session_.ListBodies()) {
            all.push_back(body.id);
        }
        const auto mass = MassOfBodies(all);
        return mass ? mass.value.kg : 0.0;
    };
    host.saveParameter = [this](const std::string& name, double value) {
        return Report(session_.SetGlobalParameter(name, QString::number(value, 'g', 10).toStdString()),
                      tr("Saved the parameter %1.").arg(QString::fromStdString(name)));
    };
    host.tell = [this](const QString& text) { emit StatusMessage(text); };
    std::set<QString> names;
    for (const auto& material : materials::Library()) {
        names.insert(QString::fromStdString(material.name));
    }
    for (const auto& material : OwnMaterials()) {
        names.insert(QString::fromStdString(material.name));
    }
    host.materials = QStringList(names.begin(), names.end());
    auto* window = new CalculatorWindow(std::move(host), this);
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::SelectionChanged, window, [window]() { window->TakeFace(); });
    }
    window->Choose(id);
    window->show();
}

} // namespace spark3d::ui::desktop
