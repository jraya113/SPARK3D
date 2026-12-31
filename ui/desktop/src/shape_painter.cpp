#include "shape_painter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::ui::desktop {

using render::Vec3f;

namespace {

constexpr float kMargin = 0.05F;

int Whole(float value) { return static_cast<int>(std::floor(value)); }
int Level(float value) { return std::clamp(static_cast<int>(value * 255.0F + 0.5F), 0, 255); }

} // namespace

ShapePainter::ShapePainter(int size, const Vec3f& toEye)
    : size_(size), depth_(Count(), -std::numeric_limits<float>::infinity()), picture_(size, size, QImage::Format_ARGB32), toEye_(Normalized(toEye)) {
    picture_.fill(Qt::transparent);
    right_ = std::abs(toEye_.z) > 0.999F ? Vec3f{1.0F, 0.0F, 0.0F} : Normalized(Cross({0.0F, 0.0F, 1.0F}, toEye_));
    up_ = Cross(toEye_, right_);
    light_ = Normalized(toEye_ + up_ * 0.9F - right_ * 0.5F);
}

void ShapePainter::FixSize(float zoom, float x, float y) {
    zoom_ = zoom;
    x_ = x;
    y_ = y;
}

QImage ShapePainter::Paint(const std::vector<PaintedBody>& bodies, const std::vector<PaintedBody>& marked) {
    Frame(bodies, marked);
    Draw(marked);
    if (marked.empty()) {
        Draw(bodies);
        return picture_;
    }
    const QImage above = picture_;
    const auto deep = depth_;
    picture_.fill(Qt::transparent);
    std::fill(depth_.begin(), depth_.end(), -std::numeric_limits<float>::infinity());
    Draw(bodies);
    for (int y = 0; y < size_; ++y) {
        const auto* from = reinterpret_cast<const QRgb*>(above.constScanLine(y));
        auto* to = reinterpret_cast<QRgb*>(picture_.scanLine(y));
        for (int x = 0; x < size_; ++x) {
            if (qAlpha(from[x]) == 0) {
                continue;
            }
            const bool isInFront = deep[At(x, y)] + 1.0F >= depth_[At(x, y)];
            to[x] = isInFront ? from[x] : qRgb((qRed(from[x]) + qRed(to[x])) / 2, (qGreen(from[x]) + qGreen(to[x])) / 2, (qBlue(from[x]) + qBlue(to[x])) / 2);
        }
    }
    return picture_;
}

void ShapePainter::Draw(const std::vector<PaintedBody>& bodies) {
    for (const auto& body : bodies) {
        for (const auto& [a, b, c] : body.mesh->triangles) {
            Triangle(*body.mesh, {a, b, c}, body.color);
        }
    }
    for (const auto& body : bodies) {
        for (const auto& edge : body.mesh->sharpEdges) {
            Line(edge.from, edge.to);
        }
    }
}

Vec3f ShapePainter::Seen(const Vec3f& point) const {
    const Vec3f from = point - middle_;
    const float half = static_cast<float>(size_) * 0.5F;
    return {half + Dot(from, right_) * scale_, half - Dot(from, up_) * scale_, Dot(from, toEye_) * scale_};
}

void ShapePainter::Frame(const std::vector<PaintedBody>& bodies, const std::vector<PaintedBody>& marked) {
    constexpr float kFar = std::numeric_limits<float>::max();
    std::array<float, 3> low{kFar, kFar, kFar};
    std::array<float, 3> high{-kFar, -kFar, -kFar};
    const bool isFixed = zoom_ > 0.0F;
    for (const auto* list : {&bodies, &marked}) {
        for (const auto& body : *list) {
            for (const auto& point : body.mesh->positions) {
                const auto at = isFixed ? std::array{point.x, point.y, point.z} : std::array{Dot(point, right_), Dot(point, up_), 0.0F};
                for (std::size_t i = 0; i < at.size(); ++i) {
                    low[i] = std::min(low[i], at[i]);
                    high[i] = std::max(high[i], at[i]);
                }
            }
        }
    }
    if (isFixed) {
        const Vec3f size{high[0] - low[0], high[1] - low[1], high[2] - low[2]};
        scale_ = zoom_ * static_cast<float>(size_) * (1.0F - 2.0F * kMargin) / std::max(std::sqrt(Dot(size, size)), 1.0e-6F);
        const float move = static_cast<float>(size_) / scale_;
        middle_ = Vec3f{low[0] + high[0], low[1] + high[1], low[2] + high[2]} * 0.5F - right_ * (x_ * move) + up_ * (y_ * move);
        return;
    }
    middle_ = right_ * ((low[0] + high[0]) * 0.5F) + up_ * ((low[1] + high[1]) * 0.5F);
    const float wide = std::max({high[0] - low[0], high[1] - low[1], 1.0e-6F});
    scale_ = static_cast<float>(size_) * (1.0F - 2.0F * kMargin) / wide;
}

void ShapePainter::Triangle(const render::Mesh& mesh, const std::array<std::uint32_t, 3>& corners, const Vec3f& color) {
    std::array<Vec3f, 3> p;
    std::array<float, 3> shine{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        p[i] = Seen(mesh.positions[corners[i]]);
        // A face of an open surface can be seen from its back too.
        const Vec3f& normal = mesh.normals[corners[i]];
        shine[i] = 0.5F + 0.5F * std::max(0.0F, Dot(Dot(normal, toEye_) < 0.0F ? -normal : normal, light_));
    }
    const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    if (!(std::abs(area) > 1.0e-6F)) {
        return;
    }
    const auto [left, right] = std::minmax({p[0].x, p[1].x, p[2].x});
    const auto [top, bottom] = std::minmax({p[0].y, p[1].y, p[2].y});
    for (int y = std::max(0, Whole(top)); y <= std::min(size_ - 1, Whole(bottom)); ++y) {
        auto* line = reinterpret_cast<QRgb*>(picture_.scanLine(y));
        for (int x = std::max(0, Whole(left)); x <= std::min(size_ - 1, Whole(right)); ++x) {
            const float dx = static_cast<float>(x) + 0.5F - p[0].x;
            const float dy = static_cast<float>(y) + 0.5F - p[0].y;
            const float u = (dx * (p[2].y - p[0].y) - dy * (p[2].x - p[0].x)) / area;
            const float v = ((p[1].x - p[0].x) * dy - (p[1].y - p[0].y) * dx) / area;
            if (u < 0.0F || v < 0.0F || u + v > 1.0F) {
                continue;
            }
            const float z = p[0].z + u * (p[1].z - p[0].z) + v * (p[2].z - p[0].z);
            if (z <= depth_[At(x, y)]) {
                continue;
            }
            depth_[At(x, y)] = z;
            const float bright = shine[0] + u * (shine[1] - shine[0]) + v * (shine[2] - shine[0]);
            line[x] = qRgb(Level(color.x * bright), Level(color.y * bright), Level(color.z * bright));
        }
    }
}

void ShapePainter::Line(const Vec3f& from, const Vec3f& to) {
    const Vec3f a = Seen(from);
    const Vec3f way = Seen(to) - a;
    const int steps = std::clamp(Whole(std::max(std::abs(way.x), std::abs(way.y))) + 1, 1, 64 * size_);
    for (int i = 0; i <= steps; ++i) {
        const Vec3f at = a + way * (static_cast<float>(i) / static_cast<float>(steps));
        for (int dy = 0; dy < kFiner; ++dy) {
            for (int dx = 0; dx < kFiner; ++dx) {
                const int x = Whole(at.x) + dx;
                const int y = Whole(at.y) + dy;
                // The edge lies in its faces, so it may be a little behind them.
                if (x >= 0 && y >= 0 && x < size_ && y < size_ && at.z + 4.0F >= depth_[At(x, y)]) {
                    reinterpret_cast<QRgb*>(picture_.scanLine(y))[x] = qRgb(38, 44, 54);
                }
            }
        }
    }
}

} // namespace spark3d::ui::desktop
