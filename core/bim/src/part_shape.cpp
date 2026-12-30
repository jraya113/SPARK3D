#include "part_shape.hpp"

#include "run_joints.hpp"
#include "special_shapes.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kSame = 1e-7; // Meters

Point2 Flat(const Vec3& p) {
    return {p.x, p.y};
}

std::vector<Loop> LoopsOf(const std::vector<std::vector<Vec3>>& outline) {
    std::vector<Loop> loops;
    for (const auto& each : outline) {
        Loop loop;
        std::transform(each.begin(), each.end(), std::back_inserter(loop), Flat);
        if (loop.size() >= 3 && std::abs(AreaOf(loop)) > 1e-9) {
            if ((AreaOf(loop) > 0.0) != loops.empty()) { // Holes run the other way
                std::reverse(loop.begin(), loop.end());
            }
            loops.push_back(std::move(loop));
        }
    }
    return loops;
}

/// The bounds when the only loop is a rectangle along the axes
std::optional<Aabb3> BoxOf(const std::vector<Loop>& loops, double bottom, double top) {
    if (loops.size() != 1) {
        return std::nullopt;
    }
    const Loop& loop = loops.front();
    Point2 low = loop.front();
    Point2 high = low;
    for (const auto& p : loop) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    const double box = (high.x - low.x) * (high.y - low.y);
    if (std::abs(box - AreaOf(loop)) > 1e-9 * std::max(1.0, box)) {
        return std::nullopt;
    }
    return Aabb3{{low.x, low.y, bottom}, {high.x, high.y, top}};
}

ElementMesh PrismOf(const std::vector<Loop>& loops, double bottom, double top) {
    ElementMesh mesh;
    for (const double z : {bottom, top}) {
        for (const auto& loop : loops) {
            for (const auto& p : loop) {
                mesh.points.push_back({p.x, p.y, z});
            }
        }
    }
    const auto above = static_cast<std::uint32_t>(mesh.points.size() / 2);
    for (const auto& t : TrianglesOf(loops)) {
        mesh.triangles.push_back({t[0], t[2], t[1]});
        mesh.triangles.push_back({t[0] + above, t[1] + above, t[2] + above});
    }
    std::uint32_t first = 0;
    for (const auto& loop : loops) {
        const auto count = static_cast<std::uint32_t>(loop.size());
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t a = first + i;
            const std::uint32_t b = first + (i + 1) % count;
            mesh.triangles.push_back({a, b, b + above});
            mesh.triangles.push_back({a, b + above, a + above});
        }
        first += count;
    }
    return mesh;
}

/// Points along (x) and beside (y) the line of a wall, kept where `side` times x is at least `side` times `limit`
Loop CutLoop(const Loop& loop, double limit, double side) {
    Loop kept;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Point2& a = loop[i];
        const Point2& b = loop[(i + 1) % loop.size()];
        const double before = side * (a.x - limit);
        const double after = side * (b.x - limit);
        if (before >= 0.0) {
            kept.push_back(a);
        }
        if ((before > 0.0 && after < 0.0) || (before < 0.0 && after > 0.0)) {
            kept.push_back({limit, a.y + (b.y - a.y) * before / (before - after)});
        }
    }
    return kept;
}

/// Sorted, each once
std::vector<double> Steps(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    std::vector<double> out;
    for (const double value : values) {
        if (out.empty() || value - out.back() > 1e-6) {
            out.push_back(value);
        }
    }
    return out;
}

/// A wall as pieces between the sides of its holes. Neighboring pieces have no faces between them.
class CutWall {
public:
    CutWall(const PlanLine& line, const Loop& footprint, double bottom, double top, const WallCuts& cuts) : line_(line), cuts_(cuts), top_(top) {
        Loop local;
        for (const auto& p : footprint) {
            local.push_back({line.Along(p), line.Beside(p)});
        }
        std::vector<double> up{bottom};
        for (const auto& hole : cuts.holes) {
            columns_.insert(columns_.end(), {hole.from, hole.to});
            for (const double z : {hole.bottom, hole.top}) {
                if (z > bottom) {
                    up.push_back(z);
                }
            }
        }
        rows_ = Steps(std::move(up));
        AddTopCuts();
        columns_ = Steps(std::move(columns_));
        for (std::size_t i = 0; i <= columns_.size(); ++i) {
            Loop strip = local;
            strip = i > 0 ? CutLoop(strip, columns_[i - 1], 1.0) : strip;
            strip = i < columns_.size() ? CutLoop(strip, columns_[i], -1.0) : strip;
            strips_.push_back(strip.size() >= 3 && AreaOf(strip) > 1e-9 ? std::move(strip) : Loop{});
        }
    }

    ElementMesh Run() {
        for (std::size_t column = 0; column < strips_.size(); ++column) {
            for (std::size_t row = 0; row < rows_.size(); ++row) {
                if (IsSolid(column, row)) {
                    AddPiece(column, row);
                }
            }
        }
        return std::move(mesh_);
    }

private:
    /// Cuts where the upper edge has a corner, and where it goes through one of the rows
    void AddTopCuts() {
        for (std::size_t i = 0; i < cuts_.top.size(); ++i) {
            const Point2& a = cuts_.top[i];
            columns_.push_back(a.x);
            if (i + 1 == cuts_.top.size()) {
                break;
            }
            const Point2& b = cuts_.top[i + 1];
            for (const double z : rows_) {
                if ((a.y - z) * (b.y - z) < 0.0) {
                    columns_.push_back(a.x + (b.x - a.x) * (z - a.y) / (b.y - a.y));
                }
            }
        }
    }

    /// The upper edge there
    [[nodiscard]] double TopAt(double along) const {
        const auto& top = cuts_.top;
        if (top.empty()) {
            return top_;
        }
        const auto next = std::find_if(top.begin(), top.end(), [&](const Point2& each) { return each.x >= along; });
        if (next == top.begin() || next == top.end()) {
            return next == top.end() ? top.back().y : next->y;
        }
        const Point2& a = *(next - 1);
        return a.y + (next->y - a.y) * (along - a.x) / (next->x - a.x);
    }

    [[nodiscard]] double MiddleOf(std::size_t column) const {
        if (columns_.empty()) {
            return line_.length * 0.5;
        }
        return column == 0 ? columns_.front() - 1e-3 : column == columns_.size() ? columns_.back() + 1e-3 : (columns_[column - 1] + columns_[column]) * 0.5;
    }

    /// True when the row goes up to the edge of the wall
    [[nodiscard]] bool IsLastRow(std::size_t column, std::size_t row) const { return row + 1 >= rows_.size() || rows_[row + 1] >= TopAt(MiddleOf(column)) - kSame; }

    [[nodiscard]] bool IsSolid(std::size_t column, std::size_t row) const {
        if (column >= strips_.size() || row >= rows_.size() || strips_[column].empty()) {
            return false;
        }
        const double at = MiddleOf(column);
        const double top = TopAt(at);
        if (rows_[row] >= top - kSame) {
            return false;
        }
        const double z = (rows_[row] + (IsLastRow(column, row) ? top : rows_[row + 1])) * 0.5;
        return std::none_of(cuts_.holes.begin(), cuts_.holes.end(),
                            [&](const WallHole& hole) { return at > hole.from && at < hole.to && z > hole.bottom && z < hole.top; });
    }

    std::uint32_t Add(const Point2& local, double z) {
        const Point2 p = line_.At(local.x, local.y);
        mesh_.points.push_back({p.x, p.y, z});
        return static_cast<std::uint32_t>(mesh_.points.size() - 1);
    }

    template <typename HeightAt>
    void AddLid(const Loop& strip, const HeightAt& heightAt, bool isTop) {
        const auto first = static_cast<std::uint32_t>(mesh_.points.size());
        for (const auto& p : strip) {
            Add(p, heightAt(p));
        }
        for (const auto& t : TrianglesOf({strip})) {
            mesh_.triangles.push_back({first + t[0], first + t[isTop ? 1 : 2], first + t[isTop ? 2 : 1]});
        }
    }

    void AddPiece(std::size_t column, std::size_t row) {
        const Loop& strip = strips_[column];
        const double low = rows_[row];
        const bool isLast = IsLastRow(column, row);
        const auto high = [&](const Point2& p) { return isLast ? TopAt(p.x) : rows_[row + 1]; };
        for (std::size_t i = 0; i < strip.size(); ++i) {
            const Point2& a = strip[i];
            const Point2& b = strip[(i + 1) % strip.size()];
            const auto isOn = [&](std::size_t cut) { return cut < columns_.size() && std::abs(a.x - columns_[cut]) < kSame && std::abs(b.x - columns_[cut]) < kSame; };
            const bool isJoined = (column > 0 && isOn(column - 1) && IsSolid(column - 1, row)) || (isOn(column) && IsSolid(column + 1, row));
            if (isJoined || std::hypot(b.x - a.x, b.y - a.y) < kSame) {
                continue;
            }
            const auto first = Add(a, low);
            Add(b, low);
            Add(b, high(b));
            Add(a, high(a));
            if (high(b) - low > kSame) {
                mesh_.triangles.push_back({first, first + 1, first + 2});
            }
            if (high(a) - low > kSame) {
                mesh_.triangles.push_back({first, first + 2, first + 3});
            }
        }
        if (row == 0 || !IsSolid(column, row - 1)) {
            AddLid(strip, [&](const Point2&) { return low; }, false);
        }
        if (isLast || !IsSolid(column, row + 1)) {
            AddLid(strip, high, true);
        }
    }

    const PlanLine& line_;
    const WallCuts& cuts_;
    double top_ = 0.0;
    std::vector<double> columns_;
    std::vector<double> rows_;  // The lower side of each
    std::vector<Loop> strips_; // One before the first cut, and one after each
    ElementMesh mesh_;
};

/// A box around a line that rises or falls
ElementMesh SlopedBox(const PartForm& form) {
    const Vec3& a = form.line.front();
    const Vec3& b = form.line.back();
    const double length = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    const Vec3 way{(b.x - a.x) / length, (b.y - a.y) / length, (b.z - a.z) / length};
    const double flat = std::hypot(way.x, way.y);
    const Vec3 side = flat > 1e-6 ? Vec3{-way.y / flat, way.x / flat, 0.0} : Vec3{0.0, 1.0, 0.0};
    const Vec3 up{way.y * side.z - way.z * side.y, way.z * side.x - way.x * side.z, way.x * side.y - way.y * side.x};
    ElementMesh mesh;
    for (const double end : {0.0, length}) {
        for (const auto& [s, u] : {std::pair{-0.5, -0.5}, std::pair{0.5, -0.5}, std::pair{0.5, 0.5}, std::pair{-0.5, 0.5}}) {
            const double w = s * form.width;
            const double h = u * form.height;
            mesh.points.push_back({a.x + way.x * end + side.x * w + up.x * h, a.y + way.y * end + side.y * w + up.y * h, a.z + way.z * end + side.z * w + up.z * h});
        }
    }
    mesh.triangles = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}};
    for (std::uint32_t i = 0; i < 4; ++i) {
        const std::uint32_t next = (i + 1) % 4;
        mesh.triangles.push_back({i, next, next + 4});
        mesh.triangles.push_back({i, next + 4, i + 4});
    }
    return mesh;
}

bool AreClose(const Vec3& a, const Vec3& b) {
    return std::abs(a.x - b.x) < kSame && std::abs(a.y - b.y) < kSame && std::abs(a.z - b.z) < kSame;
}

bool AreClose(const Aabb3& a, const Aabb3& b) {
    return AreClose(a.min, b.min) && AreClose(a.max, b.max);
}

void PutBox(IfcElement& element, const Aabb3& box) {
    if (element.shape || !AreClose(element.bounds, box)) {
        element.shape = nullptr;
        element.bounds = box;
    }
}

void PutMesh(IfcElement& element, ElementMesh mesh) {
    IfcElement made;
    SetShape(made, std::move(mesh));
    if (!made.shape) {
        return;
    }
    if (element.shape && AreClose(element.bounds, made.bounds) && element.shape->triangles == made.shape->triangles &&
        std::equal(element.shape->points.begin(), element.shape->points.end(), made.shape->points.begin(), made.shape->points.end(),
                   [](const Vec3& a, const Vec3& b) { return AreClose(a, b); })) {
        return;
    }
    element.bounds = made.bounds;
    element.shape = std::move(made.shape);
}

} // namespace

std::optional<PlanLine> PlanLineOf(const PartForm& form) {
    if (form.line.size() != 2) {
        return std::nullopt;
    }
    PlanLine line;
    line.start = Flat(form.line[0]);
    const Point2 end = Flat(form.line[1]);
    line.length = std::hypot(end.x - line.start.x, end.y - line.start.y);
    if (line.length < 1e-6) {
        return std::nullopt;
    }
    line.way = {(end.x - line.start.x) / line.length, (end.y - line.start.y) / line.length};
    return line;
}

bool IsLevel(const PartForm& form) {
    return form.line.size() == 2 && std::abs(form.line[0].z - form.line[1].z) < 1e-6 && PlanLineOf(form);
}

bool StandsOnLine(IfcElementType type) noexcept {
    return type != IfcElementType::Beam && type != IfcElementType::Duct && type != IfcElementType::Pipe;
}

std::vector<Vec3> StraightFootprint(const PartForm& form) {
    const auto line = PlanLineOf(form);
    if (!line) {
        return {};
    }
    const double half = form.width * 0.5;
    std::vector<Vec3> out;
    for (const auto& [along, beside] : {std::pair{0.0, -half}, std::pair{line->length, -half}, std::pair{line->length, half}, std::pair{0.0, half}}) {
        const Point2 p = line->At(along, beside);
        out.push_back({p.x, p.y, 0.0});
    }
    return out;
}

double BottomOf(IfcElementType type, const PartForm& form) {
    if (form.line.empty()) {
        return form.outline.empty() || form.outline.front().empty() ? 0.0 : form.outline.front().front().z;
    }
    return StandsOnLine(type) ? form.line.front().z : form.line.front().z - form.height * 0.5;
}

namespace {

/// The part of a duct or a pipe between its fittings. Its line goes on to the middle of the joints.
void ApplyRun(IfcElement& element, const std::array<double, 2>& trims) {
    PartForm& form = *element.form;
    PartForm seen = form;
    const auto axes = AxesOf(form);
    const double scale = std::min(1.0, 0.95 * axes.length / std::max(trims[0] + trims[1], 1e-9)); // Something stays to click on.
    for (const std::size_t end : {0U, 1U}) {
        const double by = trims[end] * scale * (end == 0 ? 1.0 : -1.0);
        auto& p = seen.line[end];
        p = {p.x + axes.along.x * by, p.y + axes.along.y * by, p.z + axes.along.z * by};
    }
    form.footprint.clear();
    if (IsLevel(seen)) {
        form.footprint = {StraightFootprint(seen)};
    }
    if (IsRound(element.type, form)) {
        PutMesh(element, RodShape(seen.line, form.width * 0.5, 0.0, kPipeSides));
    } else if (IsLevel(seen) && BoxOf(LoopsOf(form.footprint), 0.0, 1.0)) {
        const double bottom = BottomOf(element.type, seen);
        PutBox(element, *BoxOf(LoopsOf(form.footprint), bottom, bottom + form.height));
    } else if (IsLevel(seen)) {
        PutMesh(element, PrismOf(LoopsOf(form.footprint), BottomOf(element.type, seen), BottomOf(element.type, seen) + form.height));
    } else {
        PutMesh(element, SlopedBox(seen));
    }
    form.box = element.bounds;
}

} // namespace

void ApplyForm(IfcElement& element, const WallCuts& cuts) {
    if (!element.form) {
        return;
    }
    PartForm& form = *element.form;
    if (!form.section.IsEmpty() && !HasItsSection(form)) {
        form.section = {};
        form.turn = 0.0;
    }
    if (IsServiceRun(element)) {
        ApplyRun(element, cuts.trims);
        return;
    }
    if (auto mesh = SpecialShape(element.type, form)) {
        form.footprint.clear();
        if (element.type == IfcElementType::CurtainWall) {
            form.footprint = {StraightFootprint(form)}; // Rooms end at it.
        }
        PutMesh(element, std::move(*mesh));
        form.box = element.bounds;
        return;
    }
    if (form.line.size() == 2 && !IsLevel(form)) {
        form.footprint.clear();
        // Upright along Z it is a box, for which the shape is not needed.
        const Vec3& a = form.line.front();
        const Vec3& b = form.line.back();
        if (!PlanLineOf(form)) {
            PutBox(element, {{a.x - form.height * 0.5, a.y - form.width * 0.5, std::min(a.z, b.z)}, {a.x + form.height * 0.5, a.y + form.width * 0.5, std::max(a.z, b.z)}});
        } else {
            PutMesh(element, SlopedBox(form));
        }
        form.box = element.bounds;
        return;
    }
    const auto loops = LoopsOf(form.footprint);
    if (loops.empty()) {
        return;
    }
    const double bottom = BottomOf(element.type, form);
    const double top = bottom + form.height;
    const auto line = PlanLineOf(form);
    if (const auto box = cuts.top.empty() ? BoxOf(loops, bottom, top) : std::nullopt) {
        PutBox(element, *box);
    } else if (line && (!cuts.holes.empty() || !cuts.top.empty())) {
        PutMesh(element, CutWall(*line, loops.front(), bottom, top, cuts).Run());
    } else {
        PutMesh(element, PrismOf(loops, bottom, top));
    }
    form.box = element.bounds;
}

} // namespace spark3d::bim
