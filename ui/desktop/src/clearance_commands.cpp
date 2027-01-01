// Checks a whole assembly for parts that overlap or are too close, and finds the way out for a part.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/assembly/clearance.hpp"
#include "spark3d/assembly/removal_path.hpp"
#include "spark3d/document/clearance_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressDialog>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>

namespace spark3d::ui::desktop {

using assembly::ContactSurface;
using assembly::PairState;
using viewport::SelectionKind;

namespace {

constexpr int kFrameMs = 33;
constexpr double kPlaySeconds = 4.0; // For the whole way
constexpr int kSliderSteps = 1000;

/// Asks a progress window that opens when the work takes longer than a moment. False once it was canceled.
std::function<bool(double)> Reporter(QProgressDialog& progress) {
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(700);
    return [&progress](double share) {
        progress.setValue(static_cast<int>(share * progress.maximum()));
        return !progress.wasCanceled();
    };
}

/// The bodies of what is selected, each one once.
std::vector<viewport::SelectionInfo> BodiesOf(const std::vector<viewport::SelectionInfo>& items) {
    std::vector<viewport::SelectionInfo> bodies;
    std::set<std::string> seen;
    for (const auto& item : items) {
        if (!item.bodyId.empty() && seen.insert(item.bodyId).second) {
            bodies.push_back({SelectionKind::Body, item.bodyId, {}, -1, item.bodyId});
        }
    }
    return bodies;
}

} // namespace

void DesktopWorkspace::OnAnalyzeInterference() {
    if (session_.ListBodies().size() < 2) {
        Refuse(tr("Add at least 2 bodies or parts first."));
        return;
    }
    FinishTools();
    LeaveExplodedView();
    // Without this, the check would judge the parts as they were before their files changed.
    QString update;
    const auto features = session_.ListFeatures();
    if (std::any_of(features.begin(), features.end(), [](const auto& f) { return f.component != nullptr; })) {
        const auto before = session_.ContentId();
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const auto result = session_.ReloadComponents(components_);
        QGuiApplication::restoreOverrideCursor();
        if (!result.ok) {
            update = tr("Some parts could not be updated from their files. This checks them as they are here.");
        } else if (session_.ContentId() != before) {
            update = tr("Parts whose files had changed were updated first.");
            static_cast<void>(Report(result, update));
        }
    }
    auto settings = document::ReadClearanceSettings(session_);

    ParameterDialog panel(tr("Interference and Clearance"), this);
    panel.FitWidth();
    PickField wanted;
    wanted.request = tr("All visible parts");
    wanted.kinds = {SelectionKind::Body};
    wanted.many = wanted.manyBodies = wanted.optional = true;
    auto* field = panel.AddPickField(QStringLiteral("parts"), tr("Parts:"), wanted);
    auto* least = panel.AddLength(QStringLiteral("least"), tr("Smallest gap:"), settings.least, 0.0, 1.0e5);
    auto* touching = panel.AddCheck(QStringLiteral("touching"), tr("List parts that touch"), settings.withTouching);
    auto* check = panel.AddButton(QStringLiteral("clearanceCheck"), tr("Check"));
    auto* checkAll = panel.AddButton(QStringLiteral("clearanceCheckAll"), tr("Check All Parts"));
    auto* summary = panel.AddNote(QStringLiteral("clearanceSummary"));
    auto* table = new QTreeWidget(&panel);
    table->setObjectName(QStringLiteral("clearanceTable"));
    table->setHeaderLabels({tr("Part"), tr("With"), tr("Result")});
    table->setRootIsDecorated(false);
    table->setAlternatingRowColors(true);
    table->setMinimumSize(380, 200);
    panel.AddWidget(table);
    auto* ignore = panel.AddButton(QStringLiteral("clearanceIgnore"), tr("Accept This Pair"));
    ignore->setToolTip(tr("Leaves this pair out of this check and later ones, such as a screw in its thread"));
    auto* forget = panel.AddButton(QStringLiteral("clearanceForget"), tr("Check Accepted Pairs Again"));

    assembly::ClearanceReport report;
    std::size_t checked = 0; // Parts
    int threads = 0;         // Screws in their threads
    int meetingWelds = 0;    // Pairs
    const auto size = [this](double mm) { return viewport::LengthText(mm, Unit()); };
    const auto textOf = [&](const assembly::PairCheck& pair) {
        switch (pair.state) {
        case PairState::Overlap:
            return pair.volume > 0.0 ? tr("Overlap of %1").arg(viewport::VolumeText(pair.volume, Unit())) : tr("Overlap");
        case PairState::TooClose: return tr("Gap of %1").arg(size(pair.distance));
        case PairState::Touch: return tr("Touch");
        case PairState::NotChecked: break;
        }
        return tr("Not checked: %1").arg(QString::fromStdString(pair.note));
    };
    const auto show = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        for (const auto& pair : report.pairs) {
            auto* row = new QTreeWidgetItem(table, {NameOfPart(pair.a), NameOfPart(pair.b), textOf(pair)});
            row->setToolTip(2, row->text(2));
        }
        for (int c = 0; c < 2; ++c) {
            table->resizeColumnToContents(c);
            table->setColumnWidth(c, std::min(table->columnWidth(c), 140));
        }
        const auto count = [&](PairState state) {
            return std::count_if(report.pairs.begin(), report.pairs.end(), [&](const auto& pair) { return pair.state == state; });
        };
        const auto overlaps = count(PairState::Overlap);
        const auto close = count(PairState::TooClose);
        const auto unknown = count(PairState::NotChecked);
        QStringList lines{overlaps + close + unknown == 0 ? tr("Nothing is wrong.") : tr("Overlaps: %1. Too close: %2.").arg(overlaps).arg(close)};
        if (unknown > 0) {
            lines << tr("Not checked: %1.").arg(unknown);
        }
        if (const auto all = session_.ListBodies().size(); checked < all) {
            lines.prepend(tr("Checked only %1 of %2 parts.").arg(checked).arg(all));
        }
        checkAll->setEnabled(!field->items.empty());
        if (!update.isEmpty()) {
            lines << update;
        }
        if (report.wasStopped) {
            lines << tr("The check was stopped before the end.");
        }
        if (threads > 0) {
            lines << tr("Screws in their threads, which is right: %1.").arg(threads);
        }
        if (meetingWelds > 0) {
            lines << tr("Welds that run into each other, which is right: %1.").arg(meetingWelds);
        }
        if (!settings.ignored.empty()) {
            lines << tr("Accepted pairs: %1.").arg(settings.ignored.size());
        }
        summary->setText(lines.join(QLatin1Char('\n')));
        ignore->setEnabled(false);
        forget->setEnabled(!settings.ignored.empty());
        if (viewport_) {
            viewport_->ShowPreview({});
        }
    };
    const auto run = [&]() {
        std::set<std::string> chosen;
        for (const auto& item : field->items) {
            chosen.insert(item.bodyId);
        }
        std::vector<assembly::CheckedPart> parts;
        for (const auto& body : session_.ListBodies()) {
            if (chosen.empty() ? !hiddenBodies_.contains(body.id) : chosen.contains(body.id)) {
                if (const auto shape = session_.GetBodyShape(body.id)) {
                    parts.push_back({body.id, shape.value});
                }
            }
        }
        checked = parts.size();
        settings.least = least->value();
        settings.withTouching = touching->isChecked();
        QProgressDialog progress(tr("Checking %1 parts…").arg(parts.size()), tr("Cancel"), 0, 1000, &panel);
        report = assembly::CheckClearances(parts, {settings.least, settings.withTouching, settings.ignored}, Reporter(progress));
        threads = document::LeaveOutThreads(report, session_);
        meetingWelds = document::LeaveOutMeetingWelds(report, session_);
        show();
    };
    connect(check, &QPushButton::clicked, &panel, run);
    connect(checkAll, &QPushButton::clicked, &panel, [&]() {
        panel.SetItems(field, {});
        run();
    });
    const auto selected = [&]() -> const assembly::PairCheck* {
        const auto row = table->indexOfTopLevelItem(table->currentItem());
        return row < 0 ? nullptr : &report.pairs.at(static_cast<std::size_t>(row));
    };
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&]() {
        const auto* pair = selected();
        ignore->setEnabled(pair != nullptr);
        if (!pair || !viewport_) {
            return;
        }
        document::FeaturePreview mark;
        if (!pair->overlap.IsNull()) {
            mark.changes.push_back({kernel::BooleanOp::Cut, pair->overlap}); // Red, and in front of the parts
        } else if (pair->distance > 0.0) {
            mark.lines.push_back({pair->atA, pair->atB});
        }
        for (const auto& body : session_.ListBodies()) { // The others turn pale.
            if (body.id != pair->a && body.id != pair->b) {
                mark.removedBodyIds.push_back(body.id);
            }
        }
        viewport_->ShowPreview(mark);
    });
    connect(ignore, &QPushButton::clicked, &panel, [&]() {
        if (const auto* pair = selected()) {
            settings.ignored.insert(assembly::PairKey(pair->a, pair->b));
            report.pairs.erase(report.pairs.begin() + (pair - report.pairs.data()));
            show();
        }
    });
    connect(forget, &QPushButton::clicked, &panel, [&]() {
        settings.ignored.clear();
        run();
    });
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (const auto bodies = BodiesOf(selectedItems_); bodies.size() > 1) {
        panel.SetItems(field, bodies);
    }
    panel.OnlyClose();
    run();
    static_cast<void>(panel.Run());
    if (viewport_) {
        viewport_->ShowPreview({});
    }
    settings.least = least->value();
    settings.withTouching = touching->isChecked();
    if (settings != document::ReadClearanceSettings(session_)) {
        Report(document::StoreClearanceSettings(session_, settings), tr("The document keeps the gap and the accepted pairs."));
    }
}

void DesktopWorkspace::OnRemovalPath() {
    if (session_.ListBodies().size() < 2) {
        Refuse(tr("Add at least 2 bodies or parts first."));
        return;
    }
    FinishTools();
    LeaveExplodedView();

    ParameterDialog panel(tr("Removal Path"), this);
    PickField wanted;
    wanted.request = tr("Select what comes out");
    wanted.kinds = {SelectionKind::Body};
    wanted.many = wanted.manyBodies = true;
    auto* field = panel.AddPickField(QStringLiteral("parts"), tr("Parts:"), wanted);
    const auto* turns = panel.AddCheck(QStringLiteral("turns"), tr("The parts may turn"), true);
    auto* find = panel.AddButton(QStringLiteral("removalFind"), tr("Find a Way"));
    auto* note = panel.AddNote(QStringLiteral("removalNote"));

    auto* bar = new QWidget(&panel);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    auto* play = new QToolButton(bar);
    play->setObjectName(QStringLiteral("removalPlay"));
    play->setToolTip(tr("Play"));
    SetThemedIcon(play, QStringLiteral("play"), 20);
    auto* slider = new QSlider(Qt::Horizontal, bar);
    slider->setObjectName(QStringLiteral("removalSlider"));
    slider->setRange(0, kSliderSteps);
    row->addWidget(play);
    row->addWidget(slider);
    panel.AddWidget(bar);

    std::optional<assembly::RemovalPath> path;
    std::vector<std::string> bodies;
    auto* timer = new QTimer(&panel);
    timer->setInterval(kFrameMs);
    const auto showAt = [&](int step) {
        if (!viewport_ || !path) {
            return;
        }
        const auto motion = path->MotionAt(path->Length() * step / kSliderSteps);
        std::vector<viewport::BodyShift> shifts;
        for (const auto& body : bodies) {
            shifts.push_back({body, motion});
        }
        viewport_->SetBodyShifts(shifts);
    };
    const auto clear = [&]() {
        timer->stop();
        path.reset();
        note->clear();
        bar->setEnabled(false);
        const QSignalBlocker quiet(slider);
        slider->setValue(0);
        if (viewport_) {
            viewport_->SetBodyShifts({});
            viewport_->ShowPreview({});
        }
    };
    const auto run = [&]() {
        clear();
        bodies.clear();
        for (const auto& item : field->items) {
            bodies.push_back(item.bodyId);
        }
        if (bodies.empty()) {
            note->setText(tr("Select what comes out."));
            return;
        }
        std::vector<std::shared_ptr<const ContactSurface>> moving;
        std::vector<std::shared_ptr<const ContactSurface>> others;
        std::vector<std::string> otherIds;
        for (const auto& body : session_.ListBodies()) {
            const bool moves = std::find(bodies.begin(), bodies.end(), body.id) != bodies.end();
            if (!moves && hiddenBodies_.contains(body.id)) { // As if it had been taken out before
                continue;
            }
            const auto shape = session_.GetBodyShape(body.id);
            const auto surface = shape ? ContactSurface::Make(shape.value) : kernel::Result<std::shared_ptr<const ContactSurface>>::Failure(shape.error);
            if (!surface) {
                note->setText(tr("%1 cannot be used: %2").arg(NameOfPart(body.id), QString::fromStdString(surface.error)));
                return;
            }
            (moves ? moving : others).push_back(surface.value);
            if (!moves) {
                otherIds.push_back(body.id);
            }
        }
        QProgressDialog progress(tr("Looking for a way out…"), tr("Cancel"), 0, 1000, &panel);
        assembly::RemovalOptions options;
        options.mayTurn = turns->isChecked();
        const auto found = assembly::FindRemovalPath(moving, others, options, Reporter(progress));
        if (!found) {
            note->setText(QString::fromStdString(found.error) + QLatin1Char('.'));
            return;
        }
        path = found.value;
        QStringList lines{tr("Comes out in %n step(s).", nullptr, static_cast<int>(path->places.size()) - 1)};
        for (const auto index : path->leftOut) {
            lines << tr("%1 overlaps it from the start, so it was left out.").arg(NameOfPart(otherIds.at(index)));
        }
        note->setText(lines.join(QLatin1Char('\n')));
        bar->setEnabled(true);
        if (viewport_) {
            document::FeaturePreview line;
            auto& points = line.lines.emplace_back();
            for (int i = 0; i <= 100; ++i) {
                points.push_back(document::PointIn(path->MotionAt(path->Length() * i / 100.0), path->center));
            }
            viewport_->ShowPreview(line);
        }
    };
    connect(find, &QPushButton::clicked, &panel, run);
    connect(slider, &QSlider::valueChanged, &panel, showAt);
    connect(slider, &QSlider::sliderPressed, timer, &QTimer::stop);
    connect(timer, &QTimer::timeout, &panel, [&]() {
        slider->setValue(slider->value() + static_cast<int>(kSliderSteps * kFrameMs / (1000.0 * kPlaySeconds)));
        if (slider->value() == slider->maximum()) {
            timer->stop();
        }
    });
    connect(play, &QToolButton::clicked, &panel, [&]() {
        if (slider->value() == slider->maximum()) {
            slider->setValue(0);
        }
        timer->isActive() ? timer->stop() : timer->start();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, clear);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (const auto items = BodiesOf(selectedItems_); !items.empty()) {
        panel.SetItems(field, items);
    }
    clear();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    clear();
}

} // namespace spark3d::ui::desktop
