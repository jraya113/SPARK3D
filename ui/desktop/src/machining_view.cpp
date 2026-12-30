#include "machining_view.hpp"

#include "spark3d/machining/replay.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QColor>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using machining::Tool;

namespace {

constexpr int kSides = 24;

/// The outline of a tool and its holder as pairs of points: rings around the axis and lines along it.
std::vector<std::pair<Vec3, Vec3>> LinesOf(const Tool& tool, const Vec3& tip) {
    std::vector<std::pair<double, double>> profile{{0.0, 0.0}}; // Radius and height
    const double flat = tool.Radius() - tool.CornerRadius();
    for (int i = 0; i <= 4; ++i) {
        const double angle = std::numbers::pi / 2.0 * i / 4.0;
        profile.emplace_back(flat + tool.CornerRadius() * std::sin(angle), tool.CornerRadius() * (1.0 - std::cos(angle)));
    }
    const double top = tool.reach + std::max(10.0, tool.holder / 2.0);
    for (const auto& corner : {std::pair{tool.Radius(), tool.cutLength}, {tool.Radius(), tool.reach}, {tool.holder / 2.0, tool.reach}, {tool.holder / 2.0, top}}) {
        profile.push_back(corner);
    }
    const auto at = [&](const std::pair<double, double>& p, int side) {
        const double angle = 2.0 * std::numbers::pi * side / kSides;
        return Vec3{tip.x + p.first * std::cos(angle), tip.y + p.first * std::sin(angle), tip.z + p.second};
    };
    std::vector<std::pair<Vec3, Vec3>> out;
    for (std::size_t i = 0; i < profile.size(); ++i) {
        for (int side = 0; side < kSides; ++side) {
            if (profile[i].first > 0.0) {
                out.emplace_back(at(profile[i], side), at(profile[i], side + 1));
            }
            if (i > 0 && side % 6 == 0) {
                out.emplace_back(at(profile[i - 1], side), at(profile[i], side));
            }
        }
    }
    return out;
}

} // namespace

MachiningView::MachiningView(viewport::ViewportWidget& view, std::string bodyId, machining::Frame frame, Projection inProjection)
    : view_(view), living_(&view), bodyId_(std::move(bodyId)), frame_(frame), inProjection_(std::move(inProjection)) {
    view_.FinishTurn();
    before_ = view_.CaptureCameraState();
}

MachiningView::~MachiningView() {
    if (living_) {
        view_.SetStandIn(std::nullopt);
        view_.SetGuides({});
        view_.TurnTo(before_, false);
    }
}

void MachiningView::Show(const kernel::Triangles& block, const std::optional<Tool>& tool, const Vec3& tip) {
    auto mesh = block;
    for (auto& p : mesh.points) {
        p = frame_.ToModel(p);
    }
    auto shaded = machining::Shaded(mesh);
    viewport::StandIn drawing;
    drawing.bodyId = bodyId_;
    drawing.points = std::move(shaded.points);
    drawing.normals = std::move(shaded.normals);
    drawing.triangles.reserve(mesh.corners.size());
    for (std::uint32_t i = 0; i + 2 < drawing.points.size(); i += 3) {
        drawing.triangles.push_back({i, i + 1, i + 2});
    }
    if (tool) {
        const QColor color = CurrentTheme().accent;
        const std::array<std::uint8_t, 3> shade{static_cast<std::uint8_t>(color.red()), static_cast<std::uint8_t>(color.green()),
                                                static_cast<std::uint8_t>(color.blue())};
        const auto add = [&](const Vec3& p) {
            const Vec3 at = frame_.ToModel(p);
            drawing.points.push_back({static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)});
            drawing.normals.push_back({0.0F, 0.0F, 1.0F});
            return static_cast<std::uint32_t>(drawing.points.size() - 1);
        };
        for (const auto& [from, to] : LinesOf(*tool, tip)) {
            const auto first = add(from);
            const auto second = add(to);
            drawing.marks.push_back({first, second, shade, false});
        }
    }
    guides_.points = tool ? std::vector<Vec3>{} : std::vector<Vec3>{frame_.ToModel(tip)};
    view_.SetStandIn(drawing);
    DrawGuides();
}

std::vector<std::vector<Vec3>> MachiningView::InModel(const std::vector<std::vector<Vec3>>& lines) const {
    auto out = lines;
    for (auto& line : out) {
        for (auto& p : line) {
            p = frame_.ToModel(p);
        }
    }
    return out;
}

void MachiningView::ShowPaths(const std::vector<std::vector<Vec3>>& done, const std::vector<std::vector<Vec3>>& ahead) {
    guides_.chosenLines = InModel(done);
    guides_.helperLines = InModel(ahead);
    DrawGuides();
}

void MachiningView::Mark(const std::optional<Vec3>& place) {
    guides_.chosenPoints = place ? std::vector<Vec3>{frame_.ToModel(*place)} : std::vector<Vec3>{};
    DrawGuides();
}

void MachiningView::DrawGuides() {
    view_.SetGuides(guides_);
}

void MachiningView::LookAt(const kernel::BoundingBox& box) {
    std::vector<Vec3> corners;
    for (int i = 0; i < 8; ++i) {
        corners.push_back(frame_.ToModel({(i & 1) != 0 ? box.max.x : box.min.x, (i & 2) != 0 ? box.max.y : box.min.y, (i & 4) != 0 ? box.max.z : box.min.z}));
    }
    const auto along = [&](double x, double y, double z) {
        return Vec3{frame_.x.x * x + frame_.y.x * y + frame_.z.x * z, frame_.x.y * x + frame_.y.y * y + frame_.z.y * z, frame_.x.z * x + frame_.y.z * y + frame_.z.z * z};
    };
    const auto facing = viewport::FacingCamera(view_.CaptureCameraState(), corners.front(), along(0.45, -0.9, 1.0), frame_.z);
    const double aspect = static_cast<double>(std::max(1, view_.width())) / std::max(1, view_.height());
    view_.TurnTo(inProjection_(viewport::FittingCamera(facing, corners, aspect, 0.6)), false);
}

} // namespace spark3d::ui::desktop
