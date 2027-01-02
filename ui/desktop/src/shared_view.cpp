#include "shared_view.hpp"

#include "spark3d/render/shape_mesh.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <nlohmann/json.hpp>

#include <QGuiApplication>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>

namespace spark3d::ui::desktop {

using json = nlohmann::json;
using kernel::Vec3;

namespace {

Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Unit(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return length > 0.0 ? Vec3{a.x / length, a.y / length, a.z / length} : Vec3{0.0, 0.0, 1.0};
}

/// Collects the numbers behind the JSON. Everything starts at a multiple of 4 bytes.
class Numbers {
public:
    void Add(float value) { Put(qToLittleEndian(value)); }
    void Add(std::uint32_t value) { Put(qToLittleEndian(value)); }
    void AddDirection(const Vec3& v) {
        for (const double part : {v.x, v.y, v.z}) {
            data_.append(static_cast<char>(static_cast<signed char>(std::lround(std::clamp(part, -1.0, 1.0) * 127.0))));
        }
        data_.append('\0');
    }
    /// Where the numbers since the last call are, and how many of this size.
    [[nodiscard]] json Block(qsizetype size) {
        const json block{start_, (data_.size() - start_) / size};
        start_ = data_.size();
        return block;
    }
    [[nodiscard]] const QByteArray& Data() const { return data_; }

private:
    template <typename T>
    void Put(T value) {
        data_.append(reinterpret_cast<const char*>(&value), sizeof(value));
    }
    QByteArray data_;
    qsizetype start_ = 0;
};

json ToJson(const Vec3& v) { return {v.x, v.y, v.z}; }

} // namespace

kernel::Result<QByteArray> WriteSharedView(const std::vector<SharedPart>& parts, const viewport::CameraState& camera, bool withFaces) {
    using Out = kernel::Result<QByteArray>;
    constexpr double kMost = std::numeric_limits<double>::max();
    Vec3 low{kMost, kMost, kMost};
    Vec3 high{-kMost, -kMost, -kMost};
    Numbers numbers;
    json list = json::array();
    for (const auto& part : parts) {
        const auto made = render::MeshOfShape(part.name, part.shape);
        if (!made) {
            return Out::Failure(part.name + ": " + made.error);
        }
        const auto& mesh = *made.value;
        const Vec3 x = Unit(part.motion.xDir);
        const Vec3 z = Unit(part.motion.normal);
        const Vec3 y = Cross(z, x);
        const auto turned = [&](const auto& v) {
            const double a = static_cast<double>(v.x);
            const double b = static_cast<double>(v.y);
            const double c = static_cast<double>(v.z);
            return Vec3{x.x * a + y.x * b + z.x * c, x.y * a + y.y * b + z.y * c, x.z * a + y.z * b + z.z * c};
        };
        const auto add = [&](const auto& point) {
            const Vec3 t = turned(point);
            const Vec3 p{t.x + part.motion.origin.x, t.y + part.motion.origin.y, t.z + part.motion.origin.z};
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            numbers.Add(static_cast<float>(p.x));
            numbers.Add(static_cast<float>(p.y));
            numbers.Add(static_cast<float>(p.z));
        };
        json data = json::array();
        for (const auto& point : mesh.positions) {
            add(point);
        }
        data.push_back(numbers.Block(4));
        for (const auto& normal : mesh.normals) {
            numbers.AddDirection(turned(normal));
        }
        data.push_back(numbers.Block(1));
        // Triangles of one color after each other, so that each color is drawn at once.
        std::map<std::array<double, 3>, std::vector<std::size_t>> byColor;
        for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
            const auto own = part.faces.find(mesh.faceOfTriangle[t]);
            byColor[own == part.faces.end() ? part.color : own->second].push_back(t);
        }
        json colors = json::array();
        json faces = json::array();
        std::size_t first = 0;
        for (auto& [color, triangles] : byColor) {
            std::ranges::stable_sort(triangles, {}, [&mesh](std::size_t t) { return mesh.faceOfTriangle[t]; });
            for (std::size_t i = 0, start = 0; withFaces && i < triangles.size(); ++i) {
                const int face = mesh.faceOfTriangle[triangles[i]];
                if (i + 1 == triangles.size() || mesh.faceOfTriangle[triangles[i + 1]] != face) {
                    faces.push_back({face, first + start * 3, (i + 1 - start) * 3});
                    start = i + 1;
                }
            }
            for (const std::size_t t : triangles) {
                for (const std::uint32_t corner : mesh.triangles[t]) {
                    numbers.Add(corner);
                }
            }
            colors.push_back({first, triangles.size() * 3, color[0], color[1], color[2]});
            first += triangles.size() * 3;
        }
        data.push_back(numbers.Block(4));
        for (const auto& edge : mesh.sharpEdges) {
            add(edge.from);
            add(edge.to);
        }
        data.push_back(numbers.Block(4));
        list.push_back({{"name", part.name}, {"colors", std::move(colors)}, {"data", std::move(data)}});
        if (withFaces) {
            list.back()["faces"] = std::move(faces);
        }
    }
    if (list.empty()) {
        return Out::Failure("No body is visible");
    }

    const auto vector = [](const std::array<double, 3>& v) { return Vec3{v[0], v[1], v[2]}; };
    const Vec3 away = Minus(vector(camera.position), vector(camera.focalPoint));
    const Vec3 back = Unit(away);
    Vec3 right = Cross(vector(camera.viewUp), back);
    if (Dot(right, right) < 1e-12) { // The camera looks along its own upward direction.
        right = Cross(std::abs(back.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{0.0, 1.0, 0.0}, back);
    }
    const double height = camera.parallelProjection
                              ? 2.0 * camera.parallelScale
                              : 2.0 * std::sqrt(Dot(away, away)) * std::tan(camera.viewAngle * std::numbers::pi / 360.0);
    const Vec3 size = Minus(high, low);
    const json about{{"center", {(low.x + high.x) / 2.0, (low.y + high.y) / 2.0, (low.z + high.z) / 2.0}},
                     {"radius", std::sqrt(Dot(size, size)) / 2.0},
                     {"camera",
                      {{"target", ToJson(vector(camera.focalPoint))},
                       {"back", ToJson(back)},
                       {"up", ToJson(Cross(back, Unit(right)))},
                       {"height", height},
                       {"flat", camera.parallelProjection}}},
                     {"parts", std::move(list)}};
    std::string text = about.dump(-1, ' ', false, json::error_handler_t::replace);
    text.resize((text.size() + 3) / 4 * 4, ' '); // The numbers start at a multiple of 4 bytes.
    QByteArray file("S3DVIEW1");
    const auto length = qToLittleEndian(static_cast<std::uint32_t>(text.size()));
    file.append(reinterpret_cast<const char*>(&length), sizeof(length));
    file.append(text.data(), static_cast<qsizetype>(text.size()));
    file.append(numbers.Data());
    return Out::Success(std::move(file));
}

std::vector<SharedPart> PartsToShare::Of(const DesktopWorkspace& workspace) {
    std::map<std::string, kernel::Plane3> motions;
    std::set<std::string> leftOut{workspace.hiddenBodies_.begin(), workspace.hiddenBodies_.end()};
    if (workspace.exploded_.on) {
        for (const auto& shift : workspace.ExplodedShifts()) {
            motions[shift.bodyId] = shift.motion;
            if (shift.hidden) {
                leftOut.insert(shift.bodyId);
            }
        }
    } else {
        motions = {workspace.loose_.begin(), workspace.loose_.end()};
    }
    std::vector<SharedPart> parts;
    for (const auto& body : workspace.session_.ListBodies()) {
        if (leftOut.contains(body.id)) {
            continue;
        }
        const auto shape = workspace.session_.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        SharedPart part;
        part.body = body.id;
        part.name = workspace.NameOfPart(body.id).toStdString();
        part.shape = shape.value;
        if (const auto motion = motions.find(body.id); motion != motions.end()) {
            part.motion = motion->second;
        }
        const auto look = std::ranges::find(workspace.bodyLooks_, body.id, &viewport::BodyLook::bodyId);
        if (look != workspace.bodyLooks_.end()) {
            if (look->color) {
                part.color = *look->color;
            } else if (const auto* finish = viewport::FindMaterialPreset(look->preset)) {
                part.color = finish->baseColorRgb;
            }
            part.faces = look->faces;
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

QByteArray DesktopWorkspace::ViewToShare(QString& problem) const {
    const auto parts = PartsToShare::Of(*this);
    if (parts.empty()) {
        problem = tr("There is nothing to share. Show at least one body in the 3D view first.");
        return {};
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto made = WriteSharedView(parts, viewport_ ? viewport_->CaptureCameraState() : viewport::CameraState{});
    QGuiApplication::restoreOverrideCursor();
    if (!made) {
        problem = tr("The view cannot be shared. %1.").arg(QString::fromStdString(made.error));
        return {};
    }
    return std::move(made.value);
}

} // namespace spark3d::ui::desktop
