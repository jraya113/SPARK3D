#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/sketch/sketch_solver.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace spark3d::bim_engines {

namespace {

using bim::Result;
using kernel::KernelAdapter;

constexpr double kMillimeters = 1000.0; // In a meter. The kernel works in millimeters

/// A straight piece of wall, from one distance along it to another
kernel::Result<kernel::Shape> Block(const bim::Vec3& start, const bim::Vec3& along, double from, double to, double halfWidth, double bottom,
                                    double height) {
    const auto corner = [&](double distance, double side) {
        return kernel::Vec2{(start.x + along.x * distance - along.y * side) * kMillimeters,
                            (start.y + along.y * distance + along.x * side) * kMillimeters};
    };
    kernel::Plane3 plane;
    plane.origin.z = bottom * kMillimeters;
    const auto face =
        KernelAdapter::MakePolygonFace({corner(from, -halfWidth), corner(to, -halfWidth), corner(to, halfWidth), corner(from, halfWidth)}, plane);
    return face ? KernelAdapter::Extrude(face.value, {0.0, 0.0, 1.0}, height * kMillimeters) : face;
}

/// Adds one constraint, such as "distance 0 1 5.5". Returns what is wrong with it, or nothing.
std::string AddConstraint(sketch::SketchSolver& solver, sketch::EntityId plane, const std::vector<sketch::EntityId>& points,
                          const std::string& text) {
    struct Kind {
        std::size_t points;
        bool value;
    };
    static const std::map<std::string, Kind> kinds{{"fixed", {1, false}},         {"horizontal", {2, false}}, {"vertical", {2, false}},
                                                   {"distance", {2, true}},       {"parallel", {4, false}},   {"perpendicular", {4, false}},
                                                   {"equal", {4, false}},         {"angle", {4, true}}};
    std::istringstream in(text);
    std::string word;
    in >> word;
    const auto kind = kinds.find(word);
    if (kind == kinds.end()) {
        return "There is no constraint \"" + word + "\".";
    }
    std::vector<sketch::EntityId> p;
    for (std::size_t i = 0; i < kind->second.points; ++i) {
        std::size_t index = 0;
        if (!(in >> index) || index >= points.size()) {
            return "\"" + text + "\" needs " + std::to_string(kind->second.points) + " points of the sketch.";
        }
        p.push_back(points[index]);
    }
    double value = 0.0;
    if (kind->second.value && !(in >> value)) {
        return "\"" + text + "\" needs a number at its end.";
    }
    if (word == "fixed") {
        solver.AddFixedPoint(p[0], plane);
    } else if (word == "horizontal") {
        solver.AddHorizontal(p[0], p[1], plane);
    } else if (word == "vertical") {
        solver.AddVertical(p[0], p[1], plane);
    } else if (word == "distance") {
        solver.AddDistance(p[0], p[1], value, plane);
    } else {
        const auto a = solver.AddLine2D(plane, p[0], p[1]);
        const auto b = solver.AddLine2D(plane, p[2], p[3]);
        if (word == "parallel") {
            solver.AddParallel(a, b, plane);
        } else if (word == "perpendicular") {
            solver.AddPerpendicular(a, b, plane);
        } else if (word == "equal") {
            solver.AddEqualLength(a, b, plane);
        } else {
            solver.AddAngle(a, b, value, plane);
        }
    }
    return {};
}

class BrepBridge final : public bim::IBrepSketchBridge {
public:
    Result<bim::RenderMeshNode> TessellateBrepWallWithOpening(const bim::Vec3& start, const bim::Vec3& end, double thickness, double height,
                                                              double openingWidth, double openingHeight, double openingOffset) override {
        using Answer = Result<bim::RenderMeshNode>;
        const double length = std::hypot(end.x - start.x, end.y - start.y);
        if (!(length > 0.0) || !(thickness > 0.0) || !(height > 0.0)) {
            return Answer::Failure("A wall needs a length, a thickness and a height.");
        }
        const bim::Vec3 along{(end.x - start.x) / length, (end.y - start.y) / length, 0.0};
        auto wall = Block(start, along, 0.0, length, thickness / 2.0, start.z, height);
        if (wall && openingWidth > 0.0 && openingHeight > 0.0) {
            if (openingOffset < 0.0 || openingOffset + openingWidth > length || openingHeight > height) {
                return Answer::Failure("The opening does not fit into the wall.");
            }
            const auto hole = Block(start, along, openingOffset, openingOffset + openingWidth, thickness, start.z - 0.1, openingHeight + 0.1);
            wall = hole ? KernelAdapter::Boolean(wall.value, hole.value, kernel::BooleanOp::Cut) : hole;
        }
        if (!wall) {
            return Answer::Failure(wall.error);
        }
        const auto mesh = io::IoPipeline::TessellateShape(wall.value);
        if (!mesh) {
            return Answer::Failure(mesh.error);
        }
        return Answer::Success(ToNode(mesh.value));
    }

    Result<bool> Solve2DSketchConstraints(std::vector<bim::Vec3>& controlPoints, const std::vector<std::string>& constraints) override {
        sketch::SketchSolver solver;
        const auto plane = solver.AddWorkplane({}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
        std::vector<sketch::EntityId> points;
        for (const auto& p : controlPoints) {
            points.push_back(solver.AddPoint2D(plane, p.x, p.y));
        }
        for (const auto& constraint : constraints) {
            if (const std::string wrong = AddConstraint(solver, plane, points, constraint); !wrong.empty()) {
                return Result<bool>::Failure(wrong);
            }
        }
        const auto solved = solver.Solve();
        if (!solved.Ok()) {
            return Result<bool>::Failure(solved.message.empty() ? "The constraints contradict each other." : solved.message);
        }
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto at = solver.GetPoint2D(points[i]);
            controlPoints[i].x = at.u;
            controlPoints[i].y = at.v;
        }
        return Result<bool>::Success(true);
    }

private:
    static bim::RenderMeshNode ToNode(const io::TriangleMesh& mesh) {
        bim::RenderMeshNode node;
        node.name = "Wall";
        node.type = bim::IfcElementType::Wall;
        const auto bounds = io::IoPipeline::ComputeMeshBounds(mesh);
        node.clippedBounds = {{bounds.min.x / kMillimeters, bounds.min.y / kMillimeters, bounds.min.z / kMillimeters},
                              {bounds.max.x / kMillimeters, bounds.max.y / kMillimeters, bounds.max.z / kMillimeters}};
        for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
            const auto& p = mesh.positions[i];
            const auto n = i < mesh.normals.size() ? mesh.normals[i] : std::array<float, 3>{0.0F, 0.0F, 1.0F};
            node.vertices.push_back({{p[0] / kMillimeters, p[1] / kMillimeters, p[2] / kMillimeters}, {n[0], n[1], n[2]}});
        }
        for (const auto& t : mesh.triangles) {
            node.indices.insert(node.indices.end(), t.begin(), t.end());
        }
        return node;
    }
};

} // namespace

std::unique_ptr<bim::IBrepSketchBridge> MakeBrepBridge() {
    return std::make_unique<BrepBridge>();
}

} // namespace spark3d::bim_engines
