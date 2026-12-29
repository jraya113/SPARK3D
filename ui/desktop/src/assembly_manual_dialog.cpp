#include "assembly_manual_dialog.hpp"

#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kPaperKey = "assemblyManual/paper";
constexpr const char* kPerPageKey = "assemblyManual/stepsOnPage";
constexpr const char* kPartsPageKey = "assemblyManual/partsPage";
constexpr const char* kFinishedKey = "assemblyManual/finished";
constexpr const char* kShadedKey = "assemblyManual/shaded";

} // namespace

AssemblyManualDialog::AssemblyManualDialog(const presentation::ManualModel& model, std::vector<presentation::ManualStep> steps,
                                           std::vector<presentation::ManualStep> planned, QWidget* parent)
    : QDialog(parent), steps_(std::move(steps)), planned_(std::move(planned)) {
    setObjectName(QStringLiteral("assemblyManualDialog"));
    setWindowTitle(tr("Assembly Manual"));
    resize(640, 560);
    for (const auto& part : model.parts) {
        for (const auto& body : part.bodies) {
            partOf_[body] = names_.size();
        }
        names_.push_back(QString::fromStdString(part.name));
    }
    auto* layout = new QVBoxLayout(this);
    auto* hint = new QLabel(tr("The parts go together in this order. A step without a title shows only its number and the pictures."), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("manualSteps"));
    list_->setWordWrap(true);
    layout->addWidget(list_, 1);
    title_ = new QLineEdit(this);
    title_->setObjectName(QStringLiteral("stepTitle"));
    title_->setPlaceholderText(tr("None"));
    auto* name = new QFormLayout;
    name->addRow(tr("Title of the step:"), title_);
    layout->addLayout(name);
    layout->addLayout(MakeStepButtons());
    layout->addLayout(MakeLook());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto* save = buttons->addButton(tr("Save PDF..."), QDialogButtonBox::AcceptRole);
    save->setObjectName(QStringLiteral("saveManual"));
    connect(buttons, &QDialogButtonBox::accepted, this, &AssemblyManualDialog::Accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    connect(list_, &QListWidget::currentRowChanged, this, &AssemblyManualDialog::ShowSelected);
    connect(title_, &QLineEdit::textEdited, this, &AssemblyManualDialog::Rename);
    ShowSteps(0);
}

QLayout* AssemblyManualDialog::MakeStepButtons() {
    auto* row = new QHBoxLayout;
    const auto add = [&](const QString& name, const QString& text, const QString& tip, auto call) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(name);
        button->setToolTip(tip);
        button->setAutoDefault(false); // Enter in the title must not press it.
        connect(button, &QPushButton::clicked, this, call);
        row->addWidget(button);
        return button;
    };
    up_ = add(QStringLiteral("stepUp"), tr("Earlier"), tr("Moves the step up"), [this]() { Move(-1); });
    down_ = add(QStringLiteral("stepDown"), tr("Later"), tr("Moves the step down"), [this]() { Move(1); });
    join_ = add(QStringLiteral("joinSteps"), tr("Join with Previous"), tr("Makes one step of this one and the one above it"), [this]() { JoinWithPrevious(); });
    split_ = add(QStringLiteral("splitStep"), tr("Split"), tr("Gives each kind of part a step of its own"), [this]() { Split(); });
    add(QStringLiteral("suggestSteps"), tr("Suggest Again"), tr("Drops your changes to the steps"), [this]() {
        steps_ = planned_;
        ShowSteps(0);
    });
    row->addStretch();
    return row;
}

QLayout* AssemblyManualDialog::MakeLook() {
    const auto settings = Settings();
    const bool usesLetter = QLocale().measurementSystem() == QLocale::ImperialUSSystem;
    auto* form = new QFormLayout;
    paper_ = new QComboBox(this);
    paper_->setObjectName(QStringLiteral("manualPaper"));
    paper_->addItem(tr("A4"), QStringLiteral("A4"));
    paper_->addItem(tr("Letter"), QStringLiteral("Letter"));
    paper_->setCurrentIndex(std::max(0, paper_->findData(settings.value(QLatin1String(kPaperKey), usesLetter ? QStringLiteral("Letter") : QStringLiteral("A4")))));
    form->addRow(tr("Paper:"), paper_);
    perPage_ = new QComboBox(this);
    perPage_->setObjectName(QStringLiteral("stepsOnPage"));
    for (const int count : {1, 2, 4, 6}) {
        perPage_->addItem(QString::number(count), count);
    }
    perPage_->setCurrentIndex(std::max(0, perPage_->findData(settings.value(QLatin1String(kPerPageKey), 2).toInt())));
    form->addRow(tr("Steps on a page:"), perPage_);
    const auto check = [&](const QString& name, const QString& text, const char* key) {
        auto* box = new QCheckBox(text, this);
        box->setObjectName(name);
        box->setChecked(settings.value(QLatin1String(key), true).toBool());
        form->addRow(QString(), box);
        return box;
    };
    partsPage_ = check(QStringLiteral("partsPage"), tr("Begin with a page of all parts"), kPartsPageKey);
    finished_ = check(QStringLiteral("finishedPicture"), tr("End with a picture of the finished assembly"), kFinishedKey);
    shaded_ = check(QStringLiteral("shadedPictures"), tr("Shaded pictures"), kShadedKey);
    return form;
}

presentation::ManualLayout AssemblyManualDialog::Layout() const {
    presentation::ManualLayout out;
    if (paper_->currentData().toString() == QStringLiteral("Letter")) {
        out.width = 215.9;
        out.height = 279.4;
    }
    out.stepsOnPage = perPage_->currentData().toInt();
    out.partsPage = partsPage_->isChecked();
    out.finished = finished_->isChecked();
    out.shaded = shaded_->isChecked();
    out.partsTitle = tr("Parts").toStdString();
    out.finishedTitle = tr("Finished").toStdString();
    return out;
}

void AssemblyManualDialog::Accept() {
    auto settings = Settings();
    settings.setValue(QLatin1String(kPaperKey), paper_->currentData());
    settings.setValue(QLatin1String(kPerPageKey), perPage_->currentData());
    settings.setValue(QLatin1String(kPartsPageKey), partsPage_->isChecked());
    settings.setValue(QLatin1String(kFinishedKey), finished_->isChecked());
    settings.setValue(QLatin1String(kShadedKey), shaded_->isChecked());
    accept();
}

int AssemblyManualDialog::Selected() const { return list_->currentRow(); }

std::map<std::size_t, std::vector<std::string>> AssemblyManualDialog::ByPart(const presentation::ManualStep& step) const {
    std::map<std::size_t, std::vector<std::string>> parts;
    for (const auto& body : step.bodies) {
        const auto part = partOf_.find(body);
        parts[part == partOf_.end() ? names_.size() : part->second].push_back(body);
    }
    return parts;
}

QString AssemblyManualDialog::PartsOf(const presentation::ManualStep& step) const {
    QStringList parts;
    for (const auto& [part, bodies] : ByPart(step)) {
        const QString name = part < names_.size() ? names_[part] : tr("Other bodies");
        parts << (bodies.size() > 1 ? tr("%1x %2").arg(bodies.size()).arg(name) : name);
    }
    return parts.join(QStringLiteral(", "));
}

QString AssemblyManualDialog::RowText(std::size_t step) const {
    const auto& shown = steps_[step];
    const QString title = QString::fromStdString(shown.title);
    return QStringLiteral("%1. %2").arg(QString::number(step + 1), title.isEmpty() ? PartsOf(shown) : title + QStringLiteral(" (") + PartsOf(shown) + QStringLiteral(")"));
}

void AssemblyManualDialog::ShowSteps(int selected) {
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            list_->addItem(RowText(i));
        }
        list_->setCurrentRow(selected);
    }
    ShowSelected();
}

void AssemblyManualDialog::ShowSelected() {
    const int row = Selected();
    const bool isStep = row >= 0;
    title_->setEnabled(isStep);
    title_->setText(isStep ? QString::fromStdString(steps_[static_cast<std::size_t>(row)].title) : QString());
    up_->setEnabled(row > 0);
    join_->setEnabled(row > 0);
    down_->setEnabled(isStep && row + 1 < list_->count());
    split_->setEnabled(isStep && ByPart(steps_[static_cast<std::size_t>(row)]).size() > 1);
}

void AssemblyManualDialog::Rename(const QString& title) {
    if (const int row = Selected(); row >= 0) {
        const auto step = static_cast<std::size_t>(row);
        steps_[step].title = title.trimmed().toStdString();
        list_->item(row)->setText(RowText(step));
    }
}

void AssemblyManualDialog::Move(int by) {
    const int row = Selected();
    std::swap(steps_[static_cast<std::size_t>(row)], steps_[static_cast<std::size_t>(row + by)]);
    ShowSteps(row + by);
}

void AssemblyManualDialog::JoinWithPrevious() {
    const int row = Selected();
    const auto at = steps_.begin() + row;
    auto& previous = *(at - 1);
    previous.bodies.insert(previous.bodies.end(), at->bodies.begin(), at->bodies.end());
    if (previous.title.empty()) {
        previous.title = at->title;
    }
    steps_.erase(at);
    ShowSteps(row - 1);
}

void AssemblyManualDialog::Split() {
    const int row = Selected();
    const auto step = steps_[static_cast<std::size_t>(row)];
    std::vector<presentation::ManualStep> parts;
    for (auto& [part, bodies] : ByPart(step)) {
        parts.push_back({parts.empty() ? step.title : std::string(), std::move(bodies)});
    }
    const auto at = steps_.erase(steps_.begin() + row);
    steps_.insert(at, parts.begin(), parts.end());
    ShowSteps(row);
}

} // namespace spark3d::ui::desktop
