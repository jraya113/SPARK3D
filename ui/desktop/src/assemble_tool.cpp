#include "assemble_tool.hpp"

#include "constraint_names.hpp"
#include "ribbon_builder.hpp"
#include "value_box.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::ConstraintKind;

namespace {

/// Two picks are enough for these.
bool IsOffered(ConstraintKind kind) {
    return kind != ConstraintKind::Symmetry && kind != ConstraintKind::Cam;
}

bool HasDistance(ConstraintKind kind) {
    return kind == ConstraintKind::Mate || kind == ConstraintKind::Flush || kind == ConstraintKind::Insert || kind == ConstraintKind::Rigid ||
           kind == ConstraintKind::Rotational || kind == ConstraintKind::Planar;
}

} // namespace

AssembleTool::AssembleTool(Host host, QWidget* parent) : QObject(parent), host_(std::move(host)) {
    box_ = new QFrame(parent);
    box_->setObjectName(QStringLiteral("assembleBox"));
    auto* row = new QHBoxLayout(box_);
    row->setContentsMargins(4, 3, 4, 3);
    row->setSpacing(3);

    type_ = new QComboBox(box_);
    type_->setObjectName(QStringLiteral("assembleType"));
    type_->setFocusPolicy(Qt::NoFocus);
    type_->setToolTip(tr("How the two places are held together"));
    for (const auto& kinds : {std::vector<KindName>(kConstraints.begin(), kConstraints.end()), std::vector<KindName>(kJoints.begin(), kJoints.end())}) {
        for (const auto& k : kinds) {
            if (IsOffered(k.kind)) {
                type_->addItem(QCoreApplication::translate("DesktopWorkspace", k.label), static_cast<int>(k.kind));
            }
        }
    }
    connect(type_, &QComboBox::activated, this, [this]() {
        ShowValues();
        Hold();
    });
    row->addWidget(type_);

    const auto number = [&](const char* name, const QString& tip, double most) {
        auto* box = new ValueBox({}, box_);
        box->setObjectName(QString::fromLatin1(name));
        box->setToolTip(tip);
        box->setRange(-most, most);
        box->setDecimals(3);
        box->setKeyboardTracking(false);
        box->setFocusPolicy(Qt::ClickFocus);
        box->setFixedWidth(92);
        connect(box, &ValueBox::valueChanged, this, &AssembleTool::Hold);
        row->addWidget(box);
        return box;
    };
    offset_ = number("assembleOffset", tr("Distance between the two places"), 1.0e5);
    angle_ = number("assembleAngle", tr("Angle between the two places"), 360.0);
    angle_->ShowAsNumber(tr(" deg"));

    const auto add = [&](const char* name, const char* icon, const QString& tip, auto run) {
        auto* button = new QToolButton(box_);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(button, QString::fromLatin1(icon), 20);
        connect(button, &QToolButton::clicked, this, run);
        row->addWidget(button);
        return button;
    };
    flip_ = add("assembleFlip", "flip-direction", tr("Flip: the other way round"), [this]() { Hold(); });
    flip_->setCheckable(true);
    add("assembleApply", "add", tr("Apply, and hold the next two parts together"), [this]() { Apply(); });
    add("assembleOk", "ok", tr("OK (Enter)"), [this]() { Finish(); });
    add("assembleCancel", "cancel", tr("Cancel (Esc)"), [this]() { Cancel(); });
    box_->hide();
}

void AssembleTool::SetUnit(document::LengthUnit unit) {
    const QSignalBlocker quiet(offset_);
    offset_->ShowAsLength(unit);
}

void AssembleTool::Start() {
    Finish();
    isRunning_ = true;
    first_.reset();
    second_.reset();
    host_.show({});
    host_.changed();
    emit Message(tr("Click a face, an edge or a corner of a part, then the place on the other part that it belongs to. Esc ends."));
}

void AssembleTool::Pick(const Item& item, const QPoint& at) {
    if (!isRunning_ || (item.kind != viewport::SelectionKind::Face && item.kind != viewport::SelectionKind::Edge &&
                        item.kind != viewport::SelectionKind::Datum)) {
        return;
    }
    if (second_) {
        Apply();
    }
    if (!first_ || first_->bodyId == item.bodyId) {
        first_ = item;
        host_.show({*first_});
        emit Message(tr("Now click the place on the other part."));
        return;
    }
    second_ = item;
    {
        const QSignalBlocker quietOffset(offset_);
        const QSignalBlocker quietAngle(angle_);
        type_->setCurrentIndex(std::max(0, type_->findData(static_cast<int>(host_.suggest(*first_, *second_)))));
        offset_->setValue(0.0);
        angle_->setValue(0.0);
        flip_->setChecked(false);
    }
    ShowValues();
    PlaceBox(at);
    Hold();
}

ConstraintKind AssembleTool::Kind() const {
    return static_cast<ConstraintKind>(type_->currentData().toInt());
}

void AssembleTool::ShowValues() {
    const auto kind = Kind();
    offset_->setVisible(HasDistance(kind));
    angle_->setVisible(kind == ConstraintKind::Angle || kind == ConstraintKind::Rigid || kind == ConstraintKind::Slider);
    flip_->setVisible(kind == ConstraintKind::Insert || kind == ConstraintKind::Tangent ||
                      (assembly::IsJoint(kind) && kind != ConstraintKind::Ball));
    box_->adjustSize();
}

void AssembleTool::PlaceBox(const QPoint& at) {
    const QWidget* view = box_->parentWidget();
    const QPoint place = at + QPoint(24, 24); // The pointer still sees what it clicked.
    box_->move(std::clamp(place.x(), 0, std::max(0, view->width() - box_->width())),
               std::clamp(place.y(), 0, std::max(0, view->height() - box_->height())));
    box_->show();
    box_->raise();
}

void AssembleTool::Hold() {
    if (!first_ || !second_) {
        return;
    }
    if (std::exchange(isHeld_, false)) {
        host_.takeBack();
    }
    const auto kind = Kind();
    document::FeatureNode f;
    f.type = document::FeatureType::Constraint;
    for (const auto& k : kConstraints) {
        f.name = k.kind == kind ? k.name : f.name;
    }
    for (const auto& k : kJoints) {
        f.name = k.kind == kind ? k.name : f.name;
    }
    f.toolBodyId = first_->bodyId;
    f.toolFaceId = first_->subId;
    f.targetBodyId = second_->bodyId;
    f.targetFaceId = second_->subId;
    f.parameters = {{param::kKind, static_cast<double>(kind)},
                    {param::kOffset, HasDistance(kind) ? offset_->value() : 0.0},
                    {param::kAngleDeg, angle_->value()},
                    {param::kFlipped, flip_->isChecked() ? 1.0 : 0.0}};
    const auto pair = std::pair{*first_, *second_}; // A change of the document takes the selection away.
    const QString problem = host_.add(f);
    isHeld_ = problem.isEmpty();
    host_.show({pair.first, pair.second});
    emit Message(problem.isEmpty() ? tr("%1. Change it in the box, or click the next place.").arg(QString::fromStdString(f.name)) : problem);
}

void AssembleTool::Apply() {
    isHeld_ = false;
    first_.reset();
    second_.reset();
    box_->hide();
    host_.show({});
    emit Message(tr("Click the next place, or press Esc to end."));
}

void AssembleTool::Finish() {
    if (isRunning_) {
        End();
    }
}

void AssembleTool::Cancel() {
    if (std::exchange(isHeld_, false)) {
        host_.takeBack();
    }
    Finish();
}

void AssembleTool::End() {
    isRunning_ = false;
    isHeld_ = false;
    first_.reset();
    second_.reset();
    box_->hide();
    host_.show({});
    host_.changed();
    emit Message(tr("Ready"));
}

} // namespace spark3d::ui::desktop
