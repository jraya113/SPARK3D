// The panel that works out how far a distance may be off.
#include "annotation_commands.hpp"

#include "annotation_model.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/mbd/stack_up.hpp"
#include "stack_up_chart.hpp"

#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using document::LengthUnit;
using mbd::StackResult;
using mbd::StackUp;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

QString Number(double value, int decimals = 3) {
    QString text = QString::number(value, 'f', decimals);
    if (text.toDouble() == 0.0) {
        text.remove(QLatin1Char('-'));
    }
    return text;
}

/// A length without its unit, which another part of the line names.
QString Size(double mm, LengthUnit unit) {
    return Number(mm / document::MillimetersIn(unit), unit == LengthUnit::Inch ? 4 : 3);
}

/// Nothing for an empty line. `isGood` turns false for a text that is no number.
std::optional<double> Read(const QLineEdit* line, LengthUnit unit, bool& isGood) {
    const QString text = line->text().trimmed().replace(QLatin1Char(','), QLatin1Char('.'));
    if (text.isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    const double value = text.toDouble(&ok) * document::MillimetersIn(unit);
    isGood = isGood && ok && std::isfinite(value);
    return ok && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

QString ResultText(const StackUp& stack, const StackResult& result, LengthUnit unit) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    if (!result.problem.empty()) {
        return QString::fromStdString(result.problem) + QStringLiteral(".");
    }
    const bool isAsked = stack.lowest || stack.highest;
    const auto range = [&](const QString& name, double low, double high, std::optional<bool> fits) {
        QString line = tr("%1: %2 to %3").arg(name, Size(low, unit), Size(high, unit));
        if (isAsked && fits) {
            line += QStringLiteral(" ") + (*fits ? tr("(fits)") : tr("(does not fit)"));
        }
        return line;
    };
    QStringList lines{tr("Nominal: %1 %2").arg(Size(result.nominal, unit), QLatin1String(document::SymbolOf(unit))),
                      range(tr("Worst case"), result.lowest, result.highest, result.fitsWorst),
                      range(tr("Statistical, 99.73 %"), result.statisticalLowest, result.statisticalHighest, result.fitsStatistical),
                      range(tr("Simulated, 99.73 %"), result.simulatedLowest, result.simulatedHighest, std::nullopt)};
    if (result.rejected) {
        lines << tr("Outside the limits: about %1 of a million").arg(QLocale::c().toString(std::llround(1.0e6 * *result.rejected)));
    }
    if (result.cpk) {
        lines << (result.cp ? tr("Cp %1, Cpk %2").arg(Number(*result.cp, 2), Number(*result.cpk, 2)) : tr("Cpk %1").arg(Number(*result.cpk, 2)));
    }
    if (!result.fitsWorst) {
        if (std::abs(result.shift) > 5.0e-4) {
            lines << tr("The middle is off: a nominal distance of %1 %2 would be best.")
                         .arg(Size(result.nominal + result.shift, unit), QLatin1String(document::SymbolOf(unit)));
        }
        if (result.scale && *result.scale < 1.0) {
            lines << tr("To fit in the worst case too, all tolerances have to be %1 % of now.").arg(static_cast<int>(100.0 * *result.scale));
        }
    }
    for (const auto& note : result.notes) {
        lines << QString::fromStdString(note);
    }
    return lines.join(QLatin1Char('\n'));
}

QString StepText(const mbd::Contributor& step, LengthUnit unit) {
    const QString name = QString::fromStdString(step.name).simplified();
    if (step.kind == mbd::Contributor::Kind::Contact) {
        return name;
    }
    if (step.open) {
        return DesktopWorkspace::tr("%1: no tolerance").arg(name);
    }
    if (step.limits.Width() <= 0.0) {
        return name;
    }
    const double half = 0.5 * step.limits.Width();
    return DesktopWorkspace::tr("%1: ±%2, %3 % of the spread").arg(name, Size(half, unit)).arg(std::lround(100.0 * step.statisticalShare));
}

} // namespace

/// The panel for the tolerances that add up
class StackUpPanel {
public:
    StackUpPanel(AnnotationCommands& workspace, typename std::remove_reference<mbd::StackUpSet&>::type& set,
                 const mbd::StackModel& model)
        : workspace_(workspace), set_(set), model_(model) {}

    void Run();

private:
    void BuildInputs();
    void BuildOutputs();
    const mbd::Contributor* Chosen();
    void ShowTrial();
    void Update();
    void Load();
    void ConnectInputs();
    void OnStepsCurrentRowChanged();
    void OnSave();

    AnnotationCommands& workspace_;
    typename std::remove_reference<mbd::StackUpSet&>::type& set_;
    const mbd::StackModel& model_;
    document::LengthUnit unit_{};
    double scale_ = 0.0;
    ParameterDialog panel_{AnnotationCommands::tr("Tolerance Stack-up"), &workspace_.workspace_};
    PickField* field_ = nullptr;
    QComboBox* which_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* lowest_ = nullptr;
    QLineEdit* highest_ = nullptr;
    QComboBox* spread_ = nullptr;
    ValueBox* capability_ = nullptr;
    QLabel* note_ = nullptr;
    StackUpChart* chart_ = nullptr;
    QListWidget* steps_ = nullptr;
    QLineEdit* trial_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    StackUp now_;
    StackResult result_;
    bool isLoading_ = false;
    bool isGood_ = true;
    bool isRemoved_ = false;
};

void StackUpPanel::Run() {
    BuildInputs();

    BuildOutputs();

    ConnectInputs();
    Load();
    const bool accepted = panel_.Run();
    workspace_.workspace_.ResetPicking();
    workspace_.RefreshAnnotations();
    if (isRemoved_) {
        std::erase_if(set_.items, [&](const auto& item) { return item.id == now_.id; });
        workspace_.workspace_.Report(workspace_.workspace_.session_.SetRecord(
                                         mbd::kStackUpsRecord, set_.items.empty() ? std::string() : mbd::Serialize(set_)),
                                     AnnotationCommands::tr("Deleted the stack-up."));
    } else if (accepted) {
        const auto old = std::find_if(set_.items.begin(), set_.items.end(), [&](const auto& item) { return item.id == now_.id; });
        if (old != set_.items.end()) {
            *old = now_;
        } else {
            now_.id = set_.nextId++;
            set_.items.push_back(now_);
        }
        workspace_.workspace_.Report(workspace_.workspace_.session_.SetRecord(mbd::kStackUpsRecord, mbd::Serialize(set_)),
                                     AnnotationCommands::tr("%1: %2 to %3 %4 in the worst case")
                                         .arg(QString::fromStdString(now_.name), Size(result_.lowest, unit_), Size(result_.highest, unit_),
                                              QLatin1String(document::SymbolOf(unit_))));
    }
}

void StackUpPanel::BuildInputs() {
    unit_ = workspace_.workspace_.Unit();
    scale_ = document::MillimetersIn(unit_);
    PickField wanted;
    wanted.request = AnnotationCommands::tr("Select the two faces, holes or edges that the distance is between");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
    wanted.many = wanted.manyBodies = wanted.mixed = true;
    field_ = panel_.AddPickField(QStringLiteral("items"), AnnotationCommands::tr("Between:"), wanted);
    QStringList names{AnnotationCommands::tr("New stack-up")};
    for (const auto& item : set_.items) {
        names << QString::fromStdString(item.name);
    }
    which_ = panel_.AddChoice(QStringLiteral("stack"), AnnotationCommands::tr("Stack-up:"), names);
    panel_.SetShown(which_, !set_.items.empty());
    name_ = panel_.AddText(QStringLiteral("name"), AnnotationCommands::tr("Name:"), {});
    lowest_ = panel_.AddText(QStringLiteral("lowest"), AnnotationCommands::tr("At least (%1):").arg(QLatin1String(document::SymbolOf(unit_))), {});
    highest_ = panel_.AddText(QStringLiteral("highest"), AnnotationCommands::tr("At most (%1):").arg(QLatin1String(document::SymbolOf(unit_))), {});
    for (auto* line : {lowest_, highest_}) {
        line->setPlaceholderText(AnnotationCommands::tr("Any"));
    }
    spread_ = panel_.AddChoice(QStringLiteral("spread"), AnnotationCommands::tr("Spread of the sizes:"),
                               {AnnotationCommands::tr("Most near the middle (normal)"), AnnotationCommands::tr("Triangle"),
                                AnnotationCommands::tr("All equally often")});
    capability_ = panel_.AddNumber(QStringLiteral("capability"), AnnotationCommands::tr("Cp of the sizes:"), {}, 1.0, 0.1, 10.0, 2);
}

void StackUpPanel::BuildOutputs() {
    panel_.SetSection(ParameterDialog::Section::Output);
    note_ = panel_.AddNote(QStringLiteral("stackResult"));
    chart_ = new StackUpChart(&panel_);
    panel_.AddWidget(chart_);
    steps_ = panel_.AddList(QStringLiteral("steps"), AnnotationCommands::tr("Click a step to see it on the model:"), false);
    steps_->setWordWrap(true);
    steps_->setFixedHeight(130);
    trial_ = panel_.AddText(QStringLiteral("try"), AnnotationCommands::tr("Try ±:"), {});
    trial_->setPlaceholderText(AnnotationCommands::tr("As on the model"));
    auto* buttons = new QWidget(&panel_);
    auto* row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    saveButton_ = new QPushButton(AnnotationCommands::tr("Save Report..."), buttons);
    saveButton_->setObjectName(QStringLiteral("saveStackUp"));
    removeButton_ = new QPushButton(AnnotationCommands::tr("Delete"), buttons);
    removeButton_->setObjectName(QStringLiteral("deleteStackUp"));
    for (auto* button : {saveButton_, removeButton_}) {
        button->setAutoDefault(false);
        row->addWidget(button);
    }
    panel_.AddWidget(buttons);
}

const mbd::Contributor* StackUpPanel::Chosen() {
    const int at = steps_->currentRow();
    return at >= 0 && at < static_cast<int>(result_.chain.size()) ? &result_.chain[static_cast<std::size_t>(at)] : nullptr;
}

void StackUpPanel::ShowTrial() {
    const auto* step = Chosen();
    const bool can = step && step->kind != mbd::Contributor::Kind::Contact;
    const QSignalBlocker quiet(trial_);
    const auto tried = can ? now_.tried.find(step->key) : now_.tried.end();
    trial_->setText(tried == now_.tried.end() ? QString() : QString::number(tried->second / scale_));
    trial_->setEnabled(can);
}

void StackUpPanel::Update() {
    if (isLoading_) {
        return;
    }
    if (field_->items.size() > 2) {
        // The oldest makes room for the newest.
        const std::vector<SelectionInfo> newest(field_->items.end() - 2, field_->items.end());
        if (workspace_.workspace_.viewport_) {
            workspace_.workspace_.viewport_->SetSelectedItems(newest);
            return; // Comes back here
        }
        panel_.SetItems(field_, newest);
    }
    const auto reference = [&](std::size_t at) {
        return at < field_->items.size() ? mbd::Reference{field_->items[at].bodyId, field_->items[at].subId,
                                                          field_->items[at].kind == SelectionKind::Edge}
                                         : mbd::Reference{};
    };
    const auto from = reference(0);
    const auto to = reference(1);
    if (from != now_.from || to != now_.to) {
        now_.from = from;
        now_.to = to;
        now_.tried.clear();
    }
    isGood_ = true;
    now_.name = name_->text().trimmed().toStdString();
    now_.lowest = Read(lowest_, unit_, isGood_);
    now_.highest = Read(highest_, unit_, isGood_);
    now_.spread = static_cast<mbd::Spread>(spread_->currentIndex());
    now_.capability = capability_->value();
    if (const auto* step = Chosen(); step && trial_->isEnabled()) {
        if (const auto value = Read(trial_, unit_, isGood_)) {
            now_.tried[step->key] = std::abs(*value);
        } else {
            now_.tried.erase(step->key);
        }
    }
    result_ = model_.Solve(now_);
    const bool has = result_.problem.empty();
    note_->setText(field_->items.size() < 2
                       ? AnnotationCommands::tr("Pick two faces, holes or edges to see how far their distance can be off.")
                       : ResultText(now_, result_, unit_));
    chart_->Show(result_, now_.lowest, now_.highest, unit_);
    {
        const QSignalBlocker quiet(steps_);
        const int before = steps_->currentRow();
        const bool isSame = steps_->count() == static_cast<int>(result_.chain.size());
        if (!isSame) {
            steps_->clear();
        }
        for (int i = 0; i < static_cast<int>(result_.chain.size()); ++i) {
            const QString text = StepText(result_.chain[static_cast<std::size_t>(i)], unit_);
            if (isSame) {
                steps_->item(i)->setText(text);
            } else {
                steps_->addItem(text);
            }
        }
        steps_->setCurrentRow(isSame ? before : -1);
    }
    if (!trial_->hasFocus()) {
        ShowTrial();
    }
    for (QWidget* part : std::initializer_list<QWidget*>{steps_, trial_, chart_}) {
        panel_.SetShown(part, has && (part != chart_ || !result_.histogram.empty()));
    }
    saveButton_->setEnabled(has);
}

void StackUpPanel::Load() {
    const int at = which_->currentIndex() - 1;
    now_ = at < 0 ? StackUp{} : set_.items[static_cast<std::size_t>(at)];
    isLoading_ = true;
    name_->setText(at < 0 ? AnnotationCommands::tr("Stack-up %1").arg(set_.nextId) : QString::fromStdString(now_.name));
    lowest_->setText(now_.lowest ? QString::number(*now_.lowest / scale_, 'g', 10) : QString());
    highest_->setText(now_.highest ? QString::number(*now_.highest / scale_, 'g', 10) : QString());
    spread_->setCurrentIndex(static_cast<int>(now_.spread));
    capability_->setValue(now_.capability);
    steps_->clear();
    std::vector<SelectionInfo> items;
    if (at < 0) {
        for (const auto& each : workspace_.workspace_.selectedItems_) {
            if (each.kind == SelectionKind::Face || each.kind == SelectionKind::Edge) {
                items.push_back(each);
            }
        }
        if (items.size() > 2) {
            items.erase(items.begin(), items.end() - 2);
        }
    } else {
        for (const auto& reference : {now_.from, now_.to}) {
            if (auto each = workspace_.ItemOf(reference); each.kind != SelectionKind::None) {
                items.push_back(std::move(each));
            }
        }
    }
    panel_.SetItems(field_, items);
    panel_.Activate(field_);
    removeButton_->setEnabled(at >= 0);
    isLoading_ = false;
    ShowTrial();
    Update();
}

void StackUpPanel::ConnectInputs() {
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_,
                     [this]() { workspace_.workspace_.ShowPickField(*panel_.ActiveField()); });
    QObject::connect(which_, &QComboBox::currentIndexChanged, &panel_, [this]() { Load(); });
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Update(); });
    QObject::connect(steps_, &QListWidget::currentRowChanged, &panel_, [this] { OnStepsCurrentRowChanged(); });
    QObject::connect(saveButton_, &QPushButton::clicked, &panel_, [this] { OnSave(); });
    QObject::connect(removeButton_, &QPushButton::clicked, &panel_, [&]() {
        isRemoved_ = true;
        panel_.reject();
    });
    panel_.SetCheck([&]() {
        Update();
        if (field_->items.size() < 2) {
            return AnnotationCommands::tr("Pick two faces, holes or edges.");
        }
        if (!isGood_) {
            return AnnotationCommands::tr("One of the limits or tolerances is not a number.");
        }
        if (now_.name.empty()) {
            return AnnotationCommands::tr("Give it a name first.");
        }
        if (!result_.problem.empty()) {
            return QString::fromStdString(result_.problem) + QStringLiteral(".");
        }
        return now_.lowest && now_.highest && *now_.lowest > *now_.highest
                   ? AnnotationCommands::tr("The lower limit must not be above the upper one.")
                   : QString();
    });
}

void StackUpPanel::OnStepsCurrentRowChanged() {
    ShowTrial();
    const auto* step = Chosen();
    if (!step) {
        return;
    }
    const auto on = step->on;
    const int annotation = step->annotation;
    panel_.Activate(nullptr); // Showing the step must not change what was picked.
    if (annotation != 0) {
        workspace_.SelectAnnotation(annotation);
    } else if (workspace_.workspace_.viewport_) {
        std::vector<SelectionInfo> items;
        for (const auto& reference : on) {
            items.push_back(workspace_.ItemOf(reference));
        }
        workspace_.workspace_.viewport_->SetSelectedItems(items);
    }
}

void StackUpPanel::OnSave() {
    QString path = files::SaveFileName(&panel_, AnnotationCommands::tr("Save Report"), name_->text() + QStringLiteral(".csv"),
                                       AnnotationCommands::tr("Tables (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    const QByteArray text = "\xEF\xBB\xBF" + QByteArray::fromStdString(mbd::ReportCsv(
                                                 now_, result_, unit_)); // Excel needs the mark at the start for ± and Ø.
    if (const auto written = WritePickedText(path, text); !written) {
        panel_.SetMessage(AnnotationCommands::tr("The report could not be saved: %1").arg(QString::fromStdString(written.error)));
    }
}

void AnnotationCommands::OnStackUp() {
    if (!MayAnnotate()) {
        return;
    }
    auto stored = mbd::ParseStackUps(workspace_.session_.Record(mbd::kStackUpsRecord));
    if (!stored) {
        workspace_.Refuse(tr("The stack-ups of this document cannot be read: %1").arg(QString::fromStdString(stored.error)));
        return;
    }
    auto set = std::move(stored.value);
    const auto annotations = annotations_; // Stays while the panel is open.
    const mbd::StackModel model(workspace_.session_, annotations->part, annotations->set);
    StackUpPanel(*this, set, model).Run();
}

} // namespace spark3d::ui::desktop
