// Arranges the views of a building on sheets and adds their dimensions.
#include "spark3d/bim_engines/building_drawing.hpp"

#include "spark3d/bim/building_view.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::bim_engines {

namespace {

using drawing::BuildingView;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using drawing::ViewGeometry;
using kernel::Vec2;

constexpr double kMm = 1000.0;
constexpr double kFirstLine = 15.0; // From the building to the first line of dimensions, in mm on the paper
constexpr double kNextLine = 7.0;   // And from there to the next one
constexpr double kLevelLine = 9.0;  // From the building to the heights of the levels

struct Box {
    Vec2 low{};
    Vec2 high{};
};

std::string InCapitals(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(c < 0x80 ? std::toupper(c) : c); });
    return text;
}

/// Around the parts themselves, seen from one side
Box ExtentOf(const bim::IfcDocument& building, const BuildingView& view) {
    const auto frame = drawing::FrameOf(view);
    Box out{{1e300, 1e300}, {-1e300, -1e300}};
    for (const auto& part : building.Elements()) {
        const bool isPlan = view.kind == BuildingView::Kind::Plan || view.kind == BuildingView::Kind::Ceiling;
        if (part.type == bim::IfcElementType::Space || (isPlan && part.levelGlobalId != view.level)) {
            continue;
        }
        for (const double x : {part.bounds.min.x, part.bounds.max.x}) {
            for (const double y : {part.bounds.min.y, part.bounds.max.y}) {
                for (const double z : {part.bounds.min.z, part.bounds.max.z}) {
                    const Vec2 at = drawing::Project(frame, {x * kMm, y * kMm, z * kMm});
                    out.low = {std::min(out.low.u, at.u), std::min(out.low.v, at.v)};
                    out.high = {std::max(out.high.u, at.u), std::max(out.high.v, at.v)};
                }
            }
        }
    }
    return out;
}

/// One line of dimensions beside a plan
struct Stop {
    double at = 0.0;
    drawing::Anchor anchor;
};

/// Adds dimensions along the four sides of a plan.
class PlanSizes {
public:
    PlanSizes(Drawing& drawing, Sheet& sheet, const View& view, const ViewGeometry& geometry, const bim::IfcDocument& building)
        : drawing_(drawing), sheet_(sheet), view_(view), geometry_(geometry), building_(building) {
        prefix_ = drawing::SourcePrefix(view.source);
        for (const auto& part : building.Elements()) {
            if (part.levelGlobalId != view.building->level || (part.type != bim::IfcElementType::Wall && part.type != bim::IfcElementType::CurtainWall)) {
                continue;
            }
            const auto* left = Find(part.globalId, "left");
            const auto* right = Find(part.globalId, "right");
            if (left && right && Find(part.globalId, "middle")) { // Only walls along a line have a middle.
                for (const auto* edge : {left, right}) {
                    for (const auto& p : {edge->start, edge->end}) {
                        box_.low = {std::min(box_.low.u, p.u), std::min(box_.low.v, p.v)};
                        box_.high = {std::max(box_.high.u, p.u), std::max(box_.high.v, p.v)};
                    }
                }
                walls_.push_back(&part);
            }
        }
    }

    int Add() {
        if (walls_.empty()) {
            return 0;
        }
        for (const bool isLevel : {true, false}) {
            for (const bool isLow : {true, false}) {
                AddSide(isLevel, isLow);
            }
        }
        return count_;
    }

private:
    [[nodiscard]] const drawing::SourceEdge* Find(const std::string& id, const char* name) const { return geometry_.Find(prefix_ + id, name); }

    /// `isLevel`: the line runs from left to right. `isLow`: below the plan, or at its left.
    void AddSide(bool isLevel, bool isLow) {
        const double edge = isLevel ? (isLow ? box_.low.v : box_.high.v) : (isLow ? box_.low.u : box_.high.u);
        const auto across = [&](const Vec2& p) { return isLevel ? p.v : p.u; };
        std::vector<Stop> openings;
        std::vector<Stop> faces;
        std::set<std::string> outside; // The walls along this side
        for (const auto* wall : walls_) {
            const auto* middle = Find(wall->globalId, "middle");
            const double wayAlong = std::abs(isLevel ? middle->end.u - middle->start.u : middle->end.v - middle->start.v);
            const double wayAcross = std::abs(across(middle->end) - across(middle->start));
            constexpr double kStraight = 0.01;
            constexpr double kReach = 600.0;
            if (wayAcross < kStraight * wayAlong && std::abs(across(middle->start) - edge) < kReach) {
                outside.insert(wall->globalId);
            } else if (wayAlong < kStraight * wayAcross && std::min(std::abs(across(middle->start) - edge), std::abs(across(middle->end) - edge)) < kReach) {
                for (const char* face : {"left", "right"}) {
                    AddStop(faces, wall->globalId, face, isLevel);
                }
            }
        }
        if (faces.size() < 2) {
            return; // The building does not end at right angles here.
        }
        Sort(faces);
        for (const auto& part : building_.Elements()) {
            if (outside.contains(part.hostGlobalId) && Find(part.globalId, "start")) {
                AddStop(openings, part.globalId, "start", isLevel);
                AddStop(openings, part.globalId, "end", isLevel);
            }
        }
        double line = edge + (isLow ? -1.0 : 1.0) * kFirstLine / view_.scale;
        const double step = (isLow ? -1.0 : 1.0) * kNextLine / view_.scale;
        if (!openings.empty()) {
            openings.push_back(faces.front());
            openings.push_back(faces.back());
            Sort(openings);
            AddChain(openings, line, isLevel);
            line += step;
        }
        if (!isLow) {
            return; // The walls and the whole length are said once.
        }
        if (faces.size() > 2) {
            AddChain(faces, line, isLevel);
            line += step;
        }
        AddChain({faces.front(), faces.back()}, line, isLevel);
    }

    void AddStop(std::vector<Stop>& stops, const std::string& id, const char* name, bool isLevel) const {
        if (const auto* edge = Find(id, name)) {
            stops.push_back({isLevel ? edge->middle.u : edge->middle.v, {prefix_ + id, name, drawing::AnchorKind::Whole, edge->middle}});
        }
    }

    static void Sort(std::vector<Stop>& stops) {
        std::stable_sort(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) { return a.at < b.at; });
        constexpr double kSame = 0.5; // mm
        stops.erase(std::unique(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) { return b.at - a.at < kSame; }), stops.end());
    }

    void AddChain(const std::vector<Stop>& stops, double line, bool isLevel) {
        for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
            const double middle = 0.5 * (stops[i].at + stops[i + 1].at);
            auto made = drawing::MakeDimension(view_, geometry_, {stops[i].anchor, stops[i + 1].anchor}, isLevel ? Vec2{middle, line} : Vec2{line, middle});
            if (made) {
                made.value.decimals = 0;
                static_cast<void>(drawing::AddDimension(drawing_, sheet_, std::move(made.value)));
                ++count_;
            }
        }
    }

    Drawing& drawing_;
    Sheet& sheet_;
    const View& view_;
    const ViewGeometry& geometry_;
    const bim::IfcDocument& building_;
    std::string prefix_;
    std::vector<const bim::IfcElement*> walls_;
    Box box_{{1e300, 1e300}, {-1e300, -1e300}};
    int count_ = 0;
};

class SheetMaker {
public:
    SheetMaker(const bim::IfcDocument& building, const BuildingSheets& wish, const drawing::Model& model) : building_(building), wish_(wish), model_(model) {}

    kernel::Result<Drawing> Make() {
        using Out = kernel::Result<Drawing>;
        drawing_ = drawing::NewDrawing();
        drawing_.standard = drawing::DimensionStandard::Iso; // Without the general tolerances of machine parts
        drawing_.titleBlock.title = building_.ProjectName();
        auto& style = drawing_.styles.dimensions.front();
        style.height = 2.5;
        style.arrow = 2.0;
        style.head = drawing::ArrowHead::Slash;
        style.decimals = 0;
        drawing::ResizeSheet(drawing_.sheets.front(), wish_.width, wish_.height);
        if (wish_.plans || wish_.ceilings) {
            if (auto problem = AddPlans(); !problem.empty()) {
                return Out::Failure(std::move(problem));
            }
        }
        if (scale_ <= 0.0 && !ChooseScale(SideViews())) {
            return Out::Failure(TooSmall());
        }
        ChooseSideScale();
        if (wish_.elevations) {
            AddSideSheets(Elevations(), "Elevations");
        }
        if (wish_.sections) {
            AddSideSheets(Sections(), "Sections");
            MarkSections();
        }
        if (isFirst_) {
            return Out::Failure("Choose at least one kind of view");
        }
        return Out::Success(std::move(drawing_));
    }

private:
    [[nodiscard]] static std::string TooSmall() { return "The building does not fit on this paper. Choose a larger sheet or a smaller scale."; }

    Sheet& NextSheet(const std::string& name) {
        Sheet& sheet = std::exchange(isFirst_, false) ? drawing_.sheets.front() : drawing::AddSheet(drawing_);
        sheet.name = name;
        return sheet;
    }

    [[nodiscard]] std::vector<bim::IfcLevel> Levels() const {
        std::vector<bim::IfcLevel> out;
        for (const auto& level : building_.Levels()) {
            const bool isWanted = wish_.levels.empty() || std::find(wish_.levels.begin(), wish_.levels.end(), level.globalId) != wish_.levels.end();
            const bool hasWalls = std::any_of(building_.Elements().begin(), building_.Elements().end(), [&](const bim::IfcElement& part) { return part.levelGlobalId == level.globalId; });
            if (isWanted && hasWalls) {
                out.push_back(level);
            }
        }
        std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.elevationMeters < b.elevationMeters; });
        return out;
    }

    /// Room for dimensions, axes and names on each side of a view, in mm on the paper
    [[nodiscard]] Box RoomAround(const BuildingView& view, double scale) const {
        if (view.kind == BuildingView::Kind::Plan || view.kind == BuildingView::Kind::Ceiling) {
            return {{47.0, 47.0}, {14.0, 32.0}};
        }
        constexpr double kClear = 6.0; // From the names of the levels to the next view
        return {{16.0, 10.0}, {bim::LevelNamesReach(building_, 1.0 / scale, wish_.imperial) + kClear, 34.0}};
    }

    /// Room for one view with what is around it, in mm on the paper
    [[nodiscard]] static Vec2 RoomFor(const Box& extent, const Box& around, double scale) {
        return {(extent.high.u - extent.low.u) * scale + around.low.u + around.high.u, (extent.high.v - extent.low.v) * scale + around.low.v + around.high.v};
    }

    [[nodiscard]] Vec2 Paper() const {
        const auto free = drawing::FreeArea(drawing_.sheets.front());
        return {free[1].u - free[0].u, free[1].v - free[0].v};
    }

    /// The largest scale at which each of the views has room on a sheet of its own
    bool ChooseScale(const std::vector<BuildingView>& views) {
        const Vec2 paper = Paper();
        const auto fits = [&](double scale) {
            return std::all_of(views.begin(), views.end(), [&](const BuildingView& view) {
                const Vec2 room = RoomFor(ExtentOf(building_, view), RoomAround(view, scale), scale);
                return room.u <= paper.u && room.v <= paper.v;
            });
        };
        if (wish_.scale > 0.0) {
            scale_ = wish_.scale;
            return fits(scale_);
        }
        const auto& scales = BuildingScales(wish_.imperial);
        const auto best = std::find_if(scales.begin(), scales.end(), fits);
        scale_ = best == scales.end() ? 0.0 : *best;
        return best != scales.end();
    }

    /// Takes the next smaller usual scale when a sheet would only have room for one elevation.
    void ChooseSideScale() {
        const auto& scales = BuildingScales(wish_.imperial);
        const auto now = std::find(scales.begin(), scales.end(), scale_);
        if (wish_.scale > 0.0 || now == scales.end() || std::next(now) == scales.end()) {
            return;
        }
        const Vec2 paper = Paper();
        double both = 0.0;
        double tall = 0.0;
        const auto views = SideViews();
        for (std::size_t i = 0; i < 2; ++i) {
            const Vec2 room = RoomFor(ExtentOf(building_, views[i]), RoomAround(views[i], scale_), scale_);
            both += room.u;
            tall += room.v;
        }
        if (both > paper.u && tall > paper.v) {
            scale_ = *std::next(now);
        }
    }

    std::string AddPlans() {
        const auto levels = Levels();
        if (levels.empty()) {
            return "The building has no parts yet";
        }
        std::vector<std::pair<BuildingView, std::string>> views;
        for (const auto& [kind, isWanted, title] : {std::tuple(BuildingView::Kind::Plan, wish_.plans, " Plan"), std::tuple(BuildingView::Kind::Ceiling, wish_.ceilings, " Ceiling")}) {
            for (const auto& level : levels) {
                if (isWanted) {
                    BuildingView view;
                    view.kind = kind;
                    view.level = level.globalId;
                    views.emplace_back(view, level.name + title);
                }
            }
        }
        std::vector<BuildingView> all;
        std::transform(views.begin(), views.end(), std::back_inserter(all), [](const auto& each) { return each.first; });
        if (!ChooseScale(all)) {
            return TooSmall();
        }
        for (const auto& [shown, name] : views) {
            Sheet& sheet = NextSheet(name);
            const auto free = drawing::FreeArea(sheet);
            const Vec2 center{0.5 * (free[0].u + free[1].u), 0.5 * (free[0].v + free[1].v)};
            const View view = Place(sheet, shown, name, center);
            if (shown.kind == BuildingView::Kind::Plan) {
                plans_.emplace_back(sheet.id, view.id);
                if (wish_.dimensions) {
                    AddPlanDimensions(drawing_, sheet, view, *model_.Geometry(sheet, view), building_);
                }
            }
        }
        return {};
    }

    /// `center`: the middle of the view with the room around it
    View Place(Sheet& sheet, const BuildingView& shown, const std::string& name, const Vec2& center) {
        const Box extent = ExtentOf(building_, shown);
        const Box around = RoomAround(shown, scale_);
        View view;
        view.building = shown;
        view.frame = drawing::FrameOf(shown);
        view.scale = scale_;
        view.showLabel = true;
        view.centerMarks = false;
        view.name = InCapitals(name);
        view.at = {center.u - 0.5 * (extent.low.u + extent.high.u) * scale_ + 0.5 * (around.low.u - around.high.u),
                   center.v - 0.5 * (extent.low.v + extent.high.v) * scale_ + 0.5 * (around.low.v - around.high.v)};
        return *drawing::FindView(sheet, drawing::AddView(drawing_, sheet, std::move(view)));
    }

    [[nodiscard]] static std::vector<std::pair<BuildingView, std::string>> Elevations() {
        std::vector<std::pair<BuildingView, std::string>> out;
        for (const auto& [direction, name] : {std::pair(90.0, "South Elevation"), std::pair(180.0, "East Elevation"), std::pair(270.0, "North Elevation"), std::pair(0.0, "West Elevation")}) {
            BuildingView view;
            view.kind = BuildingView::Kind::Elevation;
            view.direction = direction;
            view.marks = false;
            out.emplace_back(view, name);
        }
        return out;
    }

    /// Through the middle of the building, but not along a wall
    [[nodiscard]] std::vector<std::pair<BuildingView, std::string>> Sections() const {
        std::vector<std::pair<BuildingView, std::string>> out;
        BuildingView top;
        bim::Aabb3 all{{1e300, 1e300, 0.0}, {-1e300, -1e300, 0.0}};
        for (const auto& part : building_.Elements()) {
            all.min = {std::min(all.min.x, part.bounds.min.x), std::min(all.min.y, part.bounds.min.y), 0.0};
            all.max = {std::max(all.max.x, part.bounds.max.x), std::max(all.max.y, part.bounds.max.y), 0.0};
        }
        for (const bool alongX : {true, false}) {
            const double low = alongX ? all.min.y : all.min.x;
            const double high = alongX ? all.max.y : all.max.x;
            const double at = FreePlace(alongX, low, high);
            BuildingView view;
            view.kind = BuildingView::Kind::Section;
            view.direction = alongX ? 90.0 : 180.0;
            view.marks = false;
            view.at = alongX ? kernel::Vec3{0.0, at * kMm, 0.0} : kernel::Vec3{at * kMm, 0.0, 0.0};
            out.emplace_back(view, alongX ? "Section A-A" : "Section B-B");
        }
        return out;
    }

    /// The place closest to the middle that is not in a wall which runs along the section
    [[nodiscard]] double FreePlace(bool alongX, double low, double high) const {
        const double middle = 0.5 * (low + high);
        const auto isFree = [&](double at) {
            return std::none_of(building_.Elements().begin(), building_.Elements().end(), [&](const bim::IfcElement& part) {
                const double from = alongX ? part.bounds.min.y : part.bounds.min.x;
                const double to = alongX ? part.bounds.max.y : part.bounds.max.x;
                const double length = alongX ? part.bounds.max.x - part.bounds.min.x : part.bounds.max.y - part.bounds.min.y;
                constexpr double kGap = 0.1;
                return part.type == bim::IfcElementType::Wall && length > to - from && at > from - kGap && at < to + kGap;
            });
        };
        constexpr double kStep = 0.1;
        for (double away = 0.0; away < 0.5 * (high - low); away += kStep) {
            for (const double at : {middle + away, middle - away}) {
                if (isFree(at)) {
                    return at;
                }
            }
        }
        return middle;
    }

    [[nodiscard]] std::vector<BuildingView> SideViews() const {
        std::vector<BuildingView> out;
        for (const auto& [view, name] : Elevations()) {
            out.push_back(view);
        }
        return out;
    }

    /// Puts the views in rows, as many on a sheet as have room.
    void AddSideSheets(const std::vector<std::pair<BuildingView, std::string>>& views, const std::string& name) {
        const Vec2 paper = Paper();
        Sheet* sheet = nullptr;
        double left = 0.0; // Of the next view
        double top = 0.0;  // Of its row
        double row = 0.0;  // The height of the row
        int count = 0;
        for (const auto& [view, title] : views) {
            const Vec2 room = RoomFor(ExtentOf(building_, view), RoomAround(view, scale_), scale_);
            if (sheet && left + room.u > paper.u) {
                left = 0.0;
                top += std::exchange(row, 0.0);
            }
            if (!sheet || top + room.v > paper.v) {
                sheet = &NextSheet(++count == 1 ? name : name + " " + std::to_string(count));
                left = top = row = 0.0;
            }
            const auto free = drawing::FreeArea(*sheet);
            const View placed = Place(*sheet, view, title, {free[0].u + left + 0.5 * room.u, free[1].v - top - 0.5 * room.v});
            if (wish_.dimensions) {
                AddLevelDimensions(*sheet, placed);
            }
            left += room.u;
            row = std::max(row, room.v);
        }
    }

    /// From level to level, at the left of the view
    void AddLevelDimensions(Sheet& sheet, const View& view) {
        const auto geometry = model_.Geometry(sheet, view);
        auto levels = building_.Levels();
        std::stable_sort(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return a.elevationMeters < b.elevationMeters; });
        const double line = ExtentOf(building_, *view.building).low.u - kLevelLine / view.scale;
        for (std::size_t i = 0; i + 1 < levels.size(); ++i) {
            const auto anchor = [&](std::size_t k) { return drawing::Anchor{bim::kLevelPart, levels[k].globalId, drawing::AnchorKind::Whole, {}}; };
            const double middle = 0.5 * (levels[i].elevationMeters + levels[i + 1].elevationMeters) * kMm;
            if (auto made = drawing::MakeDimension(view, *geometry, {anchor(i), anchor(i + 1)}, {line, middle})) {
                made.value.decimals = 0;
                static_cast<void>(drawing::AddDimension(drawing_, sheet, std::move(made.value)));
            }
        }
    }

    /// Shows in the plans where the sections are: a short thick line at both ends, an arrow the way one looks, and the letter.
    void MarkSections() {
        const auto sections = Sections();
        for (const auto& [sheetId, viewId] : plans_) {
            auto& sheet = *std::find_if(drawing_.sheets.begin(), drawing_.sheets.end(), [id = sheetId](const Sheet& each) { return each.id == id; });
            const View view = *drawing::FindView(sheet, viewId);
            const Box extent = ExtentOf(building_, *view.building);
            for (std::size_t i = 0; i < sections.size(); ++i) {
                const auto& at = sections[i].first.at;
                const bool alongX = i == 0;
                for (const bool isLow : {true, false}) {
                    const double side = isLow ? -1.0 : 1.0;
                    const Vec2 edge = alongX ? Vec2{isLow ? extent.low.u : extent.high.u, at.y} : Vec2{at.x, isLow ? extent.low.v : extent.high.v};
                    const auto place = [&](double out, double look) { // In mm on the paper, away from the building and the way one looks
                        const Vec2 by = alongX ? Vec2{side * out, look} : Vec2{-look, side * out};
                        return Vec2{edge.u + by.u / view.scale, edge.v + by.v / view.scale};
                    };
                    AddLine(sheet, view, {place(2.0, 0.0), place(7.0, 0.0)}, drawing::SketchStyle::Thick);
                    AddLine(sheet, view, {place(7.0, 0.0), place(7.0, 5.0)}, drawing::SketchStyle::Thin);
                    AddLine(sheet, view, {place(6.2, 3.0), place(7.0, 5.0), place(7.8, 3.0)}, drawing::SketchStyle::Thin);
                    drawing::Note note;
                    note.text = alongX ? "A" : "B";
                    note.height = 3.5;
                    const Vec2 letter = drawing::ToSheet(view, place(7.0, -3.5));
                    note.at = {letter.u - 1.2, letter.v - 1.75};
                    drawing::AddNote(drawing_, sheet, std::move(note));
                }
            }
        }
    }

    void AddLine(Sheet& sheet, const View& view, std::vector<Vec2> points, drawing::SketchStyle style) {
        drawing::SheetSketch line;
        line.view = view.id;
        line.points = std::move(points);
        line.style = style;
        drawing::AddSketch(drawing_, sheet, std::move(line));
    }

    const bim::IfcDocument& building_;
    const BuildingSheets& wish_;
    const drawing::Model& model_;
    Drawing drawing_;
    double scale_ = 0.0;
    bool isFirst_ = true;
    std::vector<std::pair<int, int>> plans_; // Sheet and view
};

} // namespace

const std::vector<double>& BuildingScales(bool imperial) {
    static const std::vector<double> kMetric{0.05, 0.04, 0.02, 0.01, 0.005, 0.002, 0.001};
    static const std::vector<double> kFeet{1.0 / 24.0, 1.0 / 48.0, 1.0 / 96.0, 1.0 / 192.0, 1.0 / 384.0, 1.0 / 768.0};
    return imperial ? kFeet : kMetric;
}

int AddPlanDimensions(Drawing& drawing, Sheet& sheet, const View& view, const ViewGeometry& geometry, const bim::IfcDocument& building) {
    return view.building && geometry.error.empty() ? PlanSizes(drawing, sheet, view, geometry, building).Add() : 0;
}

kernel::Result<Drawing> DrawingOf(const bim::IfcDocument& building, const BuildingSheets& wish) {
    using Out = kernel::Result<Drawing>;
    if (building.Elements().empty()) {
        return Out::Failure("The building has no parts yet");
    }
    const auto text = building.SerializeIfc4();
    if (!text) {
        return Out::Failure(text.error);
    }
    drawing::Model model({});
    model.SetBuilding(PainterFor(text.value, 0, wish.imperial));
    return SheetMaker(building, wish, model).Make();
}

} // namespace spark3d::bim_engines
