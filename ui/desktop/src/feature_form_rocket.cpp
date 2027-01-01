// The inputs of the rocket parts.
#include "feature_form.hpp"
#include "flight_units.hpp"
#include "rocket_lists.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/materials.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using rocketry::NoseShape;

namespace {

/// Whole tenths of a millimeter
double Rounded(double mm) {
    return std::round(10.0 * mm) / 10.0;
}

void SetCorners(QTableWidget* table, const std::vector<kernel::Vec2>& corners, double unit) {
    const QSignalBlocker quiet(table);
    const int count = static_cast<int>(corners.size());
    table->setRowCount(count);
    for (int row = 0; row < count; ++row) {
        const auto& corner = corners[static_cast<std::size_t>(row)];
        for (const int column : {0, 1}) {
            auto* cell = new QTableWidgetItem;
            cell->setData(Qt::EditRole, (column == 0 ? corner.u : corner.v) / unit);
            // The outline starts and ends on the tube.
            if (row == 0 || (column == 1 && row + 1 == count)) {
                cell->setFlags(Qt::ItemIsSelectable);
            }
            table->setItem(row, column, cell);
        }
    }
}

std::vector<kernel::Vec2> CornersOf(const QTableWidget* table, double unit) {
    std::vector<kernel::Vec2> corners;
    for (int row = 0; row < table->rowCount(); ++row) {
        corners.push_back({unit * table->item(row, 0)->data(Qt::EditRole).toDouble(), unit * table->item(row, 1)->data(Qt::EditRole).toDouble()});
    }
    return corners;
}

} // namespace

PickField* FeatureForm::Joins(const QString& label, const QString& request, bool onTube, bool onRocketOnly) {
    auto* body = Pick("joins", label, request, {Kind::Body});
    const auto features = workspace_.session_.ListFeatures();
    if (!start_.toolBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.toolBodyId});
    } else if (body->items.empty()) {
        // The last part that this one fits on
        for (auto f = features.rbegin(); f != features.rend(); ++f) {
            const auto joint = document::RocketJointOf(features, f->outputBodyId);
            if (joint && (onTube ? joint->isTube : joint->isLast) && !(onRocketOnly && joint->isBeside)) {
                Fill(body, Kind::Body, {}, {f->outputBodyId});
                break;
            }
        }
    }
    OnRead([body](FeatureNode& f) { f.toolBodyId = body->BodyId(); });
    return body;
}

std::optional<document::RocketJoint> FeatureForm::JointOf(const PickField* field) const {
    return document::RocketJointOf(workspace_.session_.ListFeatures(), field->BodyId());
}

void FeatureForm::RocketMaterial(const char* name, const char* object, const QString& label, int fallback) {
    QStringList names;
    for (const auto& m : rocketry::RocketMaterials()) {
        names << Tr("%1 (%2 kg/m³)").arg(Tr(m.name)).arg(m.density);
    }
    Choice(name, object, label, names, fallback);
}

void FeatureForm::RocketWeight(bool ownDensity) {
    if (ownDensity) {
        Number(param::kDensity, "density", Tr("Own density (kg/m³):"), Unit::Ratio, 0.0, 0.0, 3.0e4)
            ->setToolTip(Tr("0 takes the density of the material"));
    }
    Number(param::kMass, "mass", Tr("Measured weight (g):"), Unit::Ratio, 0.0, 0.0, 1.0e6)
        ->setToolTip(Tr("0 takes the calculated weight"));
}

void FeatureForm::ReadyPart(rocketry::CatalogKind kind) {
    auto* button = panel_.AddButton(QStringLiteral("readyPart"), Tr("Choose Ready Part..."));
    button->setToolTip(Tr("Takes the sizes and the weight of a part that is sold"));
    connect(button, &QPushButton::clicked, this, [this, kind]() {
        if (const auto* part = ChooseReadyPart(&panel_, kind)) {
            FillFrom(*part);
        }
    });
}

void FeatureForm::FillFrom(const rocketry::CatalogPart& part) {
    using rocketry::CatalogKind;
    const auto set = [this](const char* name, double value) {
        if (auto* field = panel_.findChild<QDoubleSpinBox*>(QLatin1String(name))) {
            field->setValue(value);
        }
    };
    const auto mm = [&set](const char* name, double meters) { set(name, 1000.0 * meters); };
    auto* type = panel_.findChild<QComboBox*>(QStringLiteral("type"));
    if (part.kind == CatalogKind::Parachute) {
        type->setCurrentIndex(static_cast<int>(document::RocketLoadKind::Parachute));
        set("mass", 1000.0 * part.mass);
        mm("canopy", part.foreDiameter);
        if (part.dragCoefficient > 0.0) {
            set("dragCoefficient", part.dragCoefficient);
        }
        return;
    }
    if (type) {
        type->setCurrentIndex(static_cast<int>(part.shape));
    }
    mm("length", part.length);
    mm("thickness", part.wallThickness);
    set("density", part.density);
    set("mass", 1000.0 * part.mass);
    // Half of the difference is the wall of the tube that the shoulder is made for.
    const auto fit = [](double outer, double shoulder) { return 0.5 * (outer - shoulder); };
    switch (part.kind) {
    case CatalogKind::Nose:
        mm("diameter", part.aftDiameter);
        mm("shoulderLength", part.aftShoulderLength);
        if (part.aftShoulderLength > 0.0) {
            mm("fitWall", fit(part.aftDiameter, part.aftShoulderDiameter));
        }
        break;
    case CatalogKind::Transition:
        mm("diameter", part.foreDiameter);
        mm("diameterEnd", part.aftDiameter);
        mm("shoulderLength", part.foreShoulderLength);
        mm("shoulderLength2", part.aftShoulderLength);
        if (part.foreShoulderLength > 0.0) {
            mm("fitWall", fit(part.foreDiameter, part.foreShoulderDiameter));
        } else if (part.aftShoulderLength > 0.0) {
            mm("fitWall", fit(part.aftDiameter, part.aftShoulderDiameter));
        }
        break;
    case CatalogKind::Lug: mm("innerDiameter", part.aftDiameter - 2.0 * part.wallThickness); break;
    default: mm("diameter", part.aftDiameter); break;
    }
}

void FeatureForm::RocketProfile(NoseShape fallback) {
    auto* kind = Choice(param::kKind, "type", Tr("Shape:"),
                        {Tr("Cone"), Tr("Ogive"), Tr("Ellipsoid"), Tr("Power series"), Tr("Parabolic series"),
                         Tr("Haack series (von Karman)")},
                        static_cast<int>(fallback));
    const auto shape = static_cast<NoseShape>(kind->currentIndex());
    auto* number = Number(param::kShapeParameter, "shapeParameter", Tr("Shape number:"), Unit::Ratio,
                          document::UsualShapeParameter(shape), 0.0, 1.0);
    connect(kind, &QComboBox::currentIndexChanged, number, [number](int index) {
        number->setValue(document::UsualShapeParameter(static_cast<NoseShape>(index)));
    });
    OnChange([=, this]() {
        const auto now = static_cast<NoseShape>(kind->currentIndex());
        panel_.SetShown(number, now != NoseShape::Conical && now != NoseShape::Ellipsoid);
        QString tip;
        switch (now) {
        case NoseShape::Ogive: tip = Tr("1 joins the tube smoothly, 0 is a cone"); break;
        case NoseShape::PowerSeries: tip = Tr("0.5 is a parabola, 1 is a cone. Smaller is blunter"); break;
        case NoseShape::ParabolicSeries: tip = Tr("1 joins the tube smoothly, 0 is a cone"); break;
        case NoseShape::HaackSeries: tip = Tr("0 is the von Karman shape, 0.333 the one for a given volume"); break;
        default: break;
        }
        number->setToolTip(tip);
    });
}

void FeatureForm::SidePlace(PickField* tube) {
    const auto joint = JointOf(tube);
    Number(param::kCount, "count", Tr("Number around the rocket:"), Unit::Count, 2.0, 2.0, 8.0);
    Length(param::kOffset, "offset", Tr("Tips behind the tube's front:"), joint ? Rounded(0.4 * joint->length) : 0.0,
           -kReach)->setToolTip(Tr("Distance from the front of the tube to the tips of the side boosters"));
    Length(param::kGap, "gap", Tr("Gap between the bodies:"), 0.0, 0.0);
    Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 0.0);
    Check(param::kStaysOn, "staysOn", Tr("Stay on the rocket (pods)"))
        ->setToolTip(Tr("Otherwise they drop off after their motors have burnt out"));
}

void FeatureForm::RocketNose() {
    const bool isBeside = !start_.toolBodyId.empty() || start_.parameters.contains(param::kCount);
    PickField* tube = isBeside ? Joins(Tr("Beside:"), Tr("Select the body tube that carries the side boosters"), true, true)
                               : nullptr;
    const auto carrier = tube ? JointOf(tube) : std::nullopt;
    if (tube) {
        SidePlace(tube);
    } else if (IsNew() && !workspace_.session_.ListBodies().empty()) {
        start_.origin = workspace_.FreeSpot(20.0);
    }
    ReadyPart(rocketry::CatalogKind::Nose);
    RocketProfile(NoseShape::Ogive);
    const double size = carrier ? Rounded(0.8 * carrier->aftDiameter) : 25.0;
    Positive(param::kDiameter, "diameter", Tr("Diameter:"), size);
    Positive(param::kLength, "length", Tr("Length:"), carrier ? Rounded(2.0 * size) : 80.0);
    Length(param::kThickness, "thickness", Tr("Wall (0 is solid):"), 1.5, 0.0);
    auto* shoulder = Length(param::kShoulderLength, "shoulderLength", Tr("Shoulder length (0 is none):"), 15.0, 0.0);
    auto* fit = Positive(param::kFitWall, "fitWall", Tr("Wall of the tube it fits in:"), 0.5);
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kPolystyrene);
    RocketWeight(true);
    OnChange([=, this]() { panel_.SetShown(fit, shoulder->value() > 0.0); });
    if (tube) {
        return;
    }
    auto* x = panel_.AddLength(QStringLiteral("x"), Tr("Tip at X:"), start_.origin.x, -kReach, kReach);
    auto* y = panel_.AddLength(QStringLiteral("y"), Tr("Y:"), start_.origin.y, -kReach, kReach);
    auto* z = panel_.AddLength(QStringLiteral("z"), Tr("Z:"), start_.origin.z, -kReach, kReach);
    OnRead([=](FeatureNode& f) { f.origin = {x->value(), y->value(), z->value()}; });
}

void FeatureForm::RocketTube() {
    Joins(Tr("Behind:"), Tr("Select the part in front of the tube"), false);
    ReadyPart(rocketry::CatalogKind::Tube);
    Length(param::kDiameter, "diameter", Tr("Outside diameter (0 follows the part in front):"), 0.0, 0.0);
    Positive(param::kLength, "length", Tr("Length:"), 250.0);
    Positive(param::kThickness, "thickness", Tr("Wall:"), 0.5);
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kCardboard);
    RocketWeight(true);
    Check(param::kNewStage, "newStage", Tr("Starts a stage that drops off"));
}

void FeatureForm::RocketTransition() {
    auto* front = Joins(Tr("Behind:"), Tr("Select the part in front of the transition"), false);
    const auto joint = JointOf(front);
    ReadyPart(rocketry::CatalogKind::Transition);
    RocketProfile(NoseShape::Conical);
    Length(param::kDiameter, "diameter", Tr("Front diameter (0 follows the part in front):"), 0.0, 0.0);
    Positive(param::kDiameterEnd, "diameterEnd", Tr("Back diameter:"), joint ? Rounded(0.75 * joint->aftDiameter) : 20.0);
    Positive(param::kLength, "length", Tr("Length:"), 40.0);
    Length(param::kThickness, "thickness", Tr("Wall (0 is solid):"), 1.5, 0.0);
    auto* before = Length(param::kShoulderLength, "shoulderLength", Tr("Front shoulder length (0 is none):"), 15.0, 0.0);
    auto* after = Length(param::kShoulderLength2, "shoulderLength2", Tr("Back shoulder length (0 is none):"), 0.0, 0.0);
    auto* fit = Positive(param::kFitWall, "fitWall", Tr("Wall of the tubes it fits in:"), 0.5);
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kPolystyrene);
    RocketWeight(true);
    Check(param::kNewStage, "newStage", Tr("Starts a stage that drops off"));
    OnChange([=, this]() { panel_.SetShown(fit, before->value() > 0.0 || after->value() > 0.0); });
}

QWidget* FeatureForm::FinCorners(const std::vector<kernel::Vec2>& corners) {
    auto* box = new QWidget(&panel_);
    auto* table = new QTableWidget(0, 2, box);
    table->setObjectName(QStringLiteral("finCorners"));
    table->setHorizontalHeaderLabels({Tr("Back (%1)").arg(QLatin1String(document::SymbolOf(panel_.Unit()))), Tr("Out (%1)").arg(QLatin1String(document::SymbolOf(panel_.Unit())))});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setToolTip(Tr("The corners in order, from the front of the root around to its back. "
                         "Back counts from the front of the root to the tail, Out from the tube"));
    table->setMinimumHeight(190);
    SetCorners(table, corners, document::MillimetersIn(panel_.Unit()));
    auto* add = new QPushButton(Tr("Add Corner"), box);
    add->setObjectName(QStringLiteral("addCorner"));
    add->setToolTip(Tr("Adds a corner in the middle of the edge behind the selected one"));
    auto* remove = new QPushButton(Tr("Remove Corner"), box);
    remove->setObjectName(QStringLiteral("removeCorner"));
    auto* buttons = new QHBoxLayout;
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(table);
    layout->addLayout(buttons);
    for (auto* button : {add, remove}) {
        button->setAutoDefault(false);
        buttons->addWidget(button);
    }
    connect(table, &QTableWidget::itemChanged, &panel_, [this]() { emit panel_.ValueChanged(); });
    connect(add, &QPushButton::clicked, &panel_, [this, table]() {
        auto points = CornersOf(table, document::MillimetersIn(panel_.Unit()));
        const int row = std::clamp(table->currentRow(), 0, table->rowCount() - 2);
        const auto& a = points[static_cast<std::size_t>(row)];
        const auto& b = points[static_cast<std::size_t>(row) + 1];
        points.insert(points.begin() + row + 1, {(a.u + b.u) / 2.0, (a.v + b.v) / 2.0});
        SetCorners(table, points, document::MillimetersIn(panel_.Unit()));
        table->setCurrentCell(row + 1, 0);
        emit panel_.ValueChanged();
    });
    const auto update = [table, remove]() {
        const int row = table->currentRow();
        remove->setEnabled(table->rowCount() > 3 && row > 0 && row + 1 < table->rowCount());
    };
    connect(table, &QTableWidget::currentCellChanged, remove, update);
    connect(remove, &QPushButton::clicked, &panel_, [this, table, update]() {
        auto points = CornersOf(table, document::MillimetersIn(panel_.Unit()));
        const int row = table->currentRow();
        points.erase(points.begin() + row);
        SetCorners(table, points, document::MillimetersIn(panel_.Unit()));
        update();
        emit panel_.ValueChanged();
    });
    update();
    panel_.AddWidget(box);
    return box;
}

void FeatureForm::RocketFins() {
    auto* tube = Joins(Tr("On:"), Tr("Select the body tube that carries the fins"), true);
    const auto joint = JointOf(tube);
    // Fins of about 1.5 diameters suit most rockets as a start.
    const double size = joint ? joint->aftDiameter : 25.0;
    const double room = joint ? joint->length : 1.0e9;
    auto* kind = Choice(param::kKind, "type", Tr("Outline:"), {Tr("Trapezoid"), Tr("Ellipse"), Tr("Free")}, 0);
    Number(param::kCount, "count", Tr("Number of fins:"), Unit::Count, 3.0, 1.0, 12.0);
    auto* root = Positive(param::kRootChord, "rootChord", Tr("Length at the tube:"), Rounded(std::min(2.0 * size, 0.9 * room)));
    auto* tip = Length(param::kTipChord, "tipChord", Tr("Length at the tip:"), Rounded(1.2 * size), 0.0);
    auto* sweep = Length(param::kSweep, "sweep", Tr("Sweep of the front edge:"), Rounded(size));
    auto* span = Positive(param::kSpan, "span", Tr("Height:"), Rounded(1.4 * size));
    auto* corners = FinCorners(start_.polygon);
    auto* table = corners->findChild<QTableWidget*>();
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Length(param::kOffset, "offset", Tr("Distance from the back of the tube:"), 0.0, 0.0);
    Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 0.0);
    Choice(param::kEdge, "edge", Tr("Edges:"), {Tr("Square"), Tr("Rounded"), Tr("Airfoil")}, 0)
        ->setToolTip(Tr("Counts for the drag and the weight. The solid keeps square edges"));
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kBalsa);
    RocketWeight(true);
    OnRead([this, kind, table](FeatureNode& f) {
        f.polygon.clear();
        if (kind->currentIndex() == static_cast<int>(document::FinOutline::Free)) {
            f.polygon = CornersOf(table, document::MillimetersIn(panel_.Unit()));
        }
    });
    OnChange([=, this]() {
        const bool trapezoid = kind->currentIndex() == static_cast<int>(document::FinOutline::Trapezoid);
        const bool isFree = kind->currentIndex() == static_cast<int>(document::FinOutline::Free);
        if (isFree && table->rowCount() == 0) { // Starts from the trapezoid.
            SetCorners(table, {{0.0, 0.0},
                               {sweep->value(), span->value()},
                               {sweep->value() + std::max(1.0, tip->value()), span->value()},
                               {root->value(), 0.0}},
                       document::MillimetersIn(panel_.Unit()));
        }
        panel_.SetShown(corners, isFree);
        panel_.SetShown(root, !isFree);
        panel_.SetShown(span, !isFree);
        panel_.SetShown(tip, trapezoid);
        panel_.SetShown(sweep, trapezoid);
    });
}

void FeatureForm::RocketMotorMount() {
    const auto joint = JointOf(Joins(Tr("In:"), Tr("Select the body tube around the motor mount"), true));
    auto* motor = panel_.AddChoice(QStringLiteral("motorSize"), Tr("For motors of:"), {});
    constexpr double kPlay = 0.2; // So that the motor slides in
    constexpr double kWall = 0.5;
    double usual = 18.0; // Or the largest one below it that fits
    if (joint && usual + kPlay + 2.0 * kWall > joint->innerDiameter) {
        usual = 13.0;
    }
    for (const double size : {13.0, 18.0, 24.0, 29.0, 38.0, 54.0, 75.0, 98.0}) {
        motor->addItem(Tr("%1 mm").arg(size), size + kPlay);
    }
    motor->addItem(Tr("Another size"), 0.0);
    auto* inner = Positive(param::kInnerDiameter, "innerDiameter", Tr("Inside diameter:"), usual + kPlay);
    const auto show = [motor, inner]() {
        int index = motor->count() - 1;
        for (int i = 0; i + 1 < motor->count(); ++i) {
            if (std::abs(motor->itemData(i).toDouble() - inner->value()) < 1.0e-6) {
                index = i;
            }
        }
        const QSignalBlocker quiet(motor);
        motor->setCurrentIndex(index);
    };
    show();
    connect(motor, &QComboBox::currentIndexChanged, inner, [motor, inner](int index) {
        if (const double size = motor->itemData(index).toDouble(); size > 0.0) {
            inner->setValue(size);
        }
    });
    connect(inner, &QDoubleSpinBox::valueChanged, motor, show);
    Number(param::kMotorTubes, "motorTubes", Tr("Motors side by side:"), Unit::Count, 1.0, 1.0, 7.0);
    Positive(param::kThickness, "thickness", Tr("Wall:"), kWall);
    Positive(param::kLength, "length", Tr("Length:"), 70.0);
    Length(param::kOffset, "offset", Tr("Distance from the back of the tube:"), 0.0);
    Length(param::kOverhang, "overhang", Tr("Motor sticks out by:"), 5.0);
    RocketMaterial(param::kMaterial, "material", Tr("Tube material:"), rocketry::kCardboard);
    auto* rings = Number(param::kCount, "count", Tr("Centering rings:"), Unit::Count, 2.0, 0.0, 12.0);
    auto* thickness = Positive(param::kRingThickness, "ringThickness", Tr("Ring thickness:"), 3.0);
    RocketMaterial(param::kRingMaterial, "ringMaterial", Tr("Ring material:"), rocketry::kPlywood);
    RocketWeight();
    OnChange([=, this]() { panel_.SetShown(thickness, rings->value() > 0.5); });
}

void FeatureForm::RailButtons() {
    auto* tube = Joins(Tr("On:"), Tr("Select the body tube that carries the rail buttons"), true);
    const auto joint = JointOf(tube);
    struct Size {
        double outer, inner, height, base, rim;
    };
    // The small and the large button in the parts database of OpenRocket, in millimeters
    static constexpr std::array kSizes{Size{9.525, 6.35, 7.62, 1.27, 3.175}, Size{12.7, 6.35, 14.351, 1.27, 3.175}};
    const auto& first = kSizes.front();
    auto* ready = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"),
                                   {Tr("Small, for 1010 rails"), Tr("Large, for 1515 rails"), Tr("Own size")});
    auto* outer = Positive(param::kOuterDiameter, "outerDiameter", Tr("Outside diameter:"), first.outer);
    auto* inner = Positive(param::kInnerDiameter, "innerDiameter", Tr("Diameter in the slot:"), first.inner);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), first.height);
    auto* base = Positive(param::kBaseThickness, "baseThickness", Tr("Thickness of the base:"), first.base);
    auto* rim = Positive(param::kRimThickness, "rimThickness", Tr("Thickness of the rim:"), first.rim);
    const auto show = [=]() {
        const auto is = [](const QDoubleSpinBox* field, double value) { return std::abs(field->value() - value) < 0.006; };
        const auto it = std::ranges::find_if(kSizes, [&](const Size& s) {
            return is(outer, s.outer) && is(inner, s.inner) && is(height, s.height) && is(base, s.base) && is(rim, s.rim);
        });
        const QSignalBlocker quiet(ready);
        ready->setCurrentIndex(static_cast<int>(it - kSizes.begin()));
    };
    show();
    connect(ready, &QComboBox::currentIndexChanged, outer, [=](int index) {
        if (index < 0 || index >= static_cast<int>(kSizes.size())) {
            return;
        }
        const Size& s = kSizes[static_cast<std::size_t>(index)];
        outer->setValue(s.outer);
        inner->setValue(s.inner);
        height->setValue(s.height);
        base->setValue(s.base);
        rim->setValue(s.rim);
        show();
    });
    for (auto* field : {outer, inner, height, base, rim}) {
        connect(field, &QDoubleSpinBox::valueChanged, ready, show);
    }
    auto* count = Number(param::kCount, "count", Tr("Number of buttons:"), Unit::Count, 2.0, 1.0, 6.0);
    auto* spacing = Positive(param::kSpacing, "spacing", Tr("Distance between them:"),
                             joint ? Rounded(0.5 * joint->length) : 100.0);
    Length(param::kOffset, "offset", Tr("Last one from the back of the tube:"),
           joint ? Rounded(std::min(30.0, 0.2 * joint->length)) : 30.0, 0.0)
        ->setToolTip(Tr("Counts to the middle of the button"));
    Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 60.0)->setToolTip(Tr("60° lies between two of three fins"));
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kAcetal);
    RocketWeight();
    panel_.findChild<QDoubleSpinBox*>(QStringLiteral("mass"))
        ->setToolTip(Tr("Of all buttons with their screws. 0 takes the calculated weight without screws"));
    OnChange([=, this]() { panel_.SetShown(spacing, count->value() > 1.5); });
    OnRead([](FeatureNode& f) { f.parameters[param::kKind] = static_cast<double>(document::RocketGuideKind::Buttons); });
}

void FeatureForm::RocketLug() {
    if (Value(param::kKind, 0.0) == static_cast<double>(document::RocketGuideKind::Buttons)) {
        RailButtons();
        return;
    }
    auto* tube = Joins(Tr("On:"), Tr("Select the body tube that carries the launch lug"), true);
    const auto joint = JointOf(tube);
    ReadyPart(rocketry::CatalogKind::Lug);
    Positive(param::kInnerDiameter, "innerDiameter", Tr("Inside diameter:"), 4.0);
    Positive(param::kThickness, "thickness", Tr("Wall:"), 0.4);
    Positive(param::kLength, "length", Tr("Length:"), 30.0);
    Length(param::kOffset, "offset", Tr("Distance from the back of the tube:"),
           joint ? Rounded(std::max(0.0, 0.5 * (joint->length - 30.0))) : 60.0, 0.0);
    Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 60.0)->setToolTip(Tr("60° lies between two of three fins"));
    RocketMaterial(param::kMaterial, "material", Tr("Material:"), rocketry::kCardboard);
    RocketWeight(true);
}

void FeatureForm::RocketLoad() {
    using document::RocketLoadKind;
    auto* host = Joins(Tr("In:"), Tr("Select the tube or the nose cone that holds it"), true);
    const auto joint = JointOf(host);
    const double room = joint ? joint->length : 1.0e9;
    ReadyPart(rocketry::CatalogKind::Parachute);
    auto* kind = Choice(param::kKind, "type", Tr("Type:"),
                        {Tr("Parachute"), Tr("Electronics"), Tr("Ballast"), Tr("Something else")}, 0);
    Number(param::kMass, "mass", Tr("Weight in grams:"), Unit::Ratio, 5.0, 0.001, 1.0e6);
    Length(param::kLength, "length", Tr("Length it takes up:"), Rounded(std::min(40.0, 0.4 * room)), 0.0);
    Length(param::kOffset, "offset", Tr("Distance from the front of the part:"), Rounded(std::min(30.0, 0.3 * room)), 0.0);
    auto* canopy = Positive(param::kCanopy, "canopy", Tr("Diameter when open:"), 300.0);
    auto* drag = Number(param::kDragCoefficient, "dragCoefficient", Tr("Drag coefficient:"), Unit::Ratio, 0.8, 0.05, 3.0);
    auto* opens = Choice(param::kOpensAt, "opensAt", Tr("Opens:"),
                         {Tr("As set in Rocket Flight"), Tr("At the top"), Tr("At a height on the way down")}, 0);
    opens->setToolTip(Tr(
        "With an altimeter, a small parachute at the top and a large one lower down keep the wind from carrying "
        "the rocket far away"));
    auto* height = OpenHeight();
    auto* delay = Number(param::kOpenDelay, "openDelay", Tr("Later by (seconds):"), Unit::Ratio, 0.0, 0.0, 60.0);
    OnChange([=, this]() {
        const bool parachute = kind->currentIndex() == static_cast<int>(RocketLoadKind::Parachute);
        panel_.SetShown(canopy, parachute);
        panel_.SetShown(drag, parachute);
        panel_.SetShown(opens, parachute);
        panel_.SetShown(height, parachute && opens->currentIndex() == static_cast<int>(rocketry::ParachuteOpening::Height));
        panel_.SetShown(delay, parachute);
    });
}

ValueBox* FeatureForm::OpenHeight() {
    const FlightUnits units(panel_.Unit());
    const QString label = Tr("Height above the launch site:");
    if (!units.InFeet()) {
        auto* box = Number(param::kOpenHeight, "openHeight", label, Unit::Ratio, 150.0, 0.0, 1.0e5);
        box->ShowAsNumber(QLatin1Char(' ') + units.HeightSymbol());
        box->setSingleStep(10.0);
        return box;
    }
    const double stored = Value(param::kOpenHeight, 500.0 * units.MetersInHeight());
    auto* box = panel_.AddNumber(QStringLiteral("openHeight"), label,
                                 QLatin1Char(' ') + units.HeightSymbol(), stored / units.MetersInHeight(), 0.0, 1.0e5, 0);
    box->setSingleStep(50.0);
    OnRead([box, stored, units, shown = box->value()](FeatureNode& f) {
        if (box->value() == shown) {
            f.parameters[param::kOpenHeight] = stored;
            return;
        }
        f.parameters[param::kOpenHeight] = box->value() * units.MetersInHeight();
        f.formulas.erase(param::kOpenHeight); // It counts in meters.
    });
    return box;
}

} // namespace spark3d::ui::desktop
