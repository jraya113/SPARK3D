// The names and descriptions that people read.
#include "spark3d/simulation/study.hpp"

#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <locale>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

namespace spark3d::simulation {

const char* TitleOf(StudyKind kind) {
    switch (kind) {
    case StudyKind::Stress: return "Stress";
    case StudyKind::Vibration: return "Vibration";
    case StudyKind::Buckling: return "Buckling";
    case StudyKind::Heat: return "Heat";
    case StudyKind::HeatStress: return "Heat and stress";
    case StudyKind::Flow: return "Flow";
    case StudyKind::Warping: return "Warping in 3D printing";
    case StudyKind::Impact: return "Impact";
    case StudyKind::Cooling: return "Cooling with air";
    case StudyKind::Fatigue: return "Fatigue";
    }
    return "";
}

const char* TitleOf(SupportKind kind) {
    switch (kind) {
    case SupportKind::Fixed: return "Fixed";
    case SupportKind::Frictionless: return "Frictionless";
    case SupportKind::Pin: return "Pin";
    case SupportKind::Displacement: return "Displacement";
    }
    return "";
}

const char* TitleOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force: return "Force";
    case LoadKind::Pressure: return "Pressure";
    case LoadKind::Bearing: return "Bearing Load";
    case LoadKind::Moment: return "Moment";
    case LoadKind::Gravity: return "Gravity";
    case LoadKind::Spin: return "Spin";
    case LoadKind::Warming: return "Warming";
    case LoadKind::Temperature: return "Temperature";
    case LoadKind::HeatFlow: return "Heat Flow";
    case LoadKind::Convection: return "Convection";
    case LoadKind::HeatSource: return "Heat Source";
    case LoadKind::HeatSpot: return "Heat Spot";
    case LoadKind::Wind: return "Wind";
    case LoadKind::FlowSpeed: return "Flow Speed";
    case LoadKind::FlowVolume: return "Flow Volume";
    case LoadKind::FlowPressure: return "Flow Pressure";
    case LoadKind::Speed: return "Impact";
    case LoadKind::Fan: return "Fan";
    case LoadKind::Preload: return "Bolt Preload";
    }
    return "";
}

const char* TitleOf(ContactKind kind) {
    switch (kind) {
    case ContactKind::Glued: return "Glued";
    case ContactKind::Sliding: return "Sliding";
    case ContactKind::Touching: return "Touching";
    case ContactKind::None: return "No contact";
    }
    return "";
}

const char* UnitOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force:
    case LoadKind::Bearing:
    case LoadKind::Preload: return "N";
    case LoadKind::Pressure: return "MPa";
    case LoadKind::Moment: return "N m";
    case LoadKind::Gravity: return "m/s\u00B2";
    case LoadKind::Spin: return "rpm";
    case LoadKind::Warming: return "K";
    case LoadKind::Temperature: return "\u00B0C";
    case LoadKind::HeatFlow:
    case LoadKind::HeatSource:
    case LoadKind::HeatSpot: return "W";
    case LoadKind::Convection: return "W/(m\u00B2 K)";
    case LoadKind::Wind:
    case LoadKind::Speed:
    case LoadKind::FlowSpeed: return "m/s";
    case LoadKind::FlowVolume: return "L/min";
    case LoadKind::FlowPressure: return "kPa";
    case LoadKind::Fan: return "m\u00B3/h";
    }
    return "";
}

std::string NumberText(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (const double size = std::abs(value); size >= 9999.5 && size < 1.0e7) { // 22030 reads better than 2.203e+04
        const double step = std::pow(10.0, std::floor(std::log10(size)) - 3.0);
        out << std::fixed << std::setprecision(0) << std::round(value / step) * step;
    } else {
        out << std::setprecision(4) << value;
    }
    return out.str();
}

std::string Describe(const Support& support) {
    const auto faces = std::to_string(support.faceIds.size()) + (support.faceIds.size() == 1 ? " face" : " faces");
    std::string text;
    const auto add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
    if (support.kind == SupportKind::Pin) {
        if (support.holdsRadial) {
            add("held across the axis");
        }
        if (support.holdsAxial) {
            add("held along the axis");
        }
        if (support.holdsTurning) {
            add("cannot turn");
        }
    }
    if (support.kind == SupportKind::Displacement) {
        for (std::size_t i = 0; i < 3; ++i) {
            if (support.displacement[i]) {
                add(std::string(1, "XYZ"[i]) + " " + NumberText(*support.displacement[i]) + " mm");
            }
        }
    }
    add("on " + faces);
    return text;
}

std::string Describe(const Load& load) {
    std::string text = NumberText(load.magnitude) + " " + UnitOf(load.kind);
    const bool directed = load.kind == LoadKind::Force || load.kind == LoadKind::Bearing || load.kind == LoadKind::Gravity ||
                          load.kind == LoadKind::Wind || load.kind == LoadKind::Speed || load.kind == LoadKind::Fan;
    const bool turning = load.kind == LoadKind::Moment || load.kind == LoadKind::Spin;
    if ((directed || turning) && load.along == LoadDirection::Vector) {
        text += (directed ? " along (" : " around (") + NumberText(load.direction.x) + ", " + NumberText(load.direction.y) +
                ", " + NumberText(load.direction.z) + ")";
    }
    if (load.kind == LoadKind::Speed) {
        text += load.hitsFloor ? " onto a hard floor" : load.bodyId.empty() ? "" : " of " + load.bodyId;
    }
    if (load.kind == LoadKind::Convection) {
        text += " to " + NumberText(load.ambient) + " \u00B0C";
    }
    if (load.kind == LoadKind::HeatSpot) {
        return text + " in a spot of " + NumberText(load.diameter) + " mm at (" + NumberText(load.at.x) + ", " +
               NumberText(load.at.y) + ", " + NumberText(load.at.z) + ")";
    }
    if (load.kind == LoadKind::Fan) {
        text += ", with a diameter of " + NumberText(load.diameter) + " mm";
    }
    if (NeedsFaces(load.kind)) {
        text += " on " + std::to_string(load.faceIds.size()) + (load.faceIds.size() == 1 ? " face" : " faces");
    }
    return text;
}

std::string Describe(const Contact& contact) {
    std::string text = TitleOf(contact.kind);
    if (contact.kind == ContactKind::Touching && contact.friction > 0.0) {
        text += " with a friction of " + NumberText(contact.friction);
    }
    return text + " between " + contact.bodyIds[0] + " and " + contact.bodyIds[1];
}

} // namespace spark3d::simulation
