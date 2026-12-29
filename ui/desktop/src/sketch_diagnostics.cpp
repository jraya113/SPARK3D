#include "sketch_diagnostics.hpp"

#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "theme.hpp"

#include "spark3d/document/sketch_sizes.hpp"
#include "spark3d/sketch/profile_check.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using sketch::ConflictFix;
using sketch::ProfileIssueKind;

constexpr double kUsualGap = 0.5; // mm

const SketchConstraint& Constraint(const document::SketchData& sketch, int id) {
    return *std::find_if(sketch.constraints.begin(), sketch.constraints.end(), [&](const auto& c) { return c.id == id; });
}

QString KindName(SketchConstraintKind kind) {
    using Kind = SketchConstraintKind;
    using Self = SketchDiagnosticsController;
    switch (kind) {
    case Kind::Coincident:
    case Kind::PointOnCurve: return Self::tr("Coincident");
    case Kind::Horizontal: return Self::tr("Horizontal");
    case Kind::Vertical: return Self::tr("Vertical");
    case Kind::Parallel: return Self::tr("Parallel");
    case Kind::Perpendicular: return Self::tr("Perpendicular");
    case Kind::Tangent: return Self::tr("Tangent");
    case Kind::Concentric: return Self::tr("Concentric");
    case Kind::Equal: return Self::tr("Equal");
    case Kind::Symmetric: return Self::tr("Symmetric");
    case Kind::Midpoint: return Self::tr("Midpoint");
    case Kind::Fixed: return Self::tr("Fix");
    default: return Self::tr("Dimension");
    }
}

QString TextOf(const sketch::ProfileIssue& issue, document::LengthUnit unit) {
    using Self = SketchDiagnosticsController;
    switch (issue.kind) {
    case ProfileIssueKind::Gap: {
        const QString wide = viewport::LengthText(std::hypot(issue.to.u - issue.at.u, issue.to.v - issue.at.v), unit);
        return issue.CanClose() ? Self::tr("Gap of %1").arg(wide) : Self::tr("Gap that you have to close by hand");
    }
    case ProfileIssueKind::OpenEnd: return Self::tr("Open end");
    case ProfileIssueKind::Overlap: return Self::tr("Two curves lie on each other");
    case ProfileIssueKind::Crossing: return Self::tr("Two curves cross");
    case ProfileIssueKind::SelfCrossing: return Self::tr("A spline crosses itself");
    }
    return {};
}

SketchMarks MarksOf(const std::vector<sketch::ProfileIssue>& issues, int chosen) {
    SketchMarks marks;
    for (const auto& issue : issues) {
        marks.rings.push_back(issue.at);
    }
    if (chosen >= 0 && chosen < static_cast<int>(issues.size())) {
        const auto& issue = issues[static_cast<std::size_t>(chosen)];
        marks.chosen = issue.at;
        marks.curves = issue.curves;
    }
    return marks;
}

} // namespace

SketchDiagnosticsController::SketchDiagnosticsController(SketchCanvas* canvas, QStatusBar* bar)
    : QObject(canvas), canvas_(canvas), button_(new QToolButton(bar)) {
    button_->setObjectName(QStringLiteral("sketchConflict"));
    button_->setText(tr("Conflict \u2014 Fix"));
    button_->setToolTip(tr("Some constraints contradict each other. Click to see which, and to choose what gives way."));
    button_->setAutoRaise(true);
    button_->setFocusPolicy(Qt::NoFocus);
    bar->insertPermanentWidget(0, button_);
    button_->hide();
    connect(button_, &QToolButton::clicked, this, [this]() { ParameterDialog::RunCommand(this, [this]() { FixConflict(); }); });
    connect(canvas_, &SketchCanvas::Changed, this, &SketchDiagnosticsController::Refresh);
}

void SketchDiagnosticsController::Clear() {
    conflict_.reset();
    button_->hide();
    canvas_->SetMarks({});
}

void SketchDiagnosticsController::Refresh() {
    conflict_ = sketch::FindConflict(canvas_->Editor());
    button_->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(CurrentTheme().error.name()));
    button_->setVisible(conflict_.has_value());
}

QString SketchDiagnosticsController::NameOf(const SketchConstraint& c) const {
    if (!document::IsDimension(c.kind)) {
        return KindName(c.kind);
    }
    const QString size = c.kind == SketchConstraintKind::Angle ? viewport::NumberText(c.value) + QChar(0x00B0)
                                                               : viewport::LengthText(c.value, canvas_->ShownUnit());
    return tr("Dimension %1 = %2").arg(QString::fromStdString(document::SizeName(c)), size);
}

void SketchDiagnosticsController::Mark(const sketch::SketchConflict& conflict, int chosen) {
    SketchMarks marks;
    marks.constraints = conflict.constraints;
    const auto& c = Constraint(conflict.sketch, chosen);
    marks.curves = c.curves;
    marks.points = c.points;
    canvas_->SetMarks(std::move(marks));
}

std::optional<document::SketchData> SketchDiagnosticsController::Ask(const sketch::SketchConflict& conflict) {
    ParameterDialog panel(tr("Fix Conflict"), canvas_->window());
    auto* note = panel.AddNote(QStringLiteral("conflictNote"));
    note->setText(tr("These %1 constraints cannot all hold. Choose the one that gives way. The others stay.").arg(conflict.constraints.size()) +
                  (conflict.cause != 0 ? QLatin1Char(' ') + tr("Your last change is chosen.") : QString()));
    QStringList names;
    for (const int id : conflict.constraints) {
        names << NameOf(Constraint(conflict.sketch, id));
    }
    auto* which = panel.AddChoice(QStringLiteral("constraint"), tr("Constraint:"), names);
    const auto cause = std::find(conflict.constraints.begin(), conflict.constraints.end(), conflict.cause);
    which->setCurrentIndex(cause == conflict.constraints.end() ? 0 : static_cast<int>(cause - conflict.constraints.begin()));
    auto* fix = panel.AddChoice(QStringLiteral("fix"), tr("Change:"), {tr("Delete it"), tr("Make it driven")});
    const auto chosen = [&]() { return conflict.constraints[static_cast<std::size_t>(std::max(which->currentIndex(), 0))]; };
    const auto show = [&]() {
        const bool isSize = document::IsDimension(Constraint(conflict.sketch, chosen()).kind);
        panel.SetShown(fix, isSize);
        fix->setCurrentIndex(isSize ? 1 : 0);
        Mark(conflict, chosen());
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, show);
    show();
    const bool accepted = panel.Run();
    canvas_->SetMarks({});
    if (!accepted) {
        return std::nullopt;
    }
    return sketch::AfterFix(conflict, chosen(), fix->currentIndex() == 1 ? ConflictFix::MakeDriven : ConflictFix::Remove);
}

void SketchDiagnosticsController::FixConflict() {
    Refresh();
    if (!conflict_) {
        emit Message(tr("The constraints of this sketch fit together."));
        return;
    }
    auto conflict = *conflict_;
    auto& editor = canvas_->Editor();
    for (;;) {
        auto fixed = Ask(conflict);
        if (!fixed) {
            emit Message(tr("Nothing was changed."));
            return;
        }
        // A sketch can hold more than one conflict.
        auto left = sketch::FindConflictingConstraints(*fixed);
        if (left.empty()) {
            conflict.sketch = std::move(*fixed);
            break;
        }
        conflict = {std::move(*fixed), std::move(left), 0, false};
    }
    // Taking back the last edit leaves the sketch as it is, and needs no step.
    const auto same = [&](const SketchConstraint& a, const SketchConstraint& b) { return a.id == b.id && a.value == b.value && a.driven == b.driven; };
    const auto& now = editor.Data().constraints;
    const auto& wanted = conflict.sketch.constraints;
    if (editor.Refused() && std::equal(now.begin(), now.end(), wanted.begin(), wanted.end(), same)) {
        editor.ForgetRefused();
    } else if (const auto error = editor.Replace(std::move(conflict.sketch)); !error.empty()) {
        emit Failed(QString::fromStdString(error));
        return;
    }
    canvas_->AfterEdit();
    emit Message(tr("The conflict is gone."));
}

void SketchDiagnosticsController::CheckProfile() {
    ParameterDialog panel(tr("Check Profile"), canvas_->window());
    auto* gap = panel.AddLength(QStringLiteral("largestGap"), tr("Largest gap:"), kUsualGap, 0.001, 100.0);
    auto* list = panel.AddList(QStringLiteral("findings"), tr("Found:"), false);
    auto* note = panel.AddNote(QStringLiteral("gapNote"));
    auto* close = panel.AddButton(QStringLiteral("closeGaps"), tr("Close Gaps"));
    panel.OnlyClose();
    std::vector<sketch::ProfileIssue> issues;
    sketch::ClosedGaps closed;
    const auto look = [&]() {
        const auto& sketch = canvas_->Editor().Data();
        issues = sketch::CheckProfile(sketch, gap->value());
        closed = sketch::CloseGaps(sketch, gap->value());
        const QSignalBlocker blocker(list);
        list->clear();
        for (const auto& issue : issues) {
            list->addItem(TextOf(issue, canvas_->ShownUnit()));
        }
        QString text = issues.empty() ? tr("Nothing is wrong. The outline is closed.") : tr("Click a line of the list to see the place.");
        if (closed.closed > 0) {
            text = tr("Close Gaps joins the ends at %1 of the gaps. No point moves further than %2.")
                       .arg(QString::number(closed.closed), viewport::LengthText(closed.moved, canvas_->ShownUnit()));
        }
        if (closed.left > 0) {
            text += QLatin1Char(' ') + tr("The constraints hold %1 of them open.").arg(closed.left);
        }
        note->setText(text);
        close->setEnabled(closed.closed > 0);
        canvas_->SetMarks(MarksOf(issues, -1));
        panel.FitSoon();
    };
    connect(gap, &QDoubleSpinBox::valueChanged, &panel, look);
    connect(canvas_, &SketchCanvas::Changed, &panel, look);
    connect(list, &QListWidget::currentRowChanged, &panel, [&](int row) { canvas_->SetMarks(MarksOf(issues, row)); });
    connect(close, &QPushButton::clicked, &panel, [&]() {
        const int count = closed.closed;
        const auto error = canvas_->Editor().Replace(closed.sketch);
        canvas_->AfterEdit(); // Looks again
        error.empty() ? emit Message(tr("Closed %1 gaps.").arg(count)) : emit Failed(QString::fromStdString(error));
    });
    look();
    (void)panel.Run();
    canvas_->SetMarks({});
}

} // namespace spark3d::ui::desktop
