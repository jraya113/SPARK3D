// The pages of an assembly manual
#include "spark3d/presentation/assembly_manual.hpp"

#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::presentation {

namespace {

using drawing::Align;
using drawing::Pen;
using drawing::SheetGraphics;
using kernel::Vec2;
using kernel::Vec3;

constexpr double kMargin = 12.0;
constexpr double kGap = 6.0; // Between the steps of a page
constexpr double kPad = 3.0; // Between a frame and what is in it
constexpr double kFooter = 8.0;
constexpr double kNumberHeight = 9.0;
constexpr double kTitleHeight = 4.0;
constexpr double kNameHeight = 2.4;
constexpr double kCountHeight = 3.4;
constexpr double kLineSpacing = 1.7; // Of a text, in heights of its capital letters
constexpr double kShortestArrow = 3.0; // Less than that is hardly seen between the parts.
constexpr double kArrowGap = 4.0; // Between a part and the arrow beside it
constexpr double kLargestScale = 2.0;
constexpr int kColumns = 3; // Of the page with all parts
constexpr double kPartCell = 52.0;

constexpr int kArrowLayer = 1;
constexpr int kFrameLayer = 2;
constexpr drawing::Color kArrowColor{20, 95, 190};
constexpr drawing::Color kFrameColor{150, 155, 160};
constexpr std::array<double, 3> kNew{0.36, 0.62, 0.90};
constexpr std::array<double, 3> kThere{0.90, 0.91, 0.92};

struct Box {
    Vec2 low{};
    Vec2 high{};
    [[nodiscard]] double Width() const { return high.u - low.u; }
    [[nodiscard]] double Height() const { return high.v - low.v; }
};

double Distance(const Vec2& a, const Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v); }

/// The text in lines of this width. The last one that has room ends with "..." when there is more.
std::vector<std::string> Lines(const std::string& text, double width, double height, std::size_t most) {
    const auto fits = [&](const std::string& line) { return drawing::TextWidth(line, height) <= width; };
    std::vector<std::string> lines;
    std::string line;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find(' ', at), text.size());
        const std::string word = text.substr(at, end - at);
        at = end + 1;
        if (word.empty()) {
            continue;
        }
        if (!line.empty() && !fits(line + " " + word)) {
            lines.push_back(std::move(line));
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
    }
    if (!line.empty()) {
        lines.push_back(std::move(line));
    }
    const bool isCut = lines.size() > most;
    lines.resize(std::min(lines.size(), most));
    for (std::size_t i = 0; i < lines.size(); ++i) {
        auto& each = lines[i];
        if (fits(each) && !(isCut && i + 1 == lines.size())) {
            continue;
        }
        while (!each.empty() && !fits(each + "...")) {
            while (!each.empty() && (static_cast<unsigned char>(each.back()) & 0xC0U) == 0x80U) { // The rest of a UTF-8 letter
                each.pop_back();
            }
            if (!each.empty()) {
                each.pop_back();
            }
        }
        each += "...";
    }
    return lines;
}

/// Some bodies from the side of the manual, ready to be drawn at any scale.
class Picture {
public:
    Picture(std::vector<drawing::ModelBody> bodies, const std::map<std::string, Vec3>& moved, const drawing::Frame& frame)
        : model_(std::move(bodies), {}, {{1, moved, {}, true}}) {
        view_.id = 1;
        view_.frame = frame;
        view_.pictorial = true;
        view_.arrangement = 1;
        view_.centerMarks = false;
        geometry_ = model_.Geometry(sheet_, view_);
    }

    [[nodiscard]] const drawing::ViewGeometry& Geometry() const { return *geometry_; }
    [[nodiscard]] bool Empty() const { return geometry_->curves.empty() || !(Distance(geometry_->low, geometry_->high) > 0.0); }

    /// The largest scale at which it fits there.
    [[nodiscard]] double ScaleFor(const Box& box) const {
        const double width = std::max(geometry_->high.u - geometry_->low.u, 1.0e-6);
        const double height = std::max(geometry_->high.v - geometry_->low.v, 1.0e-6);
        return std::min(box.Width() / width, box.Height() / height);
    }

    /// Draws it in the middle of the box. Returns the view, to find places on the sheet.
    drawing::View Draw(const Box& box, double scale, bool shaded, SheetGraphics& out) const {
        auto view = view_;
        view.scale = scale;
        const Vec2 middle = geometry_->Center();
        view.at = {0.5 * (box.low.u + box.high.u) - scale * middle.u, 0.5 * (box.low.v + box.high.v) - scale * middle.v};
        if (shaded) {
            if (auto pixels = model_.Shading(sheet_, view); pixels && pixels->width > 0) {
                out.pictures.push_back({0, drawing::ToSheet(view, geometry_->low), drawing::ToSheet(view, geometry_->high), std::move(pixels), nullptr});
            }
        }
        for (const auto& drawn : geometry_->curves) {
            if (drawn.line != drawing::LineClass::Visible && drawn.line != drawing::LineClass::Tangent && drawn.line != drawing::LineClass::Trail) {
                continue;
            }
            const bool isTrail = drawn.line == drawing::LineClass::Trail;
            drawing::Stroke stroke{0, isTrail || drawn.line == drawing::LineClass::Tangent ? Pen::Thin : Pen::Tangent, drawn.curve};
            for (auto& p : stroke.curve.points) {
                p = drawing::ToSheet(view, p);
            }
            stroke.curve.center = drawing::ToSheet(view, stroke.curve.center);
            stroke.curve.radius *= scale;
            stroke.layer = isTrail ? kArrowLayer : 0;
            out.strokes.push_back(std::move(stroke));
        }
        return view;
    }

private:
    drawing::Model model_;
    drawing::Sheet sheet_;
    drawing::View view_;
    std::shared_ptr<const drawing::ViewGeometry> geometry_;
};

void AddLine(SheetGraphics& out, const Vec2& from, const Vec2& to) { out.strokes.push_back({0, Pen::Thin, drawing::Line(from, to), false, kFrameLayer}); }

void AddFrame(SheetGraphics& out, const Box& box) {
    const std::array<Vec2, 4> corners{box.low, Vec2{box.high.u, box.low.v}, box.high, Vec2{box.low.u, box.high.v}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        AddLine(out, corners[i], corners[(i + 1) % corners.size()]);
    }
}

drawing::Label& AddText(SheetGraphics& out, const std::string& text, const Vec2& at, double height, Align align = Align::Left, bool bold = false) {
    auto& label = out.labels.emplace_back();
    label.text = text;
    label.at = at;
    label.height = height;
    label.align = align;
    label.bold = bold;
    return label;
}

/// The head of an arrow, with its tip at `tip`.
void AddHead(SheetGraphics& out, const Vec2& tip, const Vec2& from) {
    const double length = Distance(tip, from);
    const double size = std::min(3.0, 0.8 * length);
    const Vec2 along{(tip.u - from.u) / length, (tip.v - from.v) / length};
    const Vec2 back{tip.u - size * along.u, tip.v - size * along.v};
    const double half = 0.35 * size;
    out.fills.push_back({0, {tip, {back.u - half * along.v, back.v + half * along.u}, {back.u + half * along.v, back.v - half * along.u}}, kArrowLayer});
}

class Pages {
public:
    Pages(const ManualModel& model, const std::vector<ManualStep>& steps, const ManualLayout& layout, const ManualProgress& goesOn)
        : model_(model), steps_(steps), layout_(layout), goesOn_(goesOn) {
        for (std::size_t i = 0; i < model.parts.size(); ++i) {
            for (const auto& body : model.parts[i].bodies) {
                partOf_[body] = i;
            }
        }
        for (const auto& body : model.bodies) {
            bodies_[body.id] = &body;
        }
    }

    /// False when it was stopped.
    bool Draw() {
        if (layout_.partsPage && !DrawParts()) {
            return false;
        }
        const std::size_t cells = steps_.size() + (layout_.finished ? 1 : 0);
        const auto [columns, rows] = Grid();
        const auto onPage = static_cast<std::size_t>(columns * rows);
        const double width = (layout_.width - 2.0 * kMargin - (columns - 1) * kGap) / columns;
        const double height = (layout_.height - 2.0 * kMargin - kFooter - (rows - 1) * kGap) / rows;
        for (std::size_t i = 0; i < cells; ++i) {
            if (!GoesOn(0.1 + 0.9 * static_cast<double>(i) / static_cast<double>(cells))) {
                return false;
            }
            if (i % onPage == 0) {
                AddPage();
            }
            const auto place = static_cast<int>(i % onPage);
            const double left = kMargin + (place % columns) * (width + kGap);
            const double top = layout_.height - kMargin - (place / columns) * (height + kGap);
            const Box box{{left, top - height}, {left + width, top}};
            i < steps_.size() ? DrawStep(i, box) : DrawFinished(box);
        }
        return true;
    }

    std::vector<SheetGraphics> Finish() {
        for (std::size_t i = 0; i < pages_.size(); ++i) {
            auto& page = pages_[i];
            const double right = layout_.width - kMargin;
            const std::string number = std::to_string(i + 1) + " / " + std::to_string(pages_.size());
            AddText(page, number, {right, kMargin}, 2.5, Align::Right);
            for (const auto& line : Lines(model_.title, right - kMargin - 30.0, 2.5, 1)) {
                AddText(page, line, {kMargin, kMargin}, 2.5);
            }
        }
        return std::move(pages_);
    }

private:
    /// Columns and rows of steps, for paper that stands upright or lies.
    [[nodiscard]] std::pair<int, int> Grid() const {
        const int shorter = layout_.stepsOnPage >= 4 ? 2 : 1;
        const int longer = std::max(1, layout_.stepsOnPage / shorter);
        return layout_.height >= layout_.width ? std::pair(shorter, longer) : std::pair(longer, shorter);
    }

    [[nodiscard]] bool GoesOn(double done) const { return !goesOn_ || goesOn_(done); }

    SheetGraphics& AddPage() {
        auto& page = pages_.emplace_back();
        page.width = layout_.width;
        page.height = layout_.height;
        page.styles.layers = {{kArrowLayer, "Arrows", {kArrowColor, 0.35}}, {kFrameLayer, "Frames", {kFrameColor, 0.18}}};
        return page;
    }

    [[nodiscard]] drawing::ModelBody BodyOf(const std::string& id, const std::array<double, 3>& color) const {
        drawing::ModelBody body;
        body.id = id;
        body.shape = bodies_.at(id)->shape;
        body.color = color;
        return body;
    }

    [[nodiscard]] std::string NameOf(std::size_t part) const { return part < model_.parts.size() ? model_.parts[part].name : std::string(); }

    /// One of a part, alone. Kept, because most parts are shown twice.
    const Picture& PartPicture(std::size_t part, const std::string& body) {
        auto& known = partPictures_[part];
        if (!known) {
            known = std::make_unique<Picture>(std::vector{BodyOf(body, bodies_.at(body)->color)}, std::map<std::string, Vec3>{}, layout_.view);
        }
        return *known;
    }

    /// A part with its count, and with its name when there are lines for it.
    void DrawPart(std::size_t part, const std::string& body, std::size_t count, const Box& box, std::size_t nameLines, SheetGraphics& out) {
        const double names = static_cast<double>(nameLines) * kLineSpacing * kNameHeight;
        const double below = names + kLineSpacing * kCountHeight;
        const Box room{{box.low.u + kPad, box.low.v + below + 1.0}, {box.high.u - kPad, box.high.v - kPad}};
        constexpr double kSmallest = 2.0; // With very many parts in one step, only their counts have room.
        if (const auto& picture = PartPicture(part, body); !picture.Empty() && room.Width() > kSmallest && room.Height() > kSmallest) {
            const double fit = picture.ScaleFor(room);
            // A screw at its true size can be held against the paper to find it.
            const bool isTrueSize = part < model_.parts.size() && model_.parts[part].isFastener && fit >= 1.0;
            picture.Draw(room, isTrueSize ? 1.0 : std::min(fit, kLargestScale), layout_.shaded, out);
        }
        const double middle = 0.5 * (box.low.u + box.high.u);
        AddText(out, std::to_string(count) + "x", {middle, box.low.v + names + 1.2}, kCountHeight, Align::Center, true);
        double v = box.low.v + names - kNameHeight;
        for (const auto& line : Lines(NameOf(part), box.Width() - kPad, kNameHeight, nameLines)) {
            AddText(out, line, {middle, v}, kNameHeight, Align::Center);
            v -= kLineSpacing * kNameHeight;
        }
    }

    struct Used {
        std::string body; // One of them
        std::size_t count = 0;
    };
    /// The parts of these bodies in the order of the parts list.
    [[nodiscard]] std::map<std::size_t, Used> PartsOf(const std::vector<std::string>& bodies) const {
        std::map<std::size_t, Used> parts;
        for (const auto& body : bodies) {
            if (const auto part = partOf_.find(body); part != partOf_.end() && bodies_.contains(body)) {
                auto& used = parts[part->second];
                used.body = body;
                ++used.count;
            }
        }
        return parts;
    }

    bool DrawParts() {
        std::vector<std::string> all;
        for (const auto& step : steps_) {
            all.insert(all.end(), step.bodies.begin(), step.bodies.end());
        }
        const auto parts = PartsOf(all);
        const double width = (layout_.width - 2.0 * kMargin) / kColumns;
        double top = 0.0;
        int column = kColumns;
        std::size_t done = 0;
        for (const auto& [part, used] : parts) {
            if (!GoesOn(0.1 * static_cast<double>(done++) / static_cast<double>(parts.size()))) {
                return false;
            }
            if (column == kColumns) {
                column = 0;
                top -= kPartCell;
                if (pages_.empty()) {
                    top = StartParts(AddPage());
                } else if (top - kPartCell < kMargin + kFooter) {
                    AddPage();
                    top = layout_.height - kMargin;
                }
            }
            const double left = kMargin + column * width;
            const Box box{{left, top - kPartCell}, {left + width, top}};
            AddFrame(pages_.back(), box);
            DrawPart(part, used.body, used.count, box, 2, pages_.back());
            ++column;
        }
        return true;
    }

    /// The title above the parts. Returns where they begin.
    [[nodiscard]] double StartParts(SheetGraphics& page) const {
        double v = layout_.height - kMargin;
        for (const auto& line : Lines(model_.title, 0.9 * (layout_.width - 2.0 * kMargin), 7.0, 2)) {
            v -= 7.0;
            AddText(page, line, {kMargin, v}, 7.0, Align::Left, true);
            v -= 5.0;
        }
        v -= kTitleHeight + 2.0;
        AddText(page, layout_.partsTitle, {kMargin, v}, kTitleHeight);
        return v - 4.0;
    }

    /// How far the new parts are pulled out: along the way of the exploded view, but not farther than needed.
    [[nodiscard]] std::map<std::string, Vec3> Pulled(const std::vector<std::string>& there, const std::vector<std::string>& added) const {
        const auto size = [this](const std::string& id) {
            const auto box = kernel::KernelAdapter::ComputeBoundingBox(bodies_.at(id)->shape);
            return box ? std::hypot(box.value.max.x - box.value.min.x, box.value.max.y - box.value.min.y, box.value.max.z - box.value.min.z) : 0.0;
        };
        // Without anything there, the part that goes the shortest way stays where it is, and the others come to it.
        Vec3 base{};
        if (there.empty() && !added.empty()) {
            const auto way = [this](const std::string& id) {
                const Vec3& by = bodies_.at(id)->apart;
                return std::hypot(by.x, by.y, by.z);
            };
            base = bodies_.at(*std::min_element(added.begin(), added.end(), [&](const auto& a, const auto& b) { return way(a) < way(b); }))->apart;
        }
        const auto wayOf = [&](const std::string& id) {
            const Vec3& by = bodies_.at(id)->apart;
            return Vec3{by.x - base.x, by.y - base.y, by.z - base.z};
        };
        double most = 0.0;
        double largest = 0.0;
        for (const auto& id : added) {
            const Vec3 by = wayOf(id);
            most = std::max(most, std::hypot(by.x, by.y, by.z));
            largest = std::max(largest, size(id));
        }
        double around = 0.0;
        for (const auto& id : there) {
            around = std::max(around, size(id));
        }
        const double limit = std::max(0.6 * around, 1.5 * largest);
        const double share = most > limit && limit > 0.0 ? limit / most : 1.0;
        std::map<std::string, Vec3> moved;
        for (const auto& id : added) {
            const Vec3 by = wayOf(id);
            if (by.x != 0.0 || by.y != 0.0 || by.z != 0.0) {
                moved[id] = {share * by.x, share * by.y, share * by.z};
            }
        }
        return moved;
    }

    /// An arrow beside a part whose way is hidden, on the side that has room for it.
    static bool DrawArrowBeside(const drawing::View& view, const kernel::BoundingBox& box, const Vec3& by, const Box& room, SheetGraphics& out) {
        const auto at = [&](const Vec3& p) { return drawing::ToSheet(view, drawing::Project(view.frame, p)); };
        const Vec3 middle{0.5 * (box.min.x + box.max.x) + by.x, 0.5 * (box.min.y + box.max.y) + by.y, 0.5 * (box.min.z + box.max.z) + by.z};
        const Vec2 from = at(middle);
        const Vec2 home = at({middle.x - by.x, middle.y - by.y, middle.z - by.z});
        const double way = Distance(from, home);
        if (way < 2.0) {
            return false; // It comes from the front.
        }
        const Vec2 along{(home.u - from.u) / way, (home.v - from.v) / way};
        double half = 0.0; // How far the part reaches to the side
        for (const double x : {box.min.x, box.max.x}) {
            for (const double y : {box.min.y, box.max.y}) {
                for (const double z : {box.min.z, box.max.z}) {
                    const Vec2 corner = at({x + by.x, y + by.y, z + by.z});
                    half = std::max(half, std::abs((corner.v - from.v) * along.u - (corner.u - from.u) * along.v));
                }
            }
        }
        const double length = std::clamp(way, 8.0, 20.0);
        const auto isInside = [&](const Vec2& p) { return p.u >= room.low.u && p.u <= room.high.u && p.v >= room.low.v && p.v <= room.high.v; };
        for (const double side : {1.0, -1.0}) {
            const double off = side * (half + kArrowGap);
            const Vec2 start{from.u - off * along.v, from.v + off * along.u};
            const Vec2 tip{start.u + length * along.u, start.v + length * along.v};
            if (isInside(start) && isInside(tip)) {
                out.strokes.push_back({0, Pen::Thin, drawing::Line(start, tip), false, kArrowLayer});
                AddHead(out, tip, start);
                return true;
            }
        }
        return false;
    }

    /// Puts the head of an arrow on the longest visible piece of the way of each part, where it is nearest to the place
    /// of the part. When no arrow shows a direction, one beside a part does.
    void DrawHeads(const drawing::View& view, const drawing::ViewGeometry& geometry, const std::map<std::string, Vec3>& moved, const Box& room,
                   SheetGraphics& out) const {
        std::vector<Vec3> shown;
        const auto isShown = [&](const Vec3& by) {
            return std::any_of(shown.begin(), shown.end(), [&](const Vec3& other) {
                const double dot = by.x * other.x + by.y * other.y + by.z * other.z;
                return dot > 0.99 * std::hypot(by.x, by.y, by.z) * std::hypot(other.x, other.y, other.z);
            });
        };
        std::vector<std::pair<kernel::BoundingBox, Vec3>> hidden;
        for (const auto& [id, by] : moved) {
            const auto box = kernel::KernelAdapter::ComputeBoundingBox(bodies_.at(id)->shape);
            if (!box) {
                continue;
            }
            const Vec3 middle{0.5 * (box.value.min.x + box.value.max.x), 0.5 * (box.value.min.y + box.value.max.y), 0.5 * (box.value.min.z + box.value.max.z)};
            const Vec2 home = drawing::Project(view.frame, middle);
            const Vec2 away = drawing::Project(view.frame, {middle.x + by.x, middle.y + by.y, middle.z + by.z});
            const double way = Distance(home, away);
            const auto isOnWay = [&](const Vec2& p) { return Distance(home, p) + Distance(p, away) < way + 1.0e-4 * std::max(way, 1.0); };
            std::optional<std::pair<Vec2, Vec2>> longest;
            for (const auto& drawn : geometry.curves) {
                if (drawn.line != drawing::LineClass::Trail || !isOnWay(drawn.curve.points.front()) || !isOnWay(drawn.curve.points.back())) {
                    continue;
                }
                auto piece = std::pair(drawn.curve.points.front(), drawn.curve.points.back());
                if (Distance(piece.first, home) > Distance(piece.second, home)) {
                    std::swap(piece.first, piece.second);
                }
                if (!longest || Distance(piece.first, piece.second) > Distance(longest->first, longest->second)) {
                    longest = piece;
                }
            }
            if (longest && view.scale * Distance(longest->first, longest->second) > kShortestArrow) {
                AddHead(out, drawing::ToSheet(view, longest->first), drawing::ToSheet(view, longest->second));
                shown.push_back(by);
            } else {
                hidden.emplace_back(box.value, by);
            }
        }
        for (const auto& [box, by] : hidden) {
            if (!isShown(by) && DrawArrowBeside(view, box, by, room, out)) {
                shown.push_back(by);
            }
        }
    }

    void DrawStep(std::size_t index, const Box& cell) {
        const auto& step = steps_[index];
        auto& page = pages_.back();
        AddFrame(page, cell);
        const std::string number = std::to_string(index + 1);
        const double top = cell.high.v - kPad;
        AddText(page, number, {cell.low.u + kPad, top - kNumberHeight}, kNumberHeight, Align::Left, true);
        const double left = cell.low.u + 2.0 * kPad + drawing::TextWidth(number, kNumberHeight, true);
        double v = top - kTitleHeight;
        for (const auto& line : Lines(step.title, cell.high.u - kPad - left, kTitleHeight, 2)) {
            AddText(page, line, {left, v}, kTitleHeight);
            v -= 1.3 * kTitleHeight;
        }
        const Box below{{cell.low.u + kPad, cell.low.v + kPad}, {cell.high.u - kPad, top - kNumberHeight - kPad}};
        const Box room = DrawNewParts(step, below, page);

        std::vector<std::string> added;
        for (const auto& id : step.bodies) {
            if (bodies_.contains(id)) {
                added.push_back(id);
            }
        }
        const auto moved = Pulled(there_, added);
        std::vector<drawing::ModelBody> shown;
        for (const auto& id : there_) {
            shown.push_back(BodyOf(id, kThere));
        }
        for (const auto& id : added) {
            shown.push_back(BodyOf(id, kNew));
        }
        there_.insert(there_.end(), added.begin(), added.end());
        if (const Picture picture(std::move(shown), moved, layout_.view); !picture.Empty()) {
            const double beside = moved.empty() ? 0.0 : 1.5 * kArrowGap; // Room for DrawArrowBeside
            const Box middle{{room.low.u + beside, room.low.v}, {room.high.u - beside, room.high.v}};
            const auto view = picture.Draw(middle, std::min(picture.ScaleFor(middle), kLargestScale), layout_.shaded, page);
            DrawHeads(view, picture.Geometry(), moved, room, page);
        }
    }

    /// The parts that the step needs, in a frame: at the left of a wide cell, or else along its top. Returns what is
    /// left for the picture.
    Box DrawNewParts(const ManualStep& step, const Box& room, SheetGraphics& out) {
        const auto parts = PartsOf(step.bodies);
        if (parts.empty()) {
            return room;
        }
        const bool isWide = room.Width() > 1.35 * room.Height();
        const auto count = static_cast<int>(parts.size());
        // As large as they can be in columns or rows. They never take more than two fifths of the step.
        int line = 1; // How many are in a column of a wide cell, or in a row
        double across = 0.0;
        double each = 0.0;
        double best = -1.0;
        for (int tried = 1; tried <= count; ++tried) {
            const int lines = (count + tried - 1) / tried;
            const double wide = std::min(isWide ? 34.0 : 30.0, 0.4 * (isWide ? room.Width() : room.Height()) / lines);
            const double high = std::min((isWide ? room.Height() : room.Width()) / tried, isWide ? 32.0 : 40.0);
            const double size = std::min(isWide ? wide : high, (isWide ? high : wide) - kCountHeight - kNameHeight);
            if (size > best) {
                best = size;
                line = tried;
                across = wide;
                each = high;
            }
        }
        const int lines = (count + line - 1) / line;
        const double cellHeight = isWide ? each : across;
        const std::size_t nameLines = cellHeight >= 25.0 ? 2 : cellHeight >= 18.0 ? 1 : 0;
        int i = 0;
        for (const auto& [part, used] : parts) {
            const double first = (i % line) * each;
            const double second = (i / line) * across;
            const Vec2 corner = isWide ? Vec2{room.low.u + second, room.high.v - first} : Vec2{room.low.u + first, room.high.v - second};
            const double width = isWide ? across : each;
            const double height = isWide ? each : across;
            DrawPart(part, used.body, used.count, {{corner.u, corner.v - height}, {corner.u + width, corner.v}}, nameLines, out);
            ++i;
        }
        const Vec2 size = isWide ? Vec2{lines * across, line * each} : Vec2{line * each, lines * across};
        AddFrame(out, {{room.low.u, room.high.v - size.v}, {room.low.u + size.u, room.high.v}});
        return isWide ? Box{{room.low.u + size.u + kPad, room.low.v}, room.high} : Box{room.low, {room.high.u, room.high.v - size.v - kPad}};
    }

    void DrawFinished(const Box& cell) {
        auto& page = pages_.back();
        AddFrame(page, cell);
        const double base = cell.high.v - kPad - kTitleHeight;
        AddText(page, layout_.finishedTitle, {cell.low.u + kPad, base}, kTitleHeight, Align::Left, true);
        std::vector<drawing::ModelBody> shown;
        for (const auto& id : there_) {
            shown.push_back(BodyOf(id, bodies_.at(id)->color));
        }
        const Box room{{cell.low.u + kPad, cell.low.v + kPad}, {cell.high.u - kPad, base - kPad}};
        if (const Picture picture(std::move(shown), {}, layout_.view); !picture.Empty()) {
            picture.Draw(room, std::min(picture.ScaleFor(room), kLargestScale), layout_.shaded, page);
        }
    }

    const ManualModel& model_;
    const std::vector<ManualStep>& steps_;
    const ManualLayout& layout_;
    const ManualProgress& goesOn_;
    std::map<std::string, std::size_t> partOf_;
    std::map<std::string, const ManualBody*> bodies_;
    std::map<std::size_t, std::unique_ptr<Picture>> partPictures_;
    std::vector<std::string> there_; // What the steps so far have put in place
    std::vector<SheetGraphics> pages_;
};

} // namespace

kernel::Result<std::vector<SheetGraphics>> DrawManual(const ManualModel& model, const std::vector<ManualStep>& steps, const ManualLayout& layout,
                                                      const ManualProgress& goesOn) {
    using Out = kernel::Result<std::vector<SheetGraphics>>;
    if (steps.empty()) {
        return Out::Failure("The manual has no steps");
    }
    if (layout.width < 100.0 || layout.height < 100.0) {
        return Out::Failure("The paper is too small for a manual");
    }
    Pages pages(model, steps, layout, goesOn);
    if (!pages.Draw()) {
        return Out::Failure("The manual was stopped");
    }
    return Out::Success(pages.Finish());
}

} // namespace spark3d::presentation
