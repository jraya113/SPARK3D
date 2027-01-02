#include "spark3d/drawing/first_drawing.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "first_drawing_room.hpp"
#include "first_drawing_sizes.hpp"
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
constexpr double kClear = 4.0;       // Between what belongs to one view and the next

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

/// Whether the view shows more than level and upright edges.
bool HasShape(const ViewGeometry& geometry) {
    return std::any_of(geometry.edges.begin(), geometry.edges.end(), [](const SourceEdge& edge) {
        const bool isStraight = edge.kind == SourceEdge::Kind::Line && (std::abs(edge.end.u - edge.start.u) < kSame || std::abs(edge.end.v - edge.start.v) < kSame);
        return edge.visible && !isStraight && edge.kind != SourceEdge::Kind::SideCircle;
    });
}

/// Whether two views look the same, as the front of a turned part and what is above it do.
bool LooksLike(const ViewGeometry& a, const ViewGeometry& b) {
    const auto drawn = [](const ViewGeometry& geometry) {
        std::array<double, 2> length{};
        for (const auto& curve : geometry.curves) {
            if (curve.line == LineClass::Visible || curve.line == LineClass::Tangent) {
                for (std::size_t i = 0; i + 1 < curve.curve.points.size(); ++i) {
                    length[curve.line == LineClass::Visible ? 0 : 1] += Distance(curve.curve.points[i], curve.curve.points[i + 1]);
                }
            }
        }
        return length;
    };
    const auto one = drawn(a);
    const auto two = drawn(b);
    const double slack = 2.0e-3 * (one[0] + 1.0);
    return Distance(SizeOf(a), SizeOf(b)) < 1.0e-2 && std::abs(one[0] - two[0]) < slack && std::abs(one[1] - two[1]) < slack;
}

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
        const auto fromFront = model_.Geometry(sheet, *FindView(sheet, made.views[0]));
        const auto fromAbove = model_.Geometry(sheet, *FindView(sheet, made.views[1]));
        // A turned part looks the same from above as from the front.
        if (IsRoundOutline(*model_.Geometry(sheet, *FindView(sheet, made.views[2]))) && LooksLike(*fromFront, *fromAbove)) {
            plan.above = false;
        }
        plan.above = plan.above || !plan.side; // One view alone does not show how deep the part is.
        return plan;
    }

    /// Everything at this scale. False when there is no room for the views, which stay apart by `margins`.
    bool Make(Drawing& drawing, Sheet& sheet, const Plan& plan, double scale, FirstDrawing& made, const std::vector<Margins>& margins = {}) const {
        if (!Place(drawing, sheet, plan, scale, made, margins)) {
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

    /// What the sheet looks like, and what the views must stay clear of.
    SheetRoom Room(const Drawing& drawing, std::size_t index) const {
        const auto [low, high] = TitleBlockAndNotesArea(drawing, drawing.sheets[index]);
        std::vector<Area> taken{{0, low, high}};
        if (const auto table = TableBox(drawing, index)) {
            taken.push_back(*table);
        }
        return {drawing, index, model_, info_, taken};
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

    std::optional<Area> TableBox(const Drawing& drawing, std::size_t index) const {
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
                return Area{0, area.low, area.high};
            }
        }
        return std::nullopt;
    }

    /// Where the views may go: above or below the title block, and beside or above the parts list, whichever is larger.
    std::array<Vec2, 2> Free(const Sheet& sheet) const {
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

    bool Place(Drawing& drawing, Sheet& sheet, const Plan& plan, double scale, FirstDrawing& made, const std::vector<Margins>& margins = {}) const {
        const auto [low, high] = Free(sheet);
        const Vec2 room = Sub(high, low);
        const bool third = drawing.projection == Projection::ThirdAngle;
        const double around = isAssembly_ && options_.partsList ? 44.0 : 0.0; // Balloons stand around the picture.
        const double deep = depth_ * scale;
        double column = plan.side ? deep : 0.0;
        double row = plan.above ? deep : 0.0;
        double cornerScale = 0.0;
        // How far apart things must be: before the front, between it and the next view, and behind that
        std::array<double, 3> gapsU{kLeastGap, kLeastGap, kLeastGap};
        std::array<double, 3> gapsV = gapsU;
        if (!margins.empty()) {
            const std::size_t above = 1;
            const std::size_t side = plan.above ? 2 : 1;
            const Margins none;
            const Margins& front = margins[0];
            const Margins& over = plan.above ? margins[above] : none;
            const Margins& beside = plan.side ? margins[side] : none;
            const Margins& picture = options_.isometric ? margins.back() : none;
            const double left = std::max(front.low.u, over.low.u);
            const double middle = std::max(front.high.u, over.high.u) + std::max(beside.low.u, picture.low.u);
            const double right = std::max(beside.high.u, picture.high.u);
            gapsU = {std::max(kLeastGap, left + kClear), std::max(kLeastGap, middle + kClear), std::max(0.5 * kLeastGap, right + kClear)};
            // Upwards, as the sheet counts
            const double nearFront = third ? std::max(front.low.v, beside.low.v) : std::max(front.high.v, beside.high.v);
            const double between = third ? std::max(front.high.v, beside.high.v) + std::max(over.low.v, picture.low.v)
                                         : std::max(front.low.v, beside.low.v) + std::max(over.high.v, picture.high.v);
            const double behind = third ? std::max(over.high.v, picture.high.v) : std::max(over.low.v, picture.low.v);
            gapsV = {std::max(0.5 * kLeastGap, nearFront + kClear), std::max(kLeastGap, between + kClear), std::max(0.5 * kLeastGap, behind + kClear)};
        }
        const double apartU = gapsU[0] + gapsU[1] + gapsU[2];
        const double apartV = gapsV[0] + gapsV[1] + gapsV[2];
        if (options_.isometric) {
            // In the corner between the three views, or in the row or column that nothing else needs.
            const double besideFront = room.u - size_.u * scale - apartU;
            const double overFront = room.v - size_.v * scale - apartV;
            const double wideRoom = plan.side ? std::max(column, besideFront) : besideFront;
            const double highRoom = plan.above ? (plan.side ? std::max(row, overFront) : room.v - gapsV[0] - gapsV[2]) : overFront;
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
        const double spareU = room.u - face.u - column - apartU;
        const double spareV = room.v - face.v - row - apartV;
        if (spareU < 0.0 || spareV < 0.0) {
            return false;
        }
        const double left = low.u + gapsU[0] + spareU / 3.0 + 0.5 * face.u;
        const double right = left + 0.5 * face.u + gapsU[1] + spareU / 3.0 + 0.5 * column;
        // In third angle the view from above is above the front, in first angle below it.
        const double up = third ? 1.0 : -1.0;
        const double faceAt = (third ? low.v : high.v) + up * (gapsV[0] + spareV / 3.0 + 0.5 * face.v);
        const double rowAt = faceAt + up * (0.5 * face.v + gapsV[1] + spareV / 3.0 + 0.5 * row);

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

    /// Radii have their texts just above the upper right corner, see AutoDimensions.
    static int RowsOfRadii(const ViewGeometry& geometry) {
        std::set<long long> sizes;
        for (const auto& edge : geometry.edges) {
            if (edge.visible && edge.kind == SourceEdge::Kind::Circle && edge.sweep <= kPi + 1.0e-6) {
                sizes.insert(std::llround(edge.radius * 1.0e4));
            }
        }
        return std::max(1, static_cast<int>(sizes.size()));
    }

    /// One note for each kind of hole, stacked beside the upper right corner of its view.
    void AddHoleNotes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, FirstDrawing& made) const {
        for (const int id : views) {
            std::set<std::string> said; // Views from different sides show different holes.
            const View view = *FindView(std::as_const(sheet), id);
            const auto geometry = model_.Geometry(sheet, view);
            const Vec2 top = ToSheet(view, geometry->high);
            // The upper ones get the upper notes, so that their arrows do not cross.
            std::vector<const Hole*> holes;
            for (const auto& hole : geometry->holes) {
                holes.push_back(&hole);
            }
            std::stable_sort(holes.begin(), holes.end(), [](const Hole* a, const Hole* b) { return a->at.u + a->at.v < b->at.u + b->at.v; });
            double up = top.v + (options_.sizes ? 10.0 + 8.0 * (RowsOfRadii(*geometry) - 1) : 5.0);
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
        AddFirstSizes(drawing, sheet, views, model_, sizes);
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
    std::optional<Area> table_{};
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
        if (IsRoundOutline(*geometry)) {
            View along = view;
            along.frame = {TowardViewer(view.frame), view.frame.up};
            if (SizeOf(*model.Geometry(sheet, along)).u > size.u) {
                // As it lies in the lathe, turned so that the viewer sees a keyway
                const Vec3 axis = along.frame.right;
                Vec3 up = along.frame.up;
                for (int turn = 0; turn < 4; ++turn) {
                    along.frame = {axis, up};
                    if (const double told = Telling(*model.Geometry(sheet, along)); told > most + 1.0e-6 || turn == 0) {
                        most = told;
                        best.frame = along.frame;
                    }
                    up = Cross(axis, up);
                }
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
        if (scale < 0.24 * largest) {
            break; // Much smaller views are no better than some texts that touch.
        }
        Drawing next = start;
        FirstDrawing made;
        if (!maker.Make(next, next.sheets[index], plan, scale, made)) {
            continue;
        }
        largest = std::max(largest, scale);
        const auto consider = [&](Drawing& drawn, FirstDrawing& what, int conflicts) {
            if (!best || conflicts < fewest) {
                fewest = conflicts;
                what.isCrowded = conflicts > 0;
                best = {std::move(drawn), std::move(what)};
            }
        };
        const SheetRoom room = maker.Room(next, index);
        const int conflicts = room.Conflicts();
        std::vector<Margins> margins;
        for (const int id : made.views) {
            const auto found = room.MarginsOfViews().find(id);
            margins.push_back(found != room.MarginsOfViews().end() ? found->second : Margins{});
        }
        consider(next, made, conflicts);
        if (fewest > 0) { // Once more, now that the room is known that the sizes need
            Drawing again = start;
            FirstDrawing better;
            if (maker.Make(again, again.sheets[index], plan, scale, better, margins)) {
                const int left = maker.Room(again, index).Conflicts();
                consider(again, better, left);
            }
        }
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
