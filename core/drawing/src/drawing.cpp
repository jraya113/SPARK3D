#include "spark3d/drawing/drawing.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <locale>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// The frame of a view that lies in `direction` from its parent. The line where the two views
/// would fold keeps its place in the model.
Frame Folded(const Frame& parent, const Vec2& direction, Projection projection, bool pictorial) {
    const double side = projection == Projection::ThirdAngle ? 1.0 : -1.0;
    const Vec3 viewer = TowardViewer(parent);
    const Vec3 outward = Add(Mul(parent.right, direction.u), Mul(parent.up, direction.v));
    if (pictorial) {
        // Corner view: both directions and the front are seen equally.
        const Vec3 corner = Add(Mul(parent.right, direction.u > 0.0 ? 1.0 : -1.0),
                                Mul(parent.up, direction.v > 0.0 ? 1.0 : -1.0));
        const Vec3 toward = Unit(Add(Mul(corner, side), viewer));
        const Vec3 right = Unit(Cross(parent.up, toward));
        return {right, Cross(toward, right)};
    }
    // `along` runs along the fold. Across it, the child shows the depth of the parent.
    const Vec2 along{-direction.v, direction.u};
    const Vec3 fold = Add(Mul(parent.right, along.u), Mul(parent.up, along.v));
    const Vec3 toward = Mul(outward, side);
    // fold and across are the axes of the child on paper: fold lies along `along`, across lies along `direction`.
    const Vec3 across = Cross(fold, toward);
    return {Add(Mul(across, direction.u), Mul(fold, along.u)), Add(Mul(across, direction.v), Mul(fold, along.v))};
}

/// Moves a place along one axis past the breaks, or back when `inverse`.
double Shifted(const View& view, bool upright, double value, bool inverse) {
    double shift = 0.0; // Of everything after the breaks so far
    for (const auto& part : BreaksOf(view, upright)) {
        const double length = part.to - part.from;
        const double gap = std::min(kBreakGap / view.scale, length);
        const double start = inverse ? part.from + shift : part.from;
        const double end = inverse ? start + gap : part.to;
        if (value <= start) {
            break;
        }
        if (value < end) {
            return inverse ? part.from + (value - start) * length / gap : part.from + shift + (value - start) * gap / length;
        }
        shift -= length - gap;
    }
    return inverse ? value - shift : value + shift;
}

template <typename Item>
auto FindById(Item& items, int id) {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

bool FollowsParent(const View& view) {
    return view.kind == ViewKind::Projected || view.kind == ViewKind::Auxiliary || view.kind == ViewKind::Section;
}

} // namespace

std::string LetterAt(int index, bool forDatum) {
    // S, X and Z look like other marks beside a section line.
    const std::string_view letters = forDatum ? "ABCDEFGHJKLMNPRSTUVWXYZ" : "ABCDEFGHJKLMNPRTUVWY";
    const int count = static_cast<int>(letters.size());
    std::string out;
    for (int rest = index; rest >= 0; rest = rest / count - 1) {
        out.insert(out.begin(), letters[static_cast<std::size_t>(rest % count)]);
    }
    return out;
}

std::string NextLetter(const Drawing& drawing, bool forDatum) {
    std::set<std::string> used;
    for (const auto& sheet : drawing.sheets) {
        for (const auto& view : sheet.views) {
            used.insert(view.name);
        }
        for (const auto& symbol : sheet.symbols) {
            if (const auto* datum = std::get_if<Datum>(&symbol.sign)) {
                used.insert(datum->letter);
            }
        }
    }
    for (int i = 0;; ++i) {
        const std::string name = LetterAt(i, forDatum);
        if (!used.contains(name)) {
            return name;
        }
    }
}

std::string ScaleText(double scale) {
    const auto number = [](double value) {
        std::ostringstream text;
        text << std::round(value * 1000.0) / 1000.0;
        return text.str();
    };
    return scale >= 1.0 ? number(scale) + ":1" : "1:" + number(1.0 / scale);
}

std::optional<double> ParseScale(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double paper = 0.0;
    double model = 1.0;
    char colon = ':';
    if (!(in >> paper)) {
        return std::nullopt;
    }
    if (in >> colon && (colon != ':' || !(in >> model))) {
        return std::nullopt;
    }
    std::string rest;
    if (in.clear(), in >> rest) {
        return std::nullopt;
    }
    const double scale = paper / model;
    return scale >= 1.0e-4 && scale <= 1.0e3 ? std::optional(scale) : std::nullopt;
}

Vec3 TowardViewer(const Frame& frame) {
    return Cross(frame.right, frame.up);
}

Vec2 Project(const Frame& frame, const Vec3& point) {
    return {Dot(point, frame.right), Dot(point, frame.up)};
}

Frame FrameOf(StandardView view) {
    switch (view) {
    case StandardView::Front:
        return {{1, 0, 0}, {0, 0, 1}};
    case StandardView::Back:
        return {{-1, 0, 0}, {0, 0, 1}};
    case StandardView::Right:
        return {{0, 1, 0}, {0, 0, 1}};
    case StandardView::Left:
        return {{0, -1, 0}, {0, 0, 1}};
    case StandardView::Top:
        return {{1, 0, 0}, {0, 1, 0}};
    case StandardView::Bottom:
        return {{1, 0, 0}, {0, -1, 0}};
    case StandardView::Isometric:
        break;
    }
    const Vec3 toward = Unit(Vec3{1, -1, 1});
    const Vec3 right = Unit(Cross(Vec3{0, 0, 1}, toward));
    return {right, Cross(toward, right)};
}

Vec2 ToSheet(const View& view, const Vec2& at) {
    const Vec2 shown = view.breaks.empty() ? at : Vec2{Shifted(view, true, at.u, false), Shifted(view, false, at.v, false)};
    return Add(view.at, Mul(shown, view.scale));
}

Vec2 FromSheet(const View& view, const Vec2& at) {
    const Vec2 shown = Mul(Sub(at, view.at), 1.0 / view.scale);
    return view.breaks.empty() ? shown : Vec2{Shifted(view, true, shown.u, true), Shifted(view, false, shown.v, true)};
}

namespace {

const View& BaseOf(const Sheet& sheet, const View& view) {
    const View* base = &view;
    // A damaged file can have views that are made from each other.
    for (std::size_t steps = 0; steps < sheet.views.size(); ++steps) {
        const View* parent = FindView(sheet, base->parent);
        if (!parent) {
            break;
        }
        base = parent;
    }
    return *base;
}

} // namespace

int ArrangementOf(const Sheet& sheet, const View& view) {
    return BaseOf(sheet, view).arrangement;
}

int SourceOf(const Sheet& sheet, const View& view) {
    return BaseOf(sheet, view).source;
}

const std::vector<std::string>& BodiesOf(const Sheet& sheet, const View& view) {
    return BaseOf(sheet, view).bodies;
}

std::string SourcePrefix(int source) {
    return source == 0 ? std::string() : "@" + std::to_string(source) + ":";
}

const Source* FindSource(const Drawing& drawing, int id) {
    const auto it = std::find_if(drawing.sources.begin(), drawing.sources.end(), [id](const Source& each) { return each.id == id; });
    return it == drawing.sources.end() ? nullptr : &*it;
}

int AddSource(Drawing& drawing, const std::string& file) {
    int next = 0;
    for (const auto& source : drawing.sources) {
        if (source.file == file) {
            return source.id;
        }
        next = std::max(next, source.id + 1);
    }
    // Something can still belong to a file that is no longer in the list.
    for (const auto& sheet : drawing.sheets) {
        for (const auto& view : sheet.views) {
            next = std::max(next, view.source + 1);
        }
    }
    drawing.sources.push_back({next, file});
    return next;
}

void DropUnusedSources(Drawing& drawing) {
    std::set<int> used;
    for (const auto& sheet : drawing.sheets) {
        for (const auto& view : sheet.views) {
            if (view.kind == ViewKind::Draft) {
                continue; // It shows no file.
            }
            used.insert(SourceOf(sheet, view));
        }
    }
    std::erase_if(drawing.sources, [&](const Source& source) { return !used.contains(source.id); });
}

std::vector<ViewBreak> BreaksOf(const View& view, bool upright) {
    std::vector<ViewBreak> out;
    for (const auto& part : view.breaks) {
        if (part.upright == upright && part.to > part.from) {
            out.push_back(part);
        }
    }
    std::sort(out.begin(), out.end(), [](const ViewBreak& a, const ViewBreak& b) { return a.from < b.from; });
    std::vector<ViewBreak> joined;
    for (const auto& part : out) {
        if (!joined.empty() && part.from <= joined.back().to) {
            joined.back().to = std::max(joined.back().to, part.to);
        } else {
            joined.push_back(part);
        }
    }
    return joined;
}

bool AddBreak(View& view, const Vec2& from, const Vec2& to) {
    const Vec2 way = Sub(to, from);
    ViewBreak part;
    part.upright = std::abs(way.u) >= std::abs(way.v);
    part.from = part.upright ? std::min(from.u, to.u) : std::min(from.v, to.v);
    part.to = part.upright ? std::max(from.u, to.u) : std::max(from.v, to.v);
    if ((part.to - part.from) * view.scale < 1.5 * kBreakGap) {
        return false;
    }
    view.breaks.push_back(part);
    return true;
}

bool Region::Contains(const Vec2& at, double slack) const {
    if (round) {
        return Distance(at, from) <= Distance(to, from) + slack;
    }
    const Vec2 low = Low();
    const Vec2 high = High();
    return at.u >= low.u - slack && at.v >= low.v - slack && at.u <= high.u + slack && at.v <= high.v + slack;
}

Vec2 Region::Low() const {
    const double radius = Distance(to, from);
    return round ? Sub(from, {radius, radius}) : Vec2{std::min(from.u, to.u), std::min(from.v, to.v)};
}

Vec2 Region::High() const {
    const double radius = Distance(to, from);
    return round ? Add(from, {radius, radius}) : Vec2{std::max(from.u, to.u), std::max(from.v, to.v)};
}

std::pair<double, double> Region::Inside(const Vec2& start, const Vec2& end) const {
    constexpr std::pair kNothing{1.0, 0.0};
    const Vec2 way = Sub(end, start);
    if (round) {
        const Vec2 out = Sub(start, from);
        const double radius = Distance(to, from);
        const double a = Dot(way, way);
        const double b = Dot(out, way);
        const double root = b * b - a * (Dot(out, out) - radius * radius);
        if (a <= 0.0 || root <= 0.0) {
            return kNothing;
        }
        return {std::max(0.0, (-b - std::sqrt(root)) / a), std::min(1.0, (-b + std::sqrt(root)) / a)};
    }
    const Vec2 low = Low();
    const Vec2 high = High();
    std::pair out{0.0, 1.0};
    for (const auto& [at, by, least, most] : {std::tuple{start.u, way.u, low.u, high.u}, std::tuple{start.v, way.v, low.v, high.v}}) {
        if (std::abs(by) < 1.0e-12) {
            if (at < least || at > most) {
                return kNothing;
            }
            continue;
        }
        const double one = (least - at) / by;
        const double other = (most - at) / by;
        out = {std::max(out.first, std::min(one, other)), std::min(out.second, std::max(one, other))};
    }
    return out;
}

std::vector<Vec2> OutlineOf(const BreakOut& breakOut) {
    const auto& points = breakOut.outline;
    const std::size_t count = points.size();
    if (!breakOut.smooth || count < 3) {
        return points;
    }
    constexpr int kSteps = 6;
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec2& before = points[(i + count - 1) % count];
        const Vec2& start = points[i];
        const Vec2& end = points[(i + 1) % count];
        const Vec2& after = points[(i + 2) % count];
        // The curve leaves each point in the direction from the one before it to the one after it.
        const Vec2 leave = Mul(Sub(end, before), 0.5);
        const Vec2 arrive = Mul(Sub(after, start), 0.5);
        for (int step = 0; step < kSteps; ++step) {
            const double t = static_cast<double>(step) / kSteps;
            const double t2 = t * t;
            const double t3 = t2 * t;
            out.push_back(Add(Add(Mul(start, 2.0 * t3 - 3.0 * t2 + 1.0), Mul(leave, t3 - 2.0 * t2 + t)),
                              Add(Mul(end, 3.0 * t2 - 2.0 * t3), Mul(arrive, t3 - t2))));
        }
    }
    return out;
}

bool IsInside(const std::vector<Vec2>& outline, const Vec2& at) {
    bool inside = false;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        if ((a.v > at.v) != (b.v > at.v) && at.u < a.u + (at.v - a.v) * (b.u - a.u) / (b.v - a.v)) {
            inside = !inside;
        }
    }
    return inside;
}

bool IsUsable(const BreakOut& breakOut) {
    const auto outline = OutlineOf(breakOut);
    const std::size_t count = outline.size();
    if (count < 3) {
        return false;
    }
    double area = 0.0;
    const auto side = [](const Vec2& a, const Vec2& b, const Vec2& c) { return Cross(Sub(b, a), Sub(c, a)); };
    for (std::size_t i = 0; i < count; ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % count];
        if (Distance(a, b) < 1.0e-6) {
            return false;
        }
        area += 0.5 * Cross(a, b);
        for (std::size_t j = i + 2; j < count; ++j) {
            if (i == 0 && j + 1 == count) {
                continue; // Neighbors
            }
            const Vec2& c = outline[j];
            const Vec2& d = outline[(j + 1) % count];
            if (side(a, b, c) * side(a, b, d) <= 0.0 && side(c, d, a) * side(c, d, b) <= 0.0) {
                return false;
            }
        }
    }
    return std::abs(area) > 1.0e-3;
}

std::vector<Vec2> CutLineOf(const View& view) {
    std::vector<Vec2> line{view.cutFrom};
    line.insert(line.end(), view.cutBends.begin(), view.cutBends.end());
    line.push_back(view.cutTo);
    return line;
}

bool IsUnfolded(const View& view) {
    if (view.kind != ViewKind::Section || !view.cutUnfolds || view.cutBends.empty()) {
        return false;
    }
    const auto line = CutLineOf(view);
    const Vec2 first = Unit(Sub(line[1], line[0]));
    for (std::size_t i = 1; i + 1 < line.size(); ++i) {
        const Vec2 way = Unit(Sub(line[i + 1], line[i]));
        if (std::abs(Cross(first, way)) > 1.0e-6 && std::abs(Dot(first, way)) > 1.0e-6) {
            return true;
        }
    }
    return false;
}

Region DetailRegion(const View& view) {
    if (view.detailHalf) {
        return {false, Sub(view.detailCenter, *view.detailHalf), Add(view.detailCenter, *view.detailHalf)};
    }
    return {true, view.detailCenter, Add(view.detailCenter, {view.detailRadius, 0.0})};
}

Vec2 AcrossCut(const std::vector<Vec2>& line, const Vec2& to) {
    const Vec2 across = Left(Unit(Sub(line[1], line[0])));
    return Dot(across, Sub(to, line[0])) < 0.0 ? Mul(across, -1.0) : across;
}

void OpenTowards(std::vector<Vec2>& line, const Vec2& viewer) {
    if (line.size() < 3) {
        return;
    }
    const Vec2 last = Sub(line.back(), line[line.size() - 2]);
    if (Dot(Unit(last), viewer) < -1.0 + 1.0e-9) {
        line.back() = Sub(line[line.size() - 2], last);
    }
}

bool MayCutTo(const std::vector<Vec2>& line, const Vec2& next) {
    if (Distance(line.back(), next) < 1.0e-6) {
        return false;
    }
    if (line.size() < 2) {
        return true;
    }
    const Vec2 along = Unit(Sub(line[1], line[0]));
    const Vec2 way = Unit(Sub(next, line.back()));
    const Vec2 before = Unit(Sub(line.back(), line[line.size() - 2]));
    return Dot(along, way) > -1.0e-9 && Dot(before, way) > -1.0 + 1.0e-9;
}

const View* FindView(const Sheet& sheet, int id) { return FindById(sheet.views, id); }
View* FindView(Sheet& sheet, int id) { return FindById(sheet.views, id); }
const Dimension* FindDimension(const Sheet& sheet, int id) { return FindById(sheet.dimensions, id); }
Dimension* FindDimension(Sheet& sheet, int id) { return FindById(sheet.dimensions, id); }
const Note* FindNote(const Sheet& sheet, int id) { return FindById(sheet.notes, id); }
Note* FindNote(Sheet& sheet, int id) { return FindById(sheet.notes, id); }
const Symbol* FindSymbol(const Sheet& sheet, int id) { return FindById(sheet.symbols, id); }
Symbol* FindSymbol(Sheet& sheet, int id) { return FindById(sheet.symbols, id); }
const Table* FindTable(const Sheet& sheet, int id) { return FindById(sheet.tables, id); }
Table* FindTable(Sheet& sheet, int id) { return FindById(sheet.tables, id); }
const CenterItem* FindCenter(const Sheet& sheet, int id) { return FindById(sheet.centers, id); }
CenterItem* FindCenter(Sheet& sheet, int id) { return FindById(sheet.centers, id); }
const SheetSketch* FindSketch(const Sheet& sheet, int id) { return FindById(sheet.sketches, id); }
SheetSketch* FindSketch(Sheet& sheet, int id) { return FindById(sheet.sketches, id); }
const SheetPicture* FindPicture(const Sheet& sheet, int id) { return FindById(sheet.pictures, id); }
SheetPicture* FindPicture(Sheet& sheet, int id) { return FindById(sheet.pictures, id); }

bool HasItem(const Sheet& sheet, int id) {
    return FindView(sheet, id) || FindDimension(sheet, id) || FindNote(sheet, id) || FindSymbol(sheet, id) || FindTable(sheet, id) ||
           FindCenter(sheet, id) || FindSketch(sheet, id) || FindPicture(sheet, id) || FindMagnet(sheet, id);
}

std::string LastRevision(const Drawing& drawing) {
    std::string last;
    for (const auto& sheet : drawing.sheets) {
        for (const auto& table : sheet.tables) {
            if (!table.revisions.empty()) {
                last = table.revisions.back().name;
            }
        }
    }
    return last;
}

std::string RevisionOf(const Drawing& drawing, const Sheet& sheet) {
    return !sheet.revision.empty()                ? sheet.revision
           : !drawing.titleBlock.revision.empty() ? drawing.titleBlock.revision
                                                  : LastRevision(drawing);
}

Drawing NewDrawing() {
    Drawing drawing;
    drawing.zones = true;
    AddSheet(drawing);
    return drawing;
}

Sheet& AddSheet(Drawing& drawing) {
    Sheet sheet;
    if (!drawing.sheets.empty()) {
        sheet.width = drawing.sheets.back().width;
        sheet.height = drawing.sheets.back().height;
        sheet.block = drawing.sheets.back().block;
        sheet.corner = drawing.sheets.back().corner;
    }
    int number = static_cast<int>(drawing.sheets.size()) + 1;
    const auto taken = [&](const std::string& name) {
        return std::any_of(drawing.sheets.begin(), drawing.sheets.end(),
                           [&](const Sheet& other) { return other.name == name; });
    };
    while (taken("Sheet " + std::to_string(number))) {
        ++number;
    }
    sheet.id = drawing.nextId++;
    sheet.name = "Sheet " + std::to_string(number);
    drawing.sheets.push_back(std::move(sheet));
    return drawing.sheets.back();
}

int AddView(Drawing& drawing, Sheet& sheet, View view) {
    view.id = drawing.nextId++;
    if (view.kind == ViewKind::Section || view.kind == ViewKind::Detail) {
        if (view.name.empty()) {
            view.name = NextLetter(drawing);
        }
        view.showLabel = true;
    }
    sheet.views.push_back(std::move(view));
    UpdateDependents(drawing, sheet);
    return sheet.views.back().id;
}

int AddDimension(Drawing& drawing, Sheet& sheet, Dimension dimension) {
    dimension.id = drawing.nextId++;
    sheet.dimensions.push_back(std::move(dimension));
    return sheet.dimensions.back().id;
}

int AddNote(Drawing& drawing, Sheet& sheet, Note note) {
    note.id = drawing.nextId++;
    sheet.notes.push_back(std::move(note));
    return sheet.notes.back().id;
}

int AddSymbol(Drawing& drawing, Sheet& sheet, Symbol symbol) {
    if (auto* datum = std::get_if<Datum>(&symbol.sign); datum && datum->letter.empty()) {
        datum->letter = NextLetter(drawing, true);
    }
    symbol.id = drawing.nextId++;
    sheet.symbols.push_back(std::move(symbol));
    return sheet.symbols.back().id;
}

int AddTable(Drawing& drawing, Sheet& sheet, Table table) {
    table.id = drawing.nextId++;
    sheet.tables.push_back(std::move(table));
    return sheet.tables.back().id;
}

int AddCenter(Drawing& drawing, Sheet& sheet, CenterItem center) {
    center.id = drawing.nextId++;
    sheet.centers.push_back(std::move(center));
    return sheet.centers.back().id;
}

int AddSketch(Drawing& drawing, Sheet& sheet, SheetSketch sketch) {
    sketch.id = drawing.nextId++;
    sheet.sketches.push_back(std::move(sketch));
    return sheet.sketches.back().id;
}

int AddPicture(Drawing& drawing, Sheet& sheet, SheetPicture picture) {
    picture.id = drawing.nextId++;
    sheet.pictures.push_back(std::move(picture));
    return sheet.pictures.back().id;
}

void ResizeSheet(Sheet& sheet, double width, double height) {
    const Vec2 grown{width - sheet.width, height - sheet.height};
    const Vec2 middle = Mul(grown, 0.5);
    const bool isRight = sheet.corner == BlockCorner::LowerRight || sheet.corner == BlockCorner::UpperRight;
    const bool isUpper = sheet.corner == BlockCorner::UpperRight || sheet.corner == BlockCorner::UpperLeft;
    const Vec2 withBlock{isRight ? grown.u : 0.0, isUpper ? grown.v : 0.0};
    for (auto& view : sheet.views) {
        view.at = Add(view.at, middle);
    }
    for (auto& note : sheet.notes) {
        note.at = Add(note.at, middle);
    }
    for (auto& symbol : sheet.symbols) {
        symbol.at = Add(symbol.at, middle);
    }
    for (auto& table : sheet.tables) {
        table.at = Add(table.at, table.kind == TableKind::Parts       ? withBlock
                                 : table.kind == TableKind::Revisions ? Vec2{grown.u, isUpper ? 0.0 : grown.v}
                                 : table.kind == TableKind::Holes     ? middle
                                                                      : Vec2{0.0, grown.v});
    }
    for (auto& sketch : sheet.sketches) {
        for (auto& p : sketch.points) {
            p = sketch.view == 0 ? Add(p, middle) : p; // The others go with their view.
        }
    }
    for (auto& picture : sheet.pictures) {
        picture.at = Add(picture.at, middle);
    }
    for (auto& line : sheet.magnets) {
        line.from = Add(line.from, middle);
        line.to = Add(line.to, middle);
    }
    sheet.width = width;
    sheet.height = height;
}

void Remove(Sheet& sheet, int id) {
    std::set<int> gone{id};
    // A view comes after the one it depends on, so one pass finds them all.
    for (const auto& view : sheet.views) {
        if (view.parent != 0 && gone.contains(view.parent)) {
            gone.insert(view.id);
        }
    }
    // A list of the model's parts stays while another view shows the same parts of the same file.
    for (auto& table : sheet.tables) {
        const View* of = FindView(std::as_const(sheet), table.view);
        if (!of || !gone.contains(of->id) || (table.kind != TableKind::Parts && table.kind != TableKind::Welds && table.kind != TableKind::Versions && table.kind != TableKind::Cuts)) {
            continue;
        }
        const int source = SourceOf(sheet, *of);
        const auto other = std::find_if(sheet.views.begin(), sheet.views.end(), [&](const View& view) { return !gone.contains(view.id) && SourceOf(sheet, view) == source && BodiesOf(sheet, view) == BodiesOf(sheet, *of); });
        table.view = other == sheet.views.end() ? table.view : other->id;
    }
    std::erase_if(sheet.views, [&](const View& view) { return gone.contains(view.id); });
    for (auto& view : sheet.views) {
        std::erase_if(view.slices, [&](const Slice& slice) { return gone.contains(slice.source); });
    }
    std::erase_if(sheet.dimensions, [&](const Dimension& d) { return gone.contains(d.id) || gone.contains(d.view); });
    std::erase_if(sheet.notes, [&](const Note& n) {
        return gone.contains(n.id) || (n.view != 0 && gone.contains(n.view));
    });
    std::erase_if(sheet.symbols, [&](const Symbol& s) { return gone.contains(s.id) || gone.contains(s.view); });
    std::erase_if(sheet.tables, [&](const Table& t) { return gone.contains(t.id) || (t.view != 0 && gone.contains(t.view)); });
    std::erase_if(sheet.centers, [&](const CenterItem& c) { return gone.contains(c.id) || gone.contains(c.view); });
    std::erase_if(sheet.sketches, [&](const SheetSketch& s) { return gone.contains(s.id) || (s.view != 0 && gone.contains(s.view)); });
    std::erase_if(sheet.pictures, [&](const SheetPicture& p) { return gone.contains(p.id); });
    std::erase_if(sheet.magnets, [&](const MagneticLine& m) { return gone.contains(m.id); });
    for (auto& line : sheet.magnets) {
        std::erase_if(line.items, [&](int item) { return !HasItem(sheet, item); });
    }
    PutOnMagnets(sheet);
    std::erase_if(sheet.layers, [&](const auto& pair) { return !HasItem(sheet, pair.first); });
}

void UpdateDependents(const Drawing& drawing, Sheet& sheet) {
    for (auto& view : sheet.views) {
        const View* parent = FindView(std::as_const(sheet), view.parent);
        if (!parent) {
            continue;
        }
        if (view.scaleOfParent) {
            view.scale = parent->scale;
        }
        if (view.kind == ViewKind::Detail) {
            view.frame = parent->frame;
            view.pictorial = parent->pictorial;
        } else {
            view.frame = Folded(parent->frame, view.direction, drawing.projection, view.pictorial);
            if (!view.pictorial) {
                if (!view.isFree) {
                    const Vec2 offset = Sub(view.at, parent->at);
                    view.at = Add(parent->at, Mul(view.direction, Dot(offset, view.direction)));
                }
                // A view above or below has the same width, so it leaves out the same stretches.
                std::erase_if(view.breaks, [](const ViewBreak& part) { return part.ofParent; });
                for (auto part : parent->breaks) {
                    if (std::abs(part.upright ? view.direction.v : view.direction.u) > 1.0 - 1.0e-9) {
                        part.ofParent = true;
                        view.breaks.push_back(part);
                    }
                }
            }
        }
    }
}

void MoveView(Sheet& sheet, int id, const Vec2& by) {
    View* moved = FindView(sheet, id);
    if (!moved) {
        return;
    }
    Vec2 step = by;
    if (FollowsParent(*moved) && !moved->pictorial && !moved->isFree) {
        step = Mul(moved->direction, Dot(by, moved->direction));
    }
    std::set<int> along{id};
    moved->at = Add(moved->at, step);
    for (auto& view : sheet.views) {
        // A detail view stands for itself. The others keep their place next to the parent.
        if (FollowsParent(view) && along.contains(view.parent)) {
            along.insert(view.id);
            view.at = Add(view.at, step);
        }
    }
    for (auto& note : sheet.notes) {
        if (note.view != 0 && along.contains(note.view)) {
            note.at = Add(note.at, step);
        }
    }
    for (auto& symbol : sheet.symbols) {
        if (along.contains(symbol.view)) {
            symbol.at = Add(symbol.at, step);
        }
    }
    // A magnetic line goes along when all that sticks to it does.
    const auto goesAlong = [&](int item) {
        const auto* note = FindNote(std::as_const(sheet), item);
        const auto* symbol = FindSymbol(std::as_const(sheet), item);
        return along.contains(note ? note->view : symbol ? symbol->view : 0);
    };
    for (auto& line : sheet.magnets) {
        if (!line.items.empty() && std::all_of(line.items.begin(), line.items.end(), goesAlong)) {
            line.from = Add(line.from, step);
            line.to = Add(line.to, step);
        }
    }
    PutOnMagnets(sheet);
}

void ChangeInPlace(const Drawing& drawing, Sheet& sheet, const CenterOf& centerOf, const std::function<void()>& change) {
    std::vector<Vec2> places;
    for (const auto& view : sheet.views) {
        places.push_back(ToSheet(view, centerOf(sheet, view)));
    }
    change();
    UpdateDependents(drawing, sheet);
    for (std::size_t i = 0; i < sheet.views.size() && i < places.size(); ++i) {
        auto& view = sheet.views[i];
        view.at = Add(view.at, Sub(places[i], ToSheet(view, centerOf(sheet, view))));
    }
    UpdateDependents(drawing, sheet); // Puts the views back in line with their parents.
}

Placement PlacementTowards(const Vec2& parentCenter, const Vec2& to) {
    const Vec2 way = Sub(to, parentCenter);
    const double angle = std::atan2(way.v, way.u);
    const int eighth = static_cast<int>(std::lround(angle / (kPi / 4.0)) + 8) % 8;
    static constexpr double kHalf = 0.70710678118654752440;
    static constexpr std::array<Vec2, 8> kDirections{
        Vec2{1, 0}, {kHalf, kHalf}, {0, 1}, {-kHalf, kHalf}, {-1, 0}, {-kHalf, -kHalf}, {0, -1}, {kHalf, -kHalf}};
    return {kDirections[static_cast<std::size_t>(eighth)], eighth % 2 == 1};
}

View ProjectedFrom(const View& parent, const Placement& placement) {
    View view;
    view.kind = ViewKind::Projected;
    view.parent = parent.id;
    view.scaleOfParent = true;
    view.scale = parent.scale;
    view.tangentEdges = parent.tangentEdges;
    view.threads = parent.threads;
    view.shaded = parent.shaded;
    view.direction = placement.direction;
    view.pictorial = placement.pictorial;
    view.hiddenLines = parent.hiddenLines && !placement.pictorial;
    view.annotations = parent.annotations; // Each one shows only in the view that it faces.
    return view;
}

} // namespace spark3d::drawing
