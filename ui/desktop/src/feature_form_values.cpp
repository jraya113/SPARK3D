// Plain fields for the numbers of features without inputs of their own. See feature_form.hpp.
#include "feature_form.hpp"

#include "feature_form_loft.hpp"

#include <initializer_list>
#include <map>
#include <numbers>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// How to show one numeric parameter of a feature for editing.
struct ParameterView {
    enum class Unit { Length, Angle, Radians, Ratio, Count, Choice, Hidden };
    QString label;
    Unit unit = Unit::Length;
    QStringList choices;
};

ParameterView ViewOf(FeatureType type, const std::string& name) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    using Unit = ParameterView::Unit;
    namespace param = document::param;
    if (name == param::kKind) {
        switch (type) {
        case FeatureType::Hole:
            return {tr("Type:"), Unit::Choice,
                    {tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance for a metric screw")}};
        case FeatureType::Fastener:
            return {tr("Fastener:"), Unit::Choice,
                    {tr("Hex Bolt"), tr("Socket Head Cap Screw"), tr("Hex Nut"), tr("Flat Washer")}};
        case FeatureType::Mate: return {tr("Type:"), Unit::Choice, {tr("Mate"), tr("Flush"), tr("Angle")}};
        case FeatureType::Joint:
            return {tr("Type:"), Unit::Choice, {tr("Rigid"), tr("Rotational"), tr("Slider"), tr("Cylindrical")}};
        default: return {{}, Unit::Hidden, {}};
        }
    }
    const std::map<std::string, ParameterView> known{
        {param::kThroughAll, {tr("Extent:"), Unit::Choice, {tr("To a depth"), tr("Through all")}}},
        {param::kSide,
         {tr("Direction:"), Unit::Choice,
          {tr("Out of the sketch plane"), tr("Into the sketch plane"), tr("Both ways")}}},
        {param::kStandard, {tr("Standard:"), Unit::Choice, {tr("ISO"), tr("ANSI")}}},
        {param::kPlane, {tr("Plane:"), Unit::Choice, {tr("YZ Plane"), tr("XZ Plane"), tr("XY Plane")}}},
        {param::kAxis, {tr("Axis:"), Unit::Choice, {tr("X Axis"), tr("Y Axis"), tr("Z Axis")}}},
        {param::kAxisLine, {{}, Unit::Hidden, {}}}, // Chosen from the lines of the sketch
        {param::kAngleRadians, {tr("Angle:"), Unit::Radians, {}}},
        {param::kAngleDeg, {tr("Angle:"), Unit::Angle, {}}},
        {param::kHeadAngleDeg, {tr("Head angle:"), Unit::Angle, {}}},
        {param::kKFactor, {tr("K-Factor:"), Unit::Ratio, {}}},
        {param::kCount, {tr("Count:"), Unit::Count, {}}},
        {param::kCountX, {tr("Count X:"), Unit::Count, {}}},
        {param::kCountY, {tr("Count Y:"), Unit::Count, {}}},
        {param::kDx, {tr("X:"), Unit::Length, {}}},
        {param::kDy, {tr("Y:"), Unit::Length, {}}},
        {param::kDz, {tr("Z:"), Unit::Length, {}}},
        {param::kWidth, {tr("Width:"), Unit::Length, {}}},
        {param::kHeight, {tr("Height:"), Unit::Length, {}}},
        {param::kDistance, {tr("Distance:"), Unit::Length, {}}},
        {param::kRadius, {tr("Radius:"), Unit::Length, {}}},
        {param::kRadiusBottom, {tr("Bottom radius:"), Unit::Length, {}}},
        {param::kRadiusTop, {tr("Top radius:"), Unit::Length, {}}},
        {param::kMajorRadius, {tr("Major radius:"), Unit::Length, {}}},
        {param::kMinorRadius, {tr("Minor radius:"), Unit::Length, {}}},
        {param::kOffset, {tr("Offset:"), Unit::Length, {}}},
        {param::kThickness, {tr("Thickness:"), Unit::Length, {}}},
        {param::kDepth, {tr("Depth:"), Unit::Length, {}}},
        {param::kLength, {tr("Length:"), Unit::Length, {}}},
        {param::kRise, {tr("Rise:"), Unit::Length, {}}},
        {param::kPitch, {tr("Pitch:"), Unit::Length, {}}},
        {param::kDiameter, {tr("Diameter:"), Unit::Length, {}}},
        {param::kHeadDiameter, {tr("Head diameter:"), Unit::Length, {}}},
        {param::kHeadDepth, {tr("Head depth:"), Unit::Length, {}}},
        {param::kOffsetU, {tr("Offset, 1st direction:"), Unit::Length, {}}},
        {param::kOffsetV, {tr("Offset, 2nd direction:"), Unit::Length, {}}},
        {param::kSpacingX, {tr("Spacing X:"), Unit::Length, {}}},
        {param::kSpacingY, {tr("Spacing Y:"), Unit::Length, {}}},
        {param::kBendRadius, {tr("Bend radius:"), Unit::Length, {}}},
        {param::kGap, {tr("Gap:"), Unit::Length, {}}},
    };
    const auto it = known.find(name);
    return it == known.end() ? ParameterView{QString::fromStdString(name) + QLatin1Char(':'), Unit::Ratio, {}}
                             : it->second;
}

} // namespace

bool FeatureForm::Values() {
    using View = ParameterView::Unit;
    bool any = false;
    for (const auto allowed : document::AllowedParameters(start_.type)) {
        const auto it = start_.parameters.find(std::string(allowed));
        if (it == start_.parameters.end()) {
            continue;
        }
        const char* name = allowed.data(); // A literal from feature_params.hpp
        const ParameterView view = ViewOf(start_.type, it->first);
        if (view.unit == View::Hidden) {
            continue;
        }
        any = true;
        switch (view.unit) {
        case View::Choice: Choice(name, name, view.label, view.choices, 0); break;
        case View::Count: Count(name, name, view.label, 1); break;
        case View::Ratio: Number(name, name, view.label, Unit::Ratio, 0.0, -kReach, kReach); break;
        case View::Angle: Angle(name, name, view.label, 0.0); break;
        case View::Radians: {
            constexpr double kDegrees = 180.0 / std::numbers::pi;
            const auto* angle = panel_.AddAngle(QString::fromLatin1(name), view.label, it->second * kDegrees, -360.0, 360.0);
            OnRead([name, angle, shown = angle->value()](FeatureNode& f) {
                if (angle->value() != shown) {
                    f.parameters[name] = angle->value() / kDegrees;
                }
            });
            break;
        }
        case View::Length:
        case View::Hidden: Length(name, name, view.label, 0.0); break;
        }
    }
    using document::FeatureType;
    const auto type = start_.type;
    if (type == FeatureType::Box || type == FeatureType::Cylinder || type == FeatureType::Sphere || type == FeatureType::Cone ||
        type == FeatureType::Torus) {
        const QString place = type == FeatureType::Box ? Tr("Corner at %1:") : Tr("Center at %1:");
        const auto* x = panel_.AddLength(QStringLiteral("x"), place.arg(QLatin1Char('X')), start_.origin.x, -kReach, kReach);
        const auto* y = panel_.AddLength(QStringLiteral("y"), place.arg(QLatin1Char('Y')), start_.origin.y, -kReach, kReach);
        const auto* z = panel_.AddLength(QStringLiteral("z"), place.arg(QLatin1Char('Z')), start_.origin.z, -kReach, kReach);
        OnRead([x, y, z](FeatureNode& f) { f.origin = {x->value(), y->value(), z->value()}; });
        any = true;
    }
    return any;
}

} // namespace spark3d::ui::desktop
