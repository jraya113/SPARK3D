#include "ifc_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr int kDeepest = 12;       // Shapes in shapes
constexpr int kDeepestPlace = 100; // Placements in placements

Vec3 operator+(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 operator*(const Vec3& a, double f) {
    return {a.x * f, a.y * f, a.z * f};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Unit(const Vec3& a, const Vec3& instead) {
    const double length = std::sqrt(Dot(a, a));
    return length > 1e-12 ? a * (1.0 / length) : instead;
}

/// Right-angled axes from the main one and one that shows roughly where x is
Frame Axes(const Vec3& origin, const Vec3& main, const Vec3& roughX) {
    Frame out;
    out.origin = origin;
    out.z = Unit(main, {0.0, 0.0, 1.0});
    const Vec3 other = std::abs(out.z.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
    const Vec3 instead = Unit(other + out.z * -Dot(other, out.z), other);
    out.x = Unit(roughX + out.z * -Dot(roughX, out.z), instead);
    out.y = Cross(out.z, out.x);
    return out;
}

int IdAt(const std::vector<StepValue>& values, std::size_t index) {
    return index < values.size() ? values[index].id : 0;
}

double NumberAt(const std::vector<StepValue>& values, std::size_t index, double instead = 0.0) {
    return index < values.size() && values[index].IsNumber() ? values[index].number : instead;
}

/// Fills a flat face in space. The first loop is its edge, the others are holes.
void AddFace(const std::vector<std::vector<Vec3>>& loops, ElementMesh& mesh) {
    Vec3 normal{};
    for (std::size_t i = 0; i < loops.front().size(); ++i) {
        normal = normal + Cross(loops.front()[i], loops.front()[(i + 1) % loops.front().size()]);
    }
    const Frame plane = Axes({}, normal, {});
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    std::vector<Loop> flat;
    for (const auto& loop : loops) {
        auto& points = flat.emplace_back();
        for (const auto& p : loop) {
            points.push_back({Dot(p, plane.x), Dot(p, plane.y)});
            mesh.points.push_back(p);
        }
    }
    for (const auto& t : TrianglesOf(flat)) {
        mesh.triangles.push_back({first + t[0], first + t[1], first + t[2]});
    }
}

/// 3 for the body, 2 for something unknown, 1 for a box around it, 0 for what is no solid
int RankOf(std::string_view name) {
    if (name == "Body" || name == "Body-FallBack") {
        return 3;
    }
    if (name == "Box") {
        return 1;
    }
    for (const std::string_view other : {"Axis", "FootPrint", "Plan", "Annotation", "Profile", "Clearance", "Reference", "Lighting", "CoG"}) {
        if (name == other) {
            return 0;
        }
    }
    return 2;
}

} // namespace

Vec3 Frame::Point(const Vec3& p) const {
    return origin + x * p.x + y * p.y + z * p.z;
}

Frame Frame::Inside(const Frame& inner) const {
    const auto turn = [this](const Vec3& v) { return x * v.x + y * v.y + z * v.z; };
    return {turn(inner.x), turn(inner.y), turn(inner.z), Point(inner.origin)};
}

Vec3 IfcShapes::Numbers(int id) const {
    const auto values = step_.ValueOf(id, 0).items;
    return {NumberAt(values, 0), NumberAt(values, 1), NumberAt(values, 2)};
}

Frame IfcShapes::AxesOf(int id) const {
    const auto values = step_.ValuesOf(id);
    const Vec3 origin = Numbers(IdAt(values, 0));
    if (step_.TypeOf(id) == "IFCAXIS2PLACEMENT2D") {
        return Axes(origin, {0.0, 0.0, 1.0}, Numbers(IdAt(values, 1)));
    }
    return Axes(origin, Numbers(IdAt(values, 1)), Numbers(IdAt(values, 2)));
}

Frame IfcShapes::OperatorOf(int id) const {
    const auto values = step_.ValuesOf(id); // Axis1, Axis2, LocalOrigin, Scale, Axis3, Scale2, Scale3
    Frame out = Axes(Numbers(IdAt(values, 2)), Numbers(IdAt(values, 4)), Numbers(IdAt(values, 0)));
    if (const int second = IdAt(values, 1); second != 0 && Dot(out.y, Numbers(second)) < 0.0) {
        out.y = out.y * -1.0; // Mirrored
    }
    const double scale = NumberAt(values, 3, 1.0);
    out.x = out.x * scale;
    out.y = out.y * NumberAt(values, 5, scale);
    out.z = out.z * NumberAt(values, 6, scale);
    return out;
}

Frame IfcShapes::PlacementOf(int id, int depth) const {
    if (depth > kDeepestPlace || step_.TypeOf(id) != "IFCLOCALPLACEMENT") {
        return {};
    }
    const auto values = step_.ValuesOf(id); // PlacementRelTo, RelativePlacement
    return PlacementOf(IdAt(values, 0), depth + 1).Inside(AxesOf(IdAt(values, 1)));
}

ElementMesh IfcShapes::MeshOf(int id) {
    ElementMesh mesh;
    rods_.clear();
    const auto representations = step_.ValueOf(id, 2).items;
    for (int rank = 3; rank > 0 && mesh.triangles.empty(); --rank) {
        for (const auto& representation : representations) {
            if (RankOf(step_.ValueOf(representation.id, 1).text) == rank) {
                AddItems(representation.id, {}, mesh, 0);
            }
        }
    }
    return mesh;
}

void IfcShapes::AddItems(int representation, const Frame& frame, ElementMesh& mesh, int depth) {
    for (const auto& item : step_.ValueOf(representation, 3).items) {
        AddItem(item.id, frame, mesh, depth);
    }
}

void IfcShapes::AddItem(int id, const Frame& frame, ElementMesh& mesh, int depth) {
    if (depth > kDeepest || --itemsLeft_ < 0) {
        return;
    }
    const auto around = color_;
    if (const auto own = styles_.OfShape(id)) {
        color_ = own;
    }
    Paint(mesh, color_);
    AddShape(id, frame, mesh, depth);
    color_ = around;
    Paint(mesh, color_);
}

void IfcShapes::AddShape(int id, const Frame& frame, ElementMesh& mesh, int depth) {
    const auto type = step_.TypeOf(id);
    if (type == "IFCEXTRUDEDAREASOLID") {
        AddExtrusion(id, frame, mesh);
    } else if (type == "IFCMAPPEDITEM") { // Source: IfcRepresentationMap(Origin, Representation). Target
        const auto values = step_.ValuesOf(id);
        const auto source = step_.ValuesOf(IdAt(values, 0));
        const Frame target = frame.Inside(OperatorOf(IdAt(values, 1))).Inside(AxesOf(IdAt(source, 0)));
        const std::size_t before = mesh.triangles.size();
        AddItems(IdAt(source, 1), target, mesh, depth + 1);
        const bool mirrored = Dot(Cross(target.x, target.y), target.z) < 0.0;
        for (std::size_t i = before; mirrored && i < mesh.triangles.size(); ++i) {
            std::swap(mesh.triangles[i][1], mesh.triangles[i][2]);
        }
    } else if (type == "IFCFACETEDBREP" || type == "IFCFACETEDBREPWITHVOIDS") {
        AddFaces(step_.ValueOf(id, 0).id, frame, mesh);
    } else if (type == "IFCFACEBASEDSURFACEMODEL" || type == "IFCSHELLBASEDSURFACEMODEL") {
        for (const auto& shell : step_.ValueOf(id, 0).items) {
            AddFaces(shell.id, frame, mesh);
        }
    } else if (type == "IFCTRIANGULATEDFACESET" || type == "IFCPOLYGONALFACESET") {
        AddFaceSet(id, frame, mesh);
    } else if (type == "IFCBOOLEANRESULT" || type == "IFCBOOLEANCLIPPINGRESULT") { // Operator, First, Second
        const auto values = step_.ValuesOf(id);
        AddItem(IdAt(values, 1), frame, mesh, depth + 1);
        if (!values.empty() && values[0].text == "UNION") {
            AddItem(IdAt(values, 2), frame, mesh, depth + 1);
        } else {
            ++notCut_;
        }
    } else if (type == "IFCBOUNDINGBOX") {
        AddBoundingBox(id, frame, mesh);
    } else if (type == "IFCSWEPTDISKSOLID") {
        AddSweptDisk(id, frame, mesh);
    } else if (type == "IFCREVOLVEDAREASOLID") {
        AddRevolution(id, frame, mesh);
    } else {
        LeaveOut(id);
    }
}

void IfcShapes::AddExtrusion(int id, const Frame& frame, ElementMesh& mesh) {
    const auto values = step_.ValuesOf(id); // SweptArea, Position, ExtrudedDirection, Depth
    auto loops = ProfileOf(IdAt(values, 0));
    const Frame place = IdAt(values, 1) != 0 ? frame.Inside(AxesOf(IdAt(values, 1))) : frame;
    const Vec3 along = Unit(Numbers(IdAt(values, 2)), {0.0, 0.0, 1.0}) * NumberAt(values, 3);
    // The edge has to go around to the left and the holes to the right, so that all sides look outward
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if ((AreaOf(loops[i]) > 0.0) != (i == 0)) {
            std::reverse(loops[i].begin(), loops[i].end());
        }
    }
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    std::uint32_t count = 0;
    for (const auto& loop : loops) {
        count += static_cast<std::uint32_t>(loop.size());
    }
    for (const bool top : {false, true}) {
        for (const auto& loop : loops) {
            for (const auto& p : loop) {
                mesh.points.push_back(place.Point(Vec3{p.x, p.y, 0.0} + along * (top ? 1.0 : 0.0)));
            }
        }
    }
    for (const auto& t : TrianglesOf(loops)) {
        mesh.triangles.push_back({first + t[0], first + t[2], first + t[1]});
        mesh.triangles.push_back({first + count + t[0], first + count + t[1], first + count + t[2]});
    }
    std::uint32_t start = first;
    for (const auto& loop : loops) {
        const auto size = static_cast<std::uint32_t>(loop.size());
        for (std::uint32_t i = 0; i < size; ++i) {
            const std::uint32_t a = start + i;
            const std::uint32_t b = start + (i + 1) % size;
            mesh.triangles.push_back({a, b, b + count});
            mesh.triangles.push_back({a, b + count, a + count});
        }
        start += size;
    }
}

void IfcShapes::AddFaces(int shell, const Frame& frame, ElementMesh& mesh) const {
    for (const auto& face : step_.ValueOf(shell, 0).items) {
        std::vector<std::vector<Vec3>> loops;
        for (const auto& bound : step_.ValueOf(face.id, 0).items) { // Bound, Orientation
            const auto values = step_.ValuesOf(bound.id);
            std::vector<Vec3> loop;
            for (const auto& point : step_.ValueOf(IdAt(values, 0), 0).items) {
                loop.push_back(frame.Point(Numbers(point.id)));
            }
            if (loop.size() < 3) {
                continue;
            }
            if (values.size() > 1 && values[1].text == "F") {
                std::reverse(loop.begin(), loop.end());
            }
            const bool outer = step_.TypeOf(bound.id) == "IFCFACEOUTERBOUND";
            loops.insert(outer ? loops.begin() : loops.end(), std::move(loop));
        }
        if (!loops.empty()) {
            AddFace(loops, mesh);
        }
    }
}

void IfcShapes::AddFaceSet(int id, const Frame& frame, ElementMesh& mesh) const {
    const auto values = step_.ValuesOf(id);
    const auto* faces = styles_.OfFaces(id);
    std::size_t number = 0; // Of the face
    std::vector<Vec3> points;
    for (const auto& p : step_.ValueOf(IdAt(values, 0), 0).items) {
        points.push_back(frame.Point({NumberAt(p.items, 0), NumberAt(p.items, 1), NumberAt(p.items, 2)}));
    }
    const bool triangles = step_.TypeOf(id) == "IFCTRIANGULATEDFACESET";
    // Triangles have their numbers behind the normals. The numbers can go through a second list.
    const auto numbers = values.size() > 4 && triangles    ? values[4].items
                         : values.size() > 3 && !triangles ? values[3].items
                                                           : std::vector<StepValue>{};
    const auto numbersOf = [&](const StepValue& indices) {
        std::vector<std::size_t> loop;
        for (const auto& value : indices.items) {
            double at = value.number;
            if (!numbers.empty()) {
                at = at >= 1.0 && at <= static_cast<double>(numbers.size()) ? numbers[static_cast<std::size_t>(at) - 1].number : 0.0;
            }
            if (at >= 1.0 && at <= static_cast<double>(points.size())) {
                loop.push_back(static_cast<std::size_t>(at) - 1);
            }
        }
        return loop;
    };
    if (triangles) {
        constexpr std::uint32_t kNew = 0xffffffff;
        std::vector<std::uint32_t> places(points.size(), kNew); // In the mesh
        for (const auto& triangle : values.size() > 3 ? values[3].items : std::vector<StepValue>{}) {
            const auto loop = numbersOf(triangle);
            if (faces) {
                Paint(mesh, faces->Of(number++));
            }
            if (loop.size() == 3) {
                for (const auto at : loop) {
                    if (places[at] == kNew) {
                        places[at] = static_cast<std::uint32_t>(mesh.points.size());
                        mesh.points.push_back(points[at]);
                    }
                }
                mesh.triangles.push_back({places[loop[0]], places[loop[1]], places[loop[2]]});
            }
        }
        return;
    }
    const auto loopOf = [&](const StepValue& indices) {
        std::vector<Vec3> loop;
        for (const auto at : numbersOf(indices)) {
            loop.push_back(points[at]);
        }
        return loop;
    };
    for (const auto& face : values.size() > 2 ? values[2].items : std::vector<StepValue>{}) {
        const auto parts = step_.ValuesOf(face.id); // CoordIndex, InnerCoordIndices
        if (faces) {
            Paint(mesh, faces->Of(number++));
        }
        if (parts.empty()) {
            continue;
        }
        std::vector<std::vector<Vec3>> loops{loopOf(parts[0])};
        for (const auto& hole : parts.size() > 1 ? parts[1].items : std::vector<StepValue>{}) {
            loops.push_back(loopOf(hole));
        }
        if (loops.front().size() >= 3) {
            AddFace(loops, mesh);
        }
    }
}

void IfcShapes::AddBoundingBox(int id, const Frame& frame, ElementMesh& mesh) const {
    const auto values = step_.ValuesOf(id); // Corner, XDim, YDim, ZDim
    const Vec3 corner = Numbers(IdAt(values, 0));
    const double x = NumberAt(values, 1);
    const double y = NumberAt(values, 2);
    const double z = NumberAt(values, 3);
    const auto at = [&](double u, double v, double w) { return frame.Point(corner + Vec3{x * u, y * v, z * w}); };
    AddFace({{at(0, 0, 0), at(0, 1, 0), at(1, 1, 0), at(1, 0, 0)}}, mesh);
    AddFace({{at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1)}}, mesh);
    AddFace({{at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1)}}, mesh);
    AddFace({{at(1, 1, 0), at(0, 1, 0), at(0, 1, 1), at(1, 1, 1)}}, mesh);
    AddFace({{at(0, 1, 0), at(0, 0, 0), at(0, 0, 1), at(0, 1, 1)}}, mesh);
    AddFace({{at(1, 0, 0), at(1, 1, 0), at(1, 1, 1), at(1, 0, 1)}}, mesh);
}

} // namespace spark3d::bim
