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

    const auto unit = workspace_.Unit();
    const double scale = document::MillimetersIn(unit);
    ParameterDialog panel(tr("Tolerance Stack-up"), &workspace_);
    PickField wanted;
    wanted.request = tr("Select the two faces, holes or edges that the distance is between");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
    wanted.many = wanted.manyBodies = wanted.mixed = true;
    auto* field = panel.AddPickField(QStringLiteral("items"), tr("Between:"), wanted);
    QStringList names{tr("New stack-up")};
    for (const auto& item : set.items) {
        names << QString::fromStdString(item.name);
    }
    auto* which = panel.AddChoice(QStringLiteral("stack"), tr("Stack-up:"), names);
    panel.SetShown(which, !set.items.empty());
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), {});
    auto* lowest = panel.AddText(QStringLiteral("lowest"), tr("At least (%1):").arg(QLatin1String(document::SymbolOf(unit))), {});
    auto* highest = panel.AddText(QStringLiteral("highest"), tr("At most (%1):").arg(QLatin1String(document::SymbolOf(unit))), {});
    for (auto* line : {lowest, highest}) {
        line->setPlaceholderText(tr("Any"));
    }
    auto* spread = panel.AddChoice(QStringLiteral("spread"), tr("Spread of the sizes:"), {tr("Most near the middle (normal)"), tr("Triangle"), tr("All equally often")});
    auto* capability = panel.AddNumber(QStringLiteral("capability"), tr("Cp of the sizes:"), {}, 1.0, 0.1, 10.0, 2);

    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("stackResult"));
    auto* chart = new StackUpChart(&panel);
    panel.AddWidget(chart);
    auto* steps = panel.AddList(QStringLiteral("steps"), tr("Click a step to see it on the model:"), false);
    steps->setWordWrap(true);
    steps->setFixedHeight(130);
    auto* trial = panel.AddText(QStringLiteral("try"), tr("Try ±:"), {});
    trial->setPlaceholderText(tr("As on the model"));
    auto* buttons = new QWidget(&panel);
    auto* row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    auto* save = new QPushButton(tr("Save Report..."), buttons);
    save->setObjectName(QStringLiteral("saveStackUp"));
    auto* remove = new QPushButton(tr("Delete"), buttons);
    remove->setObjectName(QStringLiteral("deleteStackUp"));
    for (auto* button : {save, remove}) {
        button->setAutoDefault(false);
        row->addWidget(button);
    }
    panel.AddWidget(buttons);

    StackUp now;
    StackResult result;
    bool isLoading = false;
    bool isGood = true;
    const auto chosen = [&]() -> const mbd::Contributor* {
        const int at = steps->currentRow();
        return at >= 0 && at < static_cast<int>(result.chain.size()) ? &result.chain[static_cast<std::size_t>(at)] : nullptr;
    };
    const auto showTrial = [&]() {
        const auto* step = chosen();
        const bool can = step && step->kind != mbd::Contributor::Kind::Contact;
        const QSignalBlocker quiet(trial);
        const auto tried = can ? now.tried.find(step->key) : now.tried.end();
        trial->setText(tried == now.tried.end() ? QString() : QString::number(tried->second / scale));
        trial->setEnabled(can);
    };
    const auto update = [&]() {
        if (isLoading) {
            return;
        }
        if (field->items.size() > 2) {
            // The oldest makes room for the newest.
            const std::vector<SelectionInfo> newest(field->items.end() - 2, field->items.end());
            if (workspace_.viewport_) {
                workspace_.viewport_->SetSelectedItems(newest);
                return; // Comes back here
            }
            panel.SetItems(field, newest);
        }
        const auto reference = [&](std::size_t at) {
            return at < field->items.size() ? mbd::Reference{field->items[at].bodyId, field->items[at].subId, field->items[at].kind == SelectionKind::Edge} : mbd::Reference{};
        };
        const auto from = reference(0);
        const auto to = reference(1);
        if (from != now.from || to != now.to) {
            now.from = from;
            now.to = to;
            now.tried.clear();
        }
        isGood = true;
        now.name = name->text().trimmed().toStdString();
        now.lowest = Read(lowest, unit, isGood);
        now.highest = Read(highest, unit, isGood);
        now.spread = static_cast<mbd::Spread>(spread->currentIndex());
        now.capability = capability->value();
        if (const auto* step = chosen(); step && trial->isEnabled()) {
            if (const auto value = Read(trial, unit, isGood)) {
                now.tried[step->key] = std::abs(*value);
            } else {
                now.tried.erase(step->key);
            }
        }
        result = model.Solve(now);
        const bool has = result.problem.empty();
        note->setText(field->items.size() < 2 ? tr("Pick two faces, holes or edges to see how far their distance can be off.") : ResultText(now, result, unit));
        chart->Show(result, now.lowest, now.highest, unit);
        {
            const QSignalBlocker quiet(steps);
            const int before = steps->currentRow();
            const bool isSame = steps->count() == static_cast<int>(result.chain.size());
            if (!isSame) {
                steps->clear();
            }
            for (int i = 0; i < static_cast<int>(result.chain.size()); ++i) {
                const QString text = StepText(result.chain[static_cast<std::size_t>(i)], unit);
                if (isSame) {
                    steps->item(i)->setText(text);
                } else {
                    steps->addItem(text);
                }
            }
            steps->setCurrentRow(isSame ? before : -1);
        }
        if (!trial->hasFocus()) {
            showTrial();
        }
        for (QWidget* part : std::initializer_list<QWidget*>{steps, trial, chart}) {
            panel.SetShown(part, has && (part != chart || !result.histogram.empty()));
        }
        save->setEnabled(has);
    };
    const auto load = [&]() {
        const int at = which->currentIndex() - 1;
        now = at < 0 ? StackUp{} : set.items[static_cast<std::size_t>(at)];
        isLoading = true;
        name->setText(at < 0 ? tr("Stack-up %1").arg(set.nextId) : QString::fromStdString(now.name));
        lowest->setText(now.lowest ? QString::number(*now.lowest / scale, 'g', 10) : QString());
        highest->setText(now.highest ? QString::number(*now.highest / scale, 'g', 10) : QString());
        spread->setCurrentIndex(static_cast<int>(now.spread));
        capability->setValue(now.capability);
        steps->clear();
        std::vector<SelectionInfo> items;
        if (at < 0) {
            for (const auto& each : workspace_.selectedItems_) {
                if (each.kind == SelectionKind::Face || each.kind == SelectionKind::Edge) {
                    items.push_back(each);
                }
            }
            if (items.size() > 2) {
                items.erase(items.begin(), items.end() - 2);
            }
        } else {
            for (const auto& reference : {now.from, now.to}) {
                if (auto each = ItemOf(reference); each.kind != SelectionKind::None) {
                    items.push_back(std::move(each));
                }
            }
        }
        panel.SetItems(field, items);
        panel.Activate(field);
        remove->setEnabled(at >= 0);
        isLoading = false;
        showTrial();
        update();
    };
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    connect(which, &QComboBox::currentIndexChanged, &panel, load);
    connect(&panel, &ParameterDialog::ValueChanged, &panel, update);
    connect(steps, &QListWidget::currentRowChanged, &panel, [&]() {
        showTrial();
        const auto* step = chosen();
        if (!step) {
            return;
        }
        const auto on = step->on;
        const int annotation = step->annotation;
        panel.Activate(nullptr); // Showing the step must not change what was picked.
        if (annotation != 0) {
            SelectAnnotation(annotation);
        } else if (workspace_.viewport_) {
            std::vector<SelectionInfo> items;
            for (const auto& reference : on) {
                items.push_back(ItemOf(reference));
            }
            workspace_.viewport_->SetSelectedItems(items);
        }
    });
    connect(save, &QPushButton::clicked, &panel, [&]() {
        QString path = files::SaveFileName(&panel, tr("Save Report"), name->text() + QStringLiteral(".csv"), tr("Tables (*.csv)"));
        if (path.isEmpty()) {
            return;
        }
        const QByteArray text = "\xEF\xBB\xBF" + QByteArray::fromStdString(mbd::ReportCsv(now, result, unit)); // Excel needs the mark at the start for ± and Ø.
        if (const auto written = WritePickedText(path, text); !written) {
            panel.SetMessage(tr("The report could not be saved: %1").arg(QString::fromStdString(written.error)));
        }
    });
    bool isRemoved = false;
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        isRemoved = true;
        panel.reject();
    });
    panel.SetCheck([&]() {
        update();
        if (field->items.size() < 2) {
            return tr("Pick two faces, holes or edges.");
        }
        if (!isGood) {
            return tr("One of the limits or tolerances is not a number.");
        }
        if (now.name.empty()) {
            return tr("Give it a name first.");
        }
        if (!result.problem.empty()) {
            return QString::fromStdString(result.problem) + QStringLiteral(".");
        }
        return now.lowest && now.highest && *now.lowest > *now.highest ? tr("The lower limit must not be above the upper one.") : QString();
    });
    load();
    const bool accepted = panel.Run();
    workspace_.ResetPicking();
    RefreshAnnotations();
    if (isRemoved) {
        std::erase_if(set.items, [&](const auto& item) { return item.id == now.id; });
        workspace_.Report(workspace_.session_.SetRecord(mbd::kStackUpsRecord, set.items.empty() ? std::string() : mbd::Serialize(set)), tr("Deleted the stack-up."));
    } else if (accepted) {
        const auto old = std::find_if(set.items.begin(), set.items.end(), [&](const auto& item) { return item.id == now.id; });
        if (old != set.items.end()) {
            *old = now;
        } else {
            now.id = set.nextId++;
            set.items.push_back(now);
        }
        workspace_.Report(workspace_.session_.SetRecord(mbd::kStackUpsRecord, mbd::Serialize(set)),
                          tr("%1: %2 to %3 %4 in the worst case")
                              .arg(QString::fromStdString(now.name), Size(result.lowest, unit), Size(result.highest, unit),
                                   QLatin1String(document::SymbolOf(unit))));
    }
}

} // namespace spark3d::ui::desktop
