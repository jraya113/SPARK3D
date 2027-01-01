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

/// The panel that looks for parts that touch or overlap
class InterferencePanel {
public:
    InterferencePanel(DesktopWorkspace& workspace, QString& update, document::ClearanceSettings& settings)
        : workspace_(workspace), update_(update), settings_(settings) {}

    void Run();

private:
    void BuildPanel();
    QString Size(double mm);
    QString TextOf(const assembly::PairCheck& pair);
    void Show();
    void Check();
    const assembly::PairCheck* Selected();
    void OnTableCurrentItemChanged();
    void Finish();

    DesktopWorkspace& workspace_;
    QString& update_;
    document::ClearanceSettings& settings_;
    ParameterDialog panel_{DesktopWorkspace::tr("Interference and Clearance"), &workspace_};
    PickField* field_ = nullptr;
    ValueBox* least_ = nullptr;
    QCheckBox* touching_ = nullptr;
    QPushButton* check_ = nullptr;
    QPushButton* checkAll_ = nullptr;
    QLabel* summary_ = nullptr;
    QTreeWidget* table_ = nullptr;
    QPushButton* ignore_ = nullptr;
    QPushButton* forget_ = nullptr;
    assembly::ClearanceReport report_;
    std::size_t checked_ = 0; // Parts
    int threads_ = 0; // Screws in their threads
    int meetingWelds_ = 0; // Pairs
};

void InterferencePanel::Run() {
    BuildPanel();

    QObject::connect(check_, &QPushButton::clicked, &panel_, [this]() { Check(); });
    QObject::connect(checkAll_, &QPushButton::clicked, &panel_, [&]() {
        panel_.SetItems(field_, {});
        Check();
    });
    QObject::connect(table_, &QTreeWidget::currentItemChanged, &panel_, [this] { OnTableCurrentItemChanged(); });
    Finish();
}

void InterferencePanel::BuildPanel() {
    panel_.FitWidth();
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("All visible parts");
    wanted.kinds = {SelectionKind::Body};
    wanted.many = wanted.manyBodies = wanted.optional = true;
    field_ = panel_.AddPickField(QStringLiteral("parts"), DesktopWorkspace::tr("Parts:"), wanted);
    least_ = panel_.AddLength(QStringLiteral("least"), DesktopWorkspace::tr("Smallest gap:"), settings_.least, 0.0, 1.0e5);
    touching_ = panel_.AddCheck(QStringLiteral("touching"), DesktopWorkspace::tr("List parts that touch"), settings_.withTouching);
    check_ = panel_.AddButton(QStringLiteral("clearanceCheck"), DesktopWorkspace::tr("Check"));
    checkAll_ = panel_.AddButton(QStringLiteral("clearanceCheckAll"), DesktopWorkspace::tr("Check All Parts"));
    summary_ = panel_.AddNote(QStringLiteral("clearanceSummary"));
    table_ = new QTreeWidget(&panel_);
    table_->setObjectName(QStringLiteral("clearanceTable"));
    table_->setHeaderLabels({DesktopWorkspace::tr("Part"), DesktopWorkspace::tr("With"), DesktopWorkspace::tr("Result")});
    table_->setRootIsDecorated(false);
    table_->setAlternatingRowColors(true);
    table_->setMinimumSize(380, 200);
    panel_.AddWidget(table_);
    ignore_ = panel_.AddButton(QStringLiteral("clearanceIgnore"), DesktopWorkspace::tr("Accept This Pair"));
    ignore_->setToolTip(DesktopWorkspace::tr("Leaves this pair out of this check and later ones, such as a screw in its thread"));
    forget_ = panel_.AddButton(QStringLiteral("clearanceForget"), DesktopWorkspace::tr("Check Accepted Pairs Again"));
}

QString InterferencePanel::Size(double mm) {
    return viewport::LengthText(mm, workspace_.Unit());
}

QString InterferencePanel::TextOf(const assembly::PairCheck& pair) {
    switch (pair.state) {
    case PairState::Overlap:
        return pair.volume > 0.0 ? DesktopWorkspace::tr("Overlap of %1").arg(viewport::VolumeText(pair.volume, workspace_.Unit()))
                                 : DesktopWorkspace::tr("Overlap");
    case PairState::TooClose: return DesktopWorkspace::tr("Gap of %1").arg(Size(pair.distance));
    case PairState::Touch: return DesktopWorkspace::tr("Touch");
    case PairState::NotChecked: break;
    }
    return DesktopWorkspace::tr("Not checked: %1").arg(QString::fromStdString(pair.note));
}

void InterferencePanel::Show() {
    const QSignalBlocker quiet(table_);
    table_->clear();
    for (const auto& pair : report_.pairs) {
        auto* row = new QTreeWidgetItem(table_, {workspace_.NameOfPart(pair.a), workspace_.NameOfPart(pair.b), TextOf(pair)});
        row->setToolTip(2, row->text(2));
    }
    for (int c = 0; c < 2; ++c) {
        table_->resizeColumnToContents(c);
        table_->setColumnWidth(c, std::min(table_->columnWidth(c), 140));
    }
    const auto count = [&](PairState state) {
        return std::count_if(report_.pairs.begin(), report_.pairs.end(), [&](const auto& pair) { return pair.state == state; });
    };
    const auto overlaps = count(PairState::Overlap);
    const auto close = count(PairState::TooClose);
    const auto unknown = count(PairState::NotChecked);
    QStringList lines{overlaps + close + unknown == 0
                          ? DesktopWorkspace::tr("Nothing is wrong.")
                          : DesktopWorkspace::tr("Overlaps: %1. Too close: %2.").arg(overlaps).arg(close)};
    if (unknown > 0) {
        lines << DesktopWorkspace::tr("Not checked: %1.").arg(unknown);
    }
    if (const auto all = workspace_.session_.ListBodies().size(); checked_ < all) {
        lines.prepend(DesktopWorkspace::tr("Checked only %1 of %2 parts.").arg(checked_).arg(all));
    }
    checkAll_->setEnabled(!field_->items.empty());
    if (!update_.isEmpty()) {
        lines << update_;
    }
    if (report_.wasStopped) {
        lines << DesktopWorkspace::tr("The check was stopped before the end.");
    }
    if (threads_ > 0) {
        lines << DesktopWorkspace::tr("Screws in their threads, which is right: %1.").arg(threads_);
    }
    if (meetingWelds_ > 0) {
        lines << DesktopWorkspace::tr("Welds that run into each other, which is right: %1.").arg(meetingWelds_);
    }
    if (!settings_.ignored.empty()) {
        lines << DesktopWorkspace::tr("Accepted pairs: %1.").arg(settings_.ignored.size());
    }
    summary_->setText(lines.join(QLatin1Char('\n')));
    ignore_->setEnabled(false);
    forget_->setEnabled(!settings_.ignored.empty());
    if (workspace_.viewport_) {
        workspace_.viewport_->ShowPreview({});
    }
}

void InterferencePanel::Check() {
    std::set<std::string> chosen;
    for (const auto& item : field_->items) {
        chosen.insert(item.bodyId);
    }
    std::vector<assembly::CheckedPart> parts;
    for (const auto& body : workspace_.session_.ListBodies()) {
        if (chosen.empty() ? !workspace_.hiddenBodies_.contains(body.id) : chosen.contains(body.id)) {
            if (const auto shape = workspace_.session_.GetBodyShape(body.id)) {
                parts.push_back({body.id, shape.value});
            }
        }
    }
    checked_ = parts.size();
    settings_.least = least_->value();
    settings_.withTouching = touching_->isChecked();
    QProgressDialog progress(DesktopWorkspace::tr("Checking %1 parts…").arg(parts.size()), DesktopWorkspace::tr("Cancel"), 0, 1000, &panel_);
    report_ = assembly::CheckClearances(parts, {settings_.least, settings_.withTouching, settings_.ignored}, Reporter(progress));
    threads_ = document::LeaveOutThreads(report_, workspace_.session_);
    meetingWelds_ = document::LeaveOutMeetingWelds(report_, workspace_.session_);
    Show();
}

const assembly::PairCheck* InterferencePanel::Selected() {
    const auto row = table_->indexOfTopLevelItem(table_->currentItem());
    return row < 0 ? nullptr : &report_.pairs.at(static_cast<std::size_t>(row));
}

void InterferencePanel::OnTableCurrentItemChanged() {
    const auto* pair = Selected();
    ignore_->setEnabled(pair != nullptr);
    if (!pair || !workspace_.viewport_) {
        return;
    }
    document::FeaturePreview mark;
    if (!pair->overlap.IsNull()) {
        mark.changes.push_back({kernel::BooleanOp::Cut, pair->overlap}); // Red, and in front of the parts
    } else if (pair->distance > 0.0) {
        mark.lines.push_back({pair->atA, pair->atB});
    }
    for (const auto& body : workspace_.session_.ListBodies()) { // The others turn pale.
        if (body.id != pair->a && body.id != pair->b) {
            mark.removedBodyIds.push_back(body.id);
        }
    }
    workspace_.viewport_->ShowPreview(mark);
}

void InterferencePanel::Finish() {
    QObject::connect(ignore_, &QPushButton::clicked, &panel_, [&]() {
        if (const auto* pair = Selected()) {
            settings_.ignored.insert(assembly::PairKey(pair->a, pair->b));
            report_.pairs.erase(report_.pairs.begin() + (pair - report_.pairs.data()));
            Show();
        }
    });
    QObject::connect(forget_, &QPushButton::clicked, &panel_, [&]() {
        settings_.ignored.clear();
        Check();
    });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
    if (const auto bodies = BodiesOf(workspace_.selectedItems_); bodies.size() > 1) {
        panel_.SetItems(field_, bodies);
    }
    panel_.OnlyClose();
    Check();
    static_cast<void>(panel_.Run());
    if (workspace_.viewport_) {
        workspace_.viewport_->ShowPreview({});
    }
    settings_.least = least_->value();
    settings_.withTouching = touching_->isChecked();
    if (settings_ != document::ReadClearanceSettings(workspace_.session_)) {
        workspace_.Report(document::StoreClearanceSettings(workspace_.session_, settings_),
                          DesktopWorkspace::tr("The document keeps the gap and the accepted pairs."));
    }
}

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
    InterferencePanel(*this, update, settings).Run();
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
