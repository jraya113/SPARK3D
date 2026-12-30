// Shows the views of core/bim in drawings. A drawing counts in millimeters, a building in meters.
#include "spark3d/bim_engines/building_drawing.hpp"

#include "spark3d/bim/building_view.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/phases.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::bim_engines {

namespace {

using kernel::Vec2;
using kernel::Vec3;

constexpr double kMm = 1000.0;

Vec2 InMm(const bim::Point2& p) {
    return {p.x * kMm, p.y * kMm};
}

/// The building of a document, read once
class KnownBuilding {
public:
    explicit KnownBuilding(std::string text) : text_(std::move(text)) {}

    const bim::Result<bim::IfcDocument>& Get() {
        const std::lock_guard lock(mutex_);
        if (!building_) {
            building_ = bim::IfcDocument::ParseIfc4(text_);
            text_.clear();
        }
        return *building_;
    }

    /// Does not wait until it is read.
    std::optional<std::pair<Vec3, Vec3>> Bounds() {
        const std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock || !building_ || !*building_ || building_->value.Elements().empty()) {
            return std::nullopt;
        }
        auto all = building_->value.Elements().front().bounds;
        bool isFirst = true;
        for (const auto& part : building_->value.Elements()) {
            if (bim::IsSitePart(part)) {
                continue;
            }
            const auto& box = part.bounds;
            all = isFirst ? box : all;
            isFirst = false;
            all.min = {std::min(all.min.x, box.min.x), std::min(all.min.y, box.min.y), std::min(all.min.z, box.min.z)};
            all.max = {std::max(all.max.x, box.max.x), std::max(all.max.y, box.max.y), std::max(all.max.z, box.max.z)};
        }
        return std::pair(Vec3{all.min.x * kMm, all.min.y * kMm, all.min.z * kMm}, Vec3{all.max.x * kMm, all.max.y * kMm, all.max.z * kMm});
    }

private:
    std::mutex mutex_;
    std::string text_;
    std::optional<bim::Result<bim::IfcDocument>> building_;
};

bim::ViewOfBuilding ViewFor(const drawing::BuildingView& view, double scale, bool imperial) {
    using Kind = bim::ViewOfBuilding::Kind;
    static constexpr Kind kKinds[] = {Kind::Plan, Kind::Ceiling, Kind::Section, Kind::Elevation};
    bim::ViewOfBuilding out;
    out.kind = kKinds[static_cast<std::size_t>(view.kind)];
    out.level = view.level;
    out.cutHeight = view.cutHeight / kMm;
    out.at = {view.at.x / kMm, view.at.y / kMm, view.at.z / kMm};
    out.direction = view.direction;
    out.depth = view.depth / kMm;
    out.scale = 1.0 / std::max(scale, 1e-6);
    out.rooms = view.rooms;
    out.marks = view.marks;
    out.grids = view.axes;
    out.hatch = view.hatch;
    out.imperial = imperial;
    out.demolished = true; // The phase decides about them.
    return out;
}

drawing::LineClass ClassOf(bim::ViewLine::Style style, bool isElevation) {
    using Style = bim::ViewLine::Style;
    using drawing::LineClass;
    switch (style) {
    case Style::Cut:
        return LineClass::Visible;
    case Style::Above:
        return LineClass::Above;
    case Style::Axis:
        return LineClass::Axis;
    case Style::Fine:
        return LineClass::Fine;
    default:
        return isElevation ? LineClass::Visible : LineClass::Behind;
    }
}

/// Lines of parts that are torn down are dashed.
void DashTornDown(const bim::IfcDocument& building, bim::BuildingPicture& picture) {
    std::set<std::string_view> gone;
    for (const auto& part : building.Elements()) {
        if (part.phase == bim::BimPhase::Demolished) {
            gone.insert(part.globalId);
        }
    }
    for (auto& line : picture.lines) {
        if (gone.contains(line.part)) {
            line.style = bim::ViewLine::Style::Above;
        }
    }
    std::erase_if(picture.areas, [&](const auto& area) { return gone.contains(area.part); });
}

class Translator {
public:
    Translator(const bim::BuildingPicture& picture, std::string prefix) : picture_(picture), prefix_(std::move(prefix)) {}

    drawing::ViewGeometry Make(bool isElevation) {
        out_.error = picture_.error;
        out_.low = InMm(picture_.low);
        out_.high = InMm(picture_.high);
        std::set<std::string> drawn;
        for (const auto& line : picture_.lines) {
            out_.curves.push_back({drawing::Line(InMm(line.from), InMm(line.to)), ClassOf(line.style, isElevation)});
            Include(InMm(line.from));
            Include(InMm(line.to));
            if (line.style != bim::ViewLine::Style::Above) {
                drawn.insert(line.part);
            }
        }
        for (const auto& arc : picture_.arcs) {
            out_.curves.push_back({drawing::Arc(InMm(arc.center), arc.radius * kMm, arc.start, arc.sweep), drawing::LineClass::Fine});
        }
        AddAreas();
        for (const auto& text : picture_.texts) {
            AddText(text);
        }
        for (const auto& hold : picture_.holds) {
            AddHold(hold, drawn.contains(hold.part));
        }
        return std::move(out_);
    }

private:
    void Include(const Vec2& p) {
        out_.low = {std::min(out_.low.u, p.u), std::min(out_.low.v, p.v)};
        out_.high = {std::max(out_.high.u, p.u), std::max(out_.high.v, p.v)};
    }

    /// Faces of one material get the same direction of their lines.
    void AddAreas() {
        std::map<std::string, int> materials;
        for (const auto& area : picture_.areas) {
            drawing::CutFace face;
            face.body = materials.try_emplace(area.material, static_cast<int>(materials.size())).first->second;
            for (const auto& loop : area.loops) {
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    face.outline.emplace_back(InMm(loop[i]), InMm(loop[(i + 1) % loop.size()]));
                }
            }
            out_.cuts.push_back(std::move(face));
        }
    }

    void AddText(const bim::ViewText& text) {
        using Outline = drawing::BuildingLabel::Outline;
        drawing::BuildingLabel label;
        label.body = prefix_ + text.part;
        label.at = InMm(text.at);
        label.lines = text.lines;
        label.height = text.height;
        label.outline = text.frame == bim::ViewText::Frame::Circle ? Outline::Circle : text.frame == bim::ViewText::Frame::Box ? Outline::Box : Outline::None;
        out_.labels.push_back(std::move(label));
    }

    void AddHold(const bim::ViewHold& hold, bool isDrawn) {
        drawing::SourceEdge edge;
        edge.body = prefix_ + hold.part;
        edge.edge = hold.name;
        edge.kind = drawing::SourceEdge::Kind::Line;
        edge.start = InMm(hold.from);
        edge.end = InMm(hold.to);
        edge.middle = {(edge.start.u + edge.end.u) * 0.5, (edge.start.v + edge.end.v) * 0.5};
        edge.points = {edge.start, edge.end};
        // The middle lines are only for dimensions that the program adds.
        edge.visible = isDrawn && hold.name != "middle" && hold.name != "center";
        out_.edges.push_back(std::move(edge));
    }

    const bim::BuildingPicture& picture_;
    std::string prefix_;
    drawing::ViewGeometry out_;
};

} // namespace

drawing::BuildingPainter PainterFor(std::string buildingText, int source, bool imperial) {
    const auto known = std::make_shared<KnownBuilding>(std::move(buildingText));
    drawing::BuildingPainter painter;
    painter.draw = [known, prefix = drawing::SourcePrefix(source), imperial](const drawing::BuildingView& view, double scale) {
        const auto& building = known->Get();
        if (!building) {
            drawing::ViewGeometry lost;
            lost.error = building.error;
            return lost;
        }
        static constexpr bim::PhaseView kPhases[] = {bim::PhaseView::After, bim::PhaseView::Before, bim::PhaseView::Demolition, bim::PhaseView::Everything};
        const auto phase = kPhases[static_cast<std::size_t>(view.phase)];
        auto shown = bim::InPhase(bim::WithOptions(building.value), phase);
        if (!view.site && bim::HasSiteParts(shown)) {
            shown = bim::WithoutSite(shown);
        }
        auto picture = bim::PictureOf(shown, ViewFor(view, scale, imperial));
        if (phase == bim::PhaseView::Everything || phase == bim::PhaseView::Demolition) {
            DashTornDown(shown, picture);
        }
        auto geometry = Translator(picture, prefix).Make(view.kind == drawing::BuildingView::Kind::Elevation);
        if (view.kind == drawing::BuildingView::Kind::Plan) {
            constexpr double kSizes = 20.0; // The name of the view stands above the dimensions.
            geometry.high.v = std::max(geometry.high.v, InMm(picture.high).v + kSizes / scale);
        }
        for (const auto& label : geometry.labels) { // The view also needs room for its labels.
            const Vec2 half = drawing::HalfSizeOf(label);
            geometry.low = {std::min(geometry.low.u, label.at.u - half.u / scale), std::min(geometry.low.v, label.at.v - half.v / scale)};
            geometry.high = {std::max(geometry.high.u, label.at.u + half.u / scale), std::max(geometry.high.v, label.at.v + half.v / scale)};
        }
        return geometry;
    };
    painter.bounds = [known]() { return known->Bounds(); };
    return painter;
}

} // namespace spark3d::bim_engines
