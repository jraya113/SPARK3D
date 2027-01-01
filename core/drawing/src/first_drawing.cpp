#include "spark3d/drawing/first_drawing.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kSame = 1.0e-3;
constexpr double kLeastGap = 14.0;   // Between views, and to the frame
constexpr double kLineOfText = 5.5;  // From one line of a note to the next
constexpr int kManySizes = 40;       // A view with more than these is no longer readable

Vec2 SizeOf(const ViewGeometry& geometry) { return Sub(geometry.high, geometry.low); }

/// What a view shows of the part: holes and slanted or curved edges say the most, hidden lines count against it.
double Telling(const ViewGeometry& geometry) {
    double score = 0.0;
    for (const auto& edge : geometry.edges) {
        const bool isSlanted = edge.kind == SourceEdge::Kind::Line && std::abs(edge.end.u - edge.start.u) > kSame && std::abs(edge.end.v - edge.start.v) > kSame;
        if (edge.visible) {
            score += edge.kind == SourceEdge::Kind::Circle ? 3.0 : isSlanted || edge.kind == SourceEdge::Kind::Other ? 2.0 : 1.0;
        } else if (edge.hidden) {
            score -= 0.5;
        }
    }
    return score;
}

/// Whether the outline is one circle, so that the part was probably turned.
bool IsRound(const ViewGeometry& geometry) {
    const Vec2 size = SizeOf(geometry);
    const Vec2 middle = geometry.Center();
    return std::any_of(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& edge) {
        return edge.kind == SourceEdge::Kind::Circle && edge.sweep > 2.0 * kPi - 1.0e-6 && Distance(edge.center, middle) < 1.0e-2 &&
               std::abs(2.0 * edge.radius - size.u) < 1.0e-2 && std::abs(2.0 * edge.radius - size.v) < 1.0e-2;
    });
}

/// Whether the view shows more than level and upright edges.
bool HasShape(const ViewGeometry& geometry) {
    return std::any_of(geometry.edges.begin(), geometry.edges.end(), [](const SourceEdge& edge) {
        const bool isStraight = edge.kind == SourceEdge::Kind::Line && (std::abs(edge.end.u - edge.start.u) < kSame || std::abs(edge.end.v - edge.start.v) < kSame);
        return edge.visible && !isStraight && edge.kind != SourceEdge::Kind::SideCircle;
    });
}

struct Box {
    int owner = 0; // The view that it belongs to
    Vec2 low{};
    Vec2 high{};
    void Take(const Vec2& at, double wide, double high_) {
        low = {std::min(low.u, at.u - wide), std::min(low.v, at.v - high_)};
        high = {std::max(high.u, at.u + wide), std::max(high.v, at.v + high_)};
    }
    [[nodiscard]] bool Meets(const Box& other) const {
        return low.u < other.high.u && other.low.u < high.u && low.v < other.high.v && other.low.v < high.v;
    }
};

struct Plan {
    bool above = true;
    bool side = true;
};

class Maker {
public:
    Maker(const Model& model, const DocumentInfo& info, View front, const FirstDrawingOptions& options, bool isAssembly)
        : model_(model), info_(info), front_(std::move(front)), options_(options), isAssembly_(isAssembly) {
        front_.hiddenLines = options.hiddenLines;
        front_.pictorial = false;
        Sheet scratch;
        View above = front_;
        above.frame = {front_.frame.right, Mul(TowardViewer(front_.frame), -1.0)};
        size_ = SizeOf(*model.Geometry(scratch, front_));
        depth_ = SizeOf(*model.Geometry(scratch, above)).v;
        corner_ = front_;
        corner_.hiddenLines = false;
        corner_.pictorial = true;
        const Vec3 toward = Unit(Add(Add(TowardViewer(front_.frame), front_.frame.right), front_.frame.up));
        corner_.frame.right = Unit(Cross(front_.frame.up, toward));
        corner_.frame.up = Cross(toward, corner_.frame.right);
        solid_ = SizeOf(*model.Geometry(scratch, corner_));
    }

    /// Which views say something that the ones before them do not.
    Plan Needed(const Drawing& drawing, std::size_t index) const {
        if (isAssembly_) {
            return {};
        }
        Drawing scratch = drawing;
        Sheet& sheet = scratch.sheets[index];
        FirstDrawing made;
        if (!Place(scratch, sheet, {}, kScales.back(), made)) {
            return {};
        }
        Plan plan;
        AutoOptions sizes;
        static_cast<void>(DimensionViews(scratch, sheet, {made.views[0]}, model_, sizes));
        const auto isNeeded = [&](int id) {
            const auto geometry = model_.Geometry(sheet, *FindView(sheet, id));
            return DimensionViews(scratch, sheet, {id}, model_, sizes) > 0 || HasShape(*geometry);
        };
        plan.above = isNeeded(made.views[1]);
        plan.side = isNeeded(made.views[2]);
        // A turned part looks the same from above as from the front.
        const auto lines = [&](const ViewGeometry& geometry) {
            return std::count_if(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& edge) { return edge.visible && edge.kind == SourceEdge::Kind::Line && !IsSeam(geometry, edge); });
        };
        const auto fromFront = model_.Geometry(sheet, *FindView(sheet, made.views[0]));
        const auto fromAbove = model_.Geometry(sheet, *FindView(sheet, made.views[1]));
        if (IsRound(*model_.Geometry(sheet, *FindView(sheet, made.views[2]))) && !HasShape(*fromAbove) && lines(*fromAbove) == lines(*fromFront)) {
            plan.above = false;
        }
        plan.above = plan.above || !plan.side; // One view alone does not show how deep the part is.
        return plan;
    }

    /// Everything at this scale. False when there is no room for the views.
    bool Make(Drawing& drawing, Sheet& sheet, const Plan& plan, double scale, FirstDrawing& made) const {
        if (!Place(drawing, sheet, plan, scale, made)) {
            return false;
        }
        std::vector<int> straight = made.views;
        if (options_.isometric) {
            straight.pop_back();
        }
        if (options_.holeNotes && !isAssembly_) {
            AddHoleNotes(drawing, sheet, straight, made);
        }
        if (options_.sizes) {
            AddSizes(drawing, sheet, straight, made);
        }
        if (options_.partsList && isAssembly_) {
            // The picture shows the most parts, so it comes first.
            for (auto id = made.views.rbegin(); id != made.views.rend(); ++id) {
                const View view = *FindView(std::as_const(sheet), *id);
                const auto geometry = model_.Geometry(sheet, view);
                if (const int added = AddBalloons(drawing, sheet, view, *geometry, info_); added > 0) {
                    AlignBalloons(sheet, view, *geometry, BalloonSide::Around);
                    made.balloons += added;
                }
            }
        }
        return true;
    }

    /// How many things lie on each other or outside the frame.
    int Conflicts(const Drawing& drawing, std::size_t index) const {
        const Sheet& sheet = drawing.sheets[index];
        std::vector<Box> boxes;
        for (const auto& view : sheet.views) {
            const auto geometry = model_.Geometry(sheet, view);
            Box box{view.id, ToSheet(view, geometry->low), ToSheet(view, geometry->high)};
            for (const auto& d : sheet.dimensions) {
                if (d.view == view.id) {
                    box.Take(ToSheet(view, d.textAt), 8.0, 4.0);
                }
            }
            for (const auto& symbol : sheet.symbols) {
                if (symbol.view == view.id) {
                    box.Take(symbol.at, 6.0, 6.0);
                }
            }
            boxes.push_back(box);
        }
        for (const auto& note : sheet.notes) {
            const View* view = FindView(sheet, note.view); // None for notes that were on the sheet before
            const auto text = view ? TextOf(note, *model_.Geometry(sheet, *view), info_.unit, drawing.standard).value_or("") : note.text;
            const Vec2 size = SizeOfText(text);
            boxes.push_back({note.view, {note.at.u, note.at.v - size.v + kLineOfText}, {note.at.u + size.u, note.at.v + kLineOfText}});
        }
        const auto [blockLow, blockHigh] = TitleBlockAndNotesArea(drawing, sheet);
        std::vector<Box> taken{{0, blockLow, blockHigh}};
        if (const auto table = TableBox(drawing, index)) {
            taken.push_back(*table);
        }
        int count = 0;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const auto& box = boxes[i];
            count += box.low.u < kFrameMargin || box.low.v < kFrameMargin || box.high.u > sheet.width - kFrameMargin || box.high.v > sheet.height - kFrameMargin ? 1 : 0;
            count += static_cast<int>(std::count_if(taken.begin(), taken.end(), [&](const Box& other) { return box.Meets(other); }));
            for (std::size_t k = i + 1; k < boxes.size(); ++k) {
                count += box.owner != boxes[k].owner && box.Meets(boxes[k]) ? 1 : 0;
            }
        }
        return count;
    }

    /// The parts list on the empty sheet, which the views stay clear of.
    void ReserveTable(const Drawing& drawing, std::size_t index) {
        if (const auto table = TableBox(drawing, index)) {
            table_ = table;
        }
    }

private:
    static Vec2 SizeOfText(const std::string& text) {
        double wide = 0.0;
        int lines = 0;
        for (std::size_t from = 0; from <= text.size();) {
            const auto end = std::min(text.find('\n', from), text.size());
            wide = std::max(wide, TextWidth(std::string_view(text).substr(from, end - from), 3.5));
            ++lines;
            from = end + 1;
        }
        return {wide, lines * kLineOfText};
    }

    std::optional<Box> TableBox(const Drawing& drawing, std::size_t index) const {
        const Sheet& sheet = drawing.sheets[index];
        const auto list = std::find_if(sheet.tables.begin(), sheet.tables.end(), [](const Table& each) { return each.kind == TableKind::Parts; });
        if (list == sheet.tables.end()) {
            return std::nullopt;
        }
        Drawing alone = drawing;
        Sheet& only = alone.sheets[index];
        only.views.clear();
        only.dimensions.clear();
        only.notes.clear();
        only.symbols.clear();
        std::erase_if(only.tables, [&](const Table& each) { return each.id != list->id; });
        only.tables.front().view = 0;
        auto listed = InfoOf(info_, front_.source);
        KeepBodies(listed, front_.bodies);
        for (const auto& area : Compose(alone, index, model_, listed).areas) {
            if (area.owner == list->id) {
                return Box{0, area.low, area.high};
            }
        }
        return std::nullopt;
    }

    /// Where the views may go: above or below the title block, and beside or above the parts list, whichever is larger.
    std::array<Vec2, 2> Area(const Sheet& sheet) const {
        auto [low, high] = FreeArea(sheet);
        if (!table_) {
            return {low, high};
        }
        const std::array<std::array<Vec2, 2>, 4> choices{{{Vec2{low.u, low.v}, Vec2{table_->low.u, high.v}},
                                                          {Vec2{table_->high.u, low.v}, Vec2{high.u, high.v}},
                                                          {Vec2{low.u, table_->high.v}, Vec2{high.u, high.v}},
                                                          {Vec2{low.u, low.v}, Vec2{high.u, table_->low.v}}}};
        const auto space = [](const std::array<Vec2, 2>& area) { return std::max(0.0, area[1].u - area[0].u) * std::max(0.0, area[1].v - area[0].v); };
        return *std::max_element(choices.begin(), choices.end(), [&](const auto& a, const auto& b) { return space(a) < space(b); });
    }

    bool Place(Drawing& drawing, Sheet& sheet, const Plan& plan, double scale, FirstDrawing& made) const {
        const auto [low, high] = Area(sheet);
        const Vec2 room = Sub(high, low);
        const bool third = drawing.projection == Projection::ThirdAngle;
        const double around = isAssembly_ && options_.partsList ? 44.0 : 0.0; // Balloons stand around the picture.
        const double deep = depth_ * scale;
        double column = plan.side ? deep : 0.0;
        double row = plan.above ? deep : 0.0;
        double cornerScale = 0.0;
        if (options_.isometric) {
            // In the corner between the three views, or in the row or column that nothing else needs.
            const double wideRoom = plan.side ? std::max(column + kLeastGap, room.u - size_.u * scale - 2.0 * kLeastGap) : room.u - size_.u * scale - 3.0 * kLeastGap;
            const double highRoom = plan.above ? (plan.side ? std::max(row + kLeastGap, room.v - size_.v * scale - 2.0 * kLeastGap) : room.v - 2.0 * kLeastGap)
                                               : room.v - size_.v * scale - 3.0 * kLeastGap;
            for (const double usual : kScales) {
                if (usual <= scale && solid_.u * usual + around <= wideRoom && solid_.v * usual + around <= highRoom) {
                    cornerScale = usual;
                    break;
                }
            }
            if (cornerScale <= 0.0) {
                return false;
            }
            column = std::max(column, solid_.u * cornerScale + around);
            if (!plan.above || plan.side) {
                row = std::max(row, solid_.v * cornerScale + around);
            }
        }
        const Vec2 face = Mul(size_, scale);
        const double gapU = (room.u - face.u - column) / (column > 0.0 ? 3.0 : 2.0);
        const double gapV = (room.v - face.v - row) / (row > 0.0 ? 3.0 : 2.0);
        if (gapU < kLeastGap || gapV < kLeastGap) {
            return false;
        }
        const double left = low.u + gapU + 0.5 * face.u;
        const double right = low.u + 2.0 * gapU + face.u + 0.5 * column;
        // In third angle the view from above is above the front, in first angle below it.
        const double faceAt = third ? low.v + gapV + 0.5 * face.v : high.v - gapV - 0.5 * face.v;
        const double rowAt = third ? low.v + 2.0 * gapV + face.v + 0.5 * row : high.v - 2.0 * gapV - face.v - 0.5 * row;

        View front = front_;
        front.scale = scale;
        made.views = {PlaceView(drawing, sheet, model_, front, {left, faceAt})};
        const auto add = [&](const Vec2& direction, const Vec2& center) {
            View view;
            view.kind = ViewKind::Projected;
            view.parent = made.views[0];
            view.scaleOfParent = true;
            view.hiddenLines = front.hiddenLines;
            view.tangentEdges = front.tangentEdges;
            view.shaded = front.shaded;
            view.direction = direction;
            made.views.push_back(PlaceView(drawing, sheet, model_, view, center));
        };
        if (plan.above) {
            add({0.0, third ? 1.0 : -1.0}, {left, rowAt});
        }
        if (plan.side) {
            add({1.0, 0.0}, {right, faceAt});
        }
        if (options_.isometric) {
            View corner = corner_;
            corner.scale = cornerScale;
            made.views.push_back(PlaceView(drawing, sheet, model_, corner, {right, plan.side || !plan.above ? rowAt : 0.5 * (low.v + high.v)}));
        }
        return true;
    }

    /// One note for each kind of hole, stacked beside the upper right corner of its view.
    void AddHoleNotes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, FirstDrawing& made) const {
        std::set<std::string> said;
        for (const int id : views) {
            const View view = *FindView(std::as_const(sheet), id);
            const auto geometry = model_.Geometry(sheet, view);
            const Vec2 top = ToSheet(view, geometry->high);
            // The upper ones get the upper notes, so that their arrows do not cross.
            std::vector<const Hole*> holes;
            for (const auto& hole : geometry->holes) {
                holes.push_back(&hole);
            }
            std::stable_sort(holes.begin(), holes.end(), [](const Hole* a, const Hole* b) { return a->at.u + a->at.v < b->at.u + b->at.v; });
            double up = top.v + (options_.sizes ? 10.0 : 5.0); // Radii have their texts just above the corner.
            std::vector<std::pair<std::string, Note>> notes;
            for (auto each = holes.rbegin(); each != holes.rend(); ++each) {
                const Hole& hole = **each;
                const SourceEdge* rim = nullptr;
                for (const auto& edge : geometry->edges) {
                    const bool isRim = edge.kind == SourceEdge::Kind::Circle && edge.visible && Distance(edge.center, hole.at) < 2.0 * kSame;
                    if (isRim && 2.0 * edge.radius <= std::max({hole.diameter, hole.boreDiameter, hole.sinkDiameter}) + 2.0 * kSame && (!rim || edge.radius > rim->radius)) {
                        rim = &edge;
                    }
                }
                if (!rim) {
                    continue;
                }
                Note note;
                note.view = id;
                note.text = kMeasuredText;
                note.height = 0.0;
                note.kind = NoteKind::Hole;
                note.anchors = {{rim->body, rim->edge, AnchorKind::Whole, rim->center}};
                auto text = HoleNoteText(*geometry, note.anchors.front(), info_.unit, drawing.standard);
                if (text && said.insert(*text).second) {
                    notes.emplace_back(std::move(*text), std::move(note));
                }
            }
            for (auto& [text, note] : notes) {
                const double high = SizeOfText(text).v;
                note.at = {top.u + 6.0, up + high - kLineOfText};
                up += high + 3.0;
                AddNote(drawing, sheet, std::move(note));
                ++made.notes;
            }
        }
    }

    void AddSizes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, FirstDrawing& made) const {
        AutoOptions sizes;
        sizes.unit = info_.unit;
        if (isAssembly_) { // Its parts have drawings of their own.
            sizes.holes = false;
            sizes.radii = false;
            sizes.places.reset();
        }
        for (const int id : views) {
            const std::vector<Dimension> before = sheet.dimensions;
            if (DimensionViews(drawing, sheet, {id}, model_, sizes) > kManySizes) {
                sheet.dimensions = before;
                auto fewer = sizes;
                fewer.places.reset();
                fewer.radii = false;
                static_cast<void>(DimensionViews(drawing, sheet, {id}, model_, fewer));
            }
        }
        // A hole with a note does not need its diameter once more.
        std::set<long long> noted;
        const auto round = [](double radius) { return std::llround(radius * 1.0e3); };
        for (const auto& note : sheet.notes) {
            const View* view = FindView(std::as_const(sheet), note.view);
            if (!view || note.anchors.empty()) { // It was on the sheet before.
                continue;
            }
            const auto geometry = model_.Geometry(sheet, *view);
            const auto* rim = geometry->Find(note.anchors.front().body, note.anchors.front().edge);
            for (const auto& hole : geometry->holes) {
                if (rim && Distance(hole.at, rim->center) < 2.0 * kSame) {
                    noted.insert({round(0.5 * hole.diameter), round(0.5 * hole.boreDiameter), round(0.5 * hole.sinkDiameter)});
                }
            }
        }
        std::erase_if(sheet.dimensions, [&](const Dimension& d) {
            if (d.kind != DimensionKind::Diameter || d.anchors.empty()) {
                return false;
            }
            const auto geometry = model_.Geometry(sheet, *FindView(std::as_const(sheet), d.view));
            const auto* rim = geometry->Find(d.anchors.front().body, d.anchors.front().edge);
            const bool isHole = rim && std::any_of(geometry->holes.begin(), geometry->holes.end(), [&](const Hole& hole) { return Distance(hole.at, rim->center) < 2.0 * kSame; });
            return isHole && noted.contains(round(rim->radius));
        });
        made.dimensions = static_cast<int>(sheet.dimensions.size());
    }

    const Model& model_;
    const DocumentInfo& info_;
    View front_;
    View corner_{};
    FirstDrawingOptions options_;
    bool isAssembly_ = false;
    Vec2 size_{};
    Vec2 solid_{};
    double depth_ = 0.0;
    std::optional<Box> table_{};
};

} // namespace

View BestFront(const Sheet& sheet, const Model& model, const View& base, bool isAssembly) {
    View best = base;
    best.frame = FrameOf(StandardView::Front);
    if (isAssembly) {
        return best;
    }
    double most = -1.0e9;
    double largest = 0.0;
    for (const auto side : {StandardView::Front, StandardView::Top, StandardView::Right, StandardView::Left, StandardView::Back, StandardView::Bottom}) {
        View view = base;
        view.hiddenLines = true;
        view.frame = FrameOf(side);
        const auto geometry = model.Geometry(sheet, view);
        if (!geometry->error.empty()) {
            continue;
        }
        const Vec2 size = SizeOf(*geometry);
        if (IsRound(*geometry)) {
            View along = view;
            along.frame = {TowardViewer(view.frame), view.frame.up};
            if (SizeOf(*model.Geometry(sheet, along)).u > size.u) {
                best.frame = along.frame; // As it lies in the lathe
                return best;
            }
        }
        const double telling = Telling(*geometry);
        const double area = size.u * size.v;
        if (telling > most + 1.0e-6 || (telling > most - 1.0e-6 && area > largest * (1.0 + 1.0e-6))) {
            most = telling;
            largest = area;
            best.frame = view.frame;
        }
    }
    return best;
}

kernel::Result<FirstDrawing> MakeFirstDrawing(Drawing& drawing, std::size_t index, const Model& model, const DocumentInfo& info, const View& base,
                                              const FirstDrawingOptions& options) {
    using Out = kernel::Result<FirstDrawing>;
    if (model.Empty()) {
        return Out::Failure("Add a body first");
    }
    const Sheet& sheet = drawing.sheets.at(index);
    if (!sheet.views.empty()) {
        return Out::Failure("The sheet already has views");
    }
    const auto source = info.sources.find(base.source);
    const std::set<std::string> chosen(base.bodies.begin(), base.bodies.end());
    std::size_t bodies = 0;
    for (const auto& part : source != info.sources.end() ? source->second.parts : info.parts) {
        bodies += static_cast<std::size_t>(std::count_if(part.bodies.begin(), part.bodies.end(), [&](const std::string& body) { return chosen.empty() || chosen.contains(body); }));
    }
    const bool isAssembly = bodies > 1;
    const View front = BestFront(sheet, model, base, isAssembly);
    if (const auto geometry = model.Geometry(sheet, front); !geometry->error.empty()) {
        return Out::Failure(geometry->error);
    }

    Drawing start = drawing;
    if (isAssembly && options.partsList) {
        Sheet& on = start.sheets[index];
        AddTable(start, on, {0, TableKind::Parts, TablePlace(on, TableKind::Parts), 0, {}, {}});
    }
    Maker maker(model, info, front, options, isAssembly);
    maker.ReserveTable(start, index);
    const Plan plan = maker.Needed(start, index);
    std::optional<std::pair<Drawing, FirstDrawing>> best;
    int fewest = 0;
    double largest = 0.0; // That fits
    for (const double scale : kScales) {
        if (scale < 0.49 * largest) {
            break; // Much smaller views are no better than some texts that touch.
        }
        Drawing next = start;
        FirstDrawing made;
        if (!maker.Make(next, next.sheets[index], plan, scale, made)) {
            continue;
        }
        const int conflicts = maker.Conflicts(next, index);
        if (!best || conflicts < fewest) {
            fewest = conflicts;
            made.isCrowded = conflicts > 0;
            best = {std::move(next), std::move(made)};
        }
        largest = std::max(largest, scale);
        if (fewest == 0) {
            break;
        }
    }
    if (!best) {
        return Out::Failure("The model is too large for this sheet. Choose larger paper in Sheet Setup");
    }
    if (isAssembly && options.partsList && (info.sources.contains(base.source) || !base.bodies.empty())) {
        for (auto& table : best->first.sheets[index].tables) {
            table.view = table.kind == TableKind::Parts && table.view == 0 ? best->second.views.front() : table.view;
        }
    }
    drawing = std::move(best->first);
    return Out::Success(std::move(best->second));
}

} // namespace spark3d::drawing
