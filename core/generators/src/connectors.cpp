#include "spark3d/generators/connectors.hpp"

#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <numbers>
#include <sstream>
#include <vector>

namespace spark3d::generators {

namespace {

using kernel::ProfileCurve;
using kernel::Result;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;

constexpr double kFrontShare = 0.6; // Of the length, with the holes for the contacts
constexpr double kRearShare = 0.25; // Where the bundle comes in

ProfileCurve Circle(const Vec2& center, double diameter) {
    return {SketchCurveKind::Circle, {center}, 0.5 * diameter};
}

std::vector<ProfileCurve> Rectangle(double width, double height) {
    const double u = 0.5 * width;
    const double v = 0.5 * height;
    const std::vector<Vec2> corners{{-u, -v}, {u, -v}, {u, v}, {-u, v}};
    std::vector<ProfileCurve> sides;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        sides.push_back({SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}});
    }
    return sides;
}

/// The places of the contacts, around the middle.
std::vector<Vec2> Contacts(const ConnectorSpec& spec) {
    std::vector<Vec2> places;
    if (spec.kind == ConnectorKind::Round) {
        // Rings of 6, 12, 18 around one in the middle. Up to six sit in one ring.
        if (spec.wires == 1 || spec.wires > 6) {
            places.push_back({0.0, 0.0});
        }
        for (int ring = 1; static_cast<int>(places.size()) < spec.wires; ++ring) {
            const int left = spec.wires - static_cast<int>(places.size());
            const int count = std::min(6 * ring, left);
            for (int i = 0; i < count; ++i) {
                const double angle = 2.0 * std::numbers::pi * i / count;
                places.push_back({ring * spec.pitch * std::cos(angle), ring * spec.pitch * std::sin(angle)});
            }
        }
        return places;
    }
    const int rows = spec.kind == ConnectorKind::TwoRows ? 2 : 1;
    const int columns = (spec.wires + rows - 1) / rows;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            places.push_back({(column - 0.5 * (columns - 1)) * spec.pitch, (row - 0.5 * (rows - 1)) * spec.pitch});
        }
    }
    return places;
}

} // namespace

double ConnectorLength(double pitch) {
    return 5.5 * pitch;
}

double ConnectorDepth(double pitch) {
    return (1.0 - kRearShare) * ConnectorLength(pitch);
}

std::string ConnectorName(const ConnectorSpec& spec) {
    std::ostringstream name;
    name.imbue(std::locale::classic());
    if (spec.kind == ConnectorKind::Round) {
        name << "Round connector " << spec.wires;
    } else if (spec.kind == ConnectorKind::TwoRows) {
        name << "Connector 2 x " << (spec.wires + 1) / 2;
    } else {
        name << "Connector " << spec.wires;
    }
    name << ", " << std::round(spec.pitch * 100.0) / 100.0 << " mm";
    return name.str();
}

Result<Shape> MakeConnector(const ConnectorSpec& spec, const Vec3& front, const Vec3& out) {
    if (spec.kind == ConnectorKind::None || spec.wires < 1 || spec.pitch <= 0.0 || spec.cable <= 0.0) {
        return Result<Shape>::Failure("A connector needs a pitch and at least one wire");
    }
    const double length = ConnectorLength(spec.pitch);
    const double wall = std::max(0.8, 0.4 * spec.pitch);
    const double least = spec.cable + 2.0 * wall; // Around the bundle
    const auto contacts = Contacts(spec);
    const Vec3 across = std::abs(out.z) < 0.9 ? Vec3{-out.y, out.x, 0.0} : Vec3{1.0, 0.0, 0.0};

    std::vector<ProfileCurve> outline;
    std::vector<ProfileCurve> collar; // The wider part at the back, by which the plug is held
    if (spec.kind == ConnectorKind::Round) {
        double reach = 0.0;
        for (const auto& c : contacts) {
            reach = std::max(reach, std::hypot(c.u, c.v));
        }
        const double diameter = std::max(2.0 * reach + spec.pitch + wall, least);
        outline = {Circle({0.0, 0.0}, diameter)};
        collar = {Circle({0.0, 0.0}, diameter + 2.0 * wall)};
    } else {
        double width = 0.0;
        double height = 0.0;
        for (const auto& c : contacts) {
            width = std::max(width, 2.0 * c.u);
            height = std::max(height, 2.0 * c.v);
        }
        width = std::max(width + spec.pitch, least);
        height = std::max(height + spec.pitch, least);
        outline = Rectangle(width, height);
        collar = Rectangle(width + wall, height + wall);
    }

    const auto block = [&](std::vector<ProfileCurve> curves, double from, double to) {
        const Vec3 origin{front.x - from * out.x, front.y - from * out.y, front.z - from * out.z};
        const auto face = kernel::MakeProfileFaces(curves, {origin, out, across});
        const double depth = from - to;
        return face ? kernel::ExtrudeFaces(face.value, {depth * out.x, depth * out.y, depth * out.z}) : face;
    };
    auto withHoles = outline;
    for (const auto& c : contacts) {
        withHoles.push_back(Circle(c, 0.4 * spec.pitch));
    }
    auto withCable = collar;
    withCable.push_back(Circle({0.0, 0.0}, spec.cable));
    std::vector<Shape> solids;
    for (const auto& part : {block(withHoles, kFrontShare * length, 0.0),
                             block(collar, ConnectorDepth(spec.pitch), kFrontShare * length),
                             block(withCable, length, ConnectorDepth(spec.pitch))}) {
        if (!part) {
            return part;
        }
        solids.push_back(part.value);
    }
    return kernel::UniteSolids(solids);
}

} // namespace spark3d::generators
