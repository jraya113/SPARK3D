#include "painter.hpp"

#include "spark3d/drawing/template.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <sstream>
#include <string_view>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kStandardWidth = 180.0;
constexpr double kStandardHeight = 40.0;

/// The sign for the projection: a cone from the side and from its small end.
void DrawProjectionSign(Painter& paint, const Vec2& center, Projection projection) {
    constexpr double kLarge = 3.5;
    constexpr double kSmall = 1.75;
    constexpr double kHalfLength = 3.5;
    constexpr double kApart = 5.5;
    const double side = projection == Projection::ThirdAngle ? 1.0 : -1.0;
    const Vec2 circles{center.u - side * kApart, center.v};
    const Vec2 cone{center.u + side * kApart, center.v};
    paint.Draw(Pen::Outline, Arc(circles, kLarge, 0.0, 2.0 * kPi));
    paint.Draw(Pen::Outline, Arc(circles, kSmall, 0.0, 2.0 * kPi));
    const double left = cone.u - kHalfLength;
    const double right = cone.u + kHalfLength;
    paint.Line(Pen::Outline, {left, cone.v - kSmall}, {left, cone.v + kSmall});
    paint.Line(Pen::Outline, {right, cone.v - kLarge}, {right, cone.v + kLarge});
    paint.Line(Pen::Outline, {left, cone.v + kSmall}, {right, cone.v + kLarge});
    paint.Line(Pen::Outline, {left, cone.v - kSmall}, {right, cone.v - kLarge});
    paint.Line(Pen::Center, {center.u - 11.0, center.v}, {center.u + 11.0, center.v});
    paint.Line(Pen::Center, {circles.u, center.v - 5.0}, {circles.u, center.v + 5.0});
}

/// Shortens a text that does not fit, instead of letting it run over the next field.
std::string Fitted(const std::string& text, double height, double width, bool bold = false) {
    if (TextWidth(text, height, bold) <= width) {
        return text;
    }
    std::string out = text;
    while (!out.empty() && TextWidth(out + "...", height, bold) > width) {
        do { // Whole UTF-8 characters only
            const bool isTail = (static_cast<unsigned char>(out.back()) & 0xC0U) == 0x80U;
            out.pop_back();
            if (!isTail) {
                break;
            }
        } while (!out.empty());
    }
    return out + "...";
}

/// The height at which a text fits, down to a size that can still be read on paper. Beyond that, Fitted shortens it.
double HeightFor(const std::string& text, double height, double width, bool bold = false) {
    constexpr double kLeastShare = 0.5;
    constexpr double kLeastHeight = 2.0;
    const double wide = TextWidth(text, height, bold);
    return wide <= width ? height : std::max({height * width / wide * 0.999, kLeastShare * height, std::min(height, kLeastHeight)});
}

/// Gives the value of a name such as "TITLE", or nothing when there is no such name.
using ValueOfName = std::function<std::optional<std::string>(const std::string&)>;

constexpr const char* kProjectionSign = "PROJECTION";
/// All names with a meaning of their own.
constexpr std::array kNames{"TITLE", "NUMBER", "AUTHOR", "MATERIAL", "DATE", "SCALE", "REVISION", "SHEET", "SHEETS", "UNITS", "STANDARD", "TOLERANCES", kProjectionSign};

constexpr const char* kAsmeName = "ASME Y14.5-2018";

ValueOfName ValuesOf(const Drawing& drawing, std::size_t index, const DocumentInfo& info) {
    return [&drawing, &info, index](const std::string& name) -> std::optional<std::string> {
        const auto& block = drawing.titleBlock;
        const Sheet& sheet = drawing.sheets[index];
        const auto either = [](const std::string& typed, const std::string& usual) { return typed.empty() ? usual : typed; };
        const auto isCounted = [](const Sheet& each) { return each.isCounted; };
        const auto property = [&](const std::string& key) {
            const auto it = info.properties.find(key);
            return it == info.properties.end() ? std::string() : it->second;
        };
        if (name == "TITLE") {
            return either(block.title, either(property("TITLE"), info.title));
        }
        if (name == "NUMBER") {
            return either(block.number, either(property("PART NUMBER"), info.title));
        }
        if (name == "AUTHOR") {
            return either(block.author, property("DESIGNER"));
        }
        if (name == "MATERIAL") {
            return info.material;
        }
        if (name == "DATE") {
            return either(block.date, info.date);
        }
        if (name == "SCALE") {
            const bool isScaled = !sheet.views.empty() || std::any_of(sheet.tables.begin(), sheet.tables.end(), [](const Table& t) { return t.kind == TableKind::Harness; });
            return !isScaled ? std::string("-") : ScaleText(MainScale(sheet));
        }
        if (name == "REVISION") {
            return either(RevisionOf(drawing, sheet), property("REVISION"));
        }
        if (name == "SHEET") {
            const auto end = drawing.sheets.begin() + static_cast<std::ptrdiff_t>(index) + 1;
            return sheet.isCounted ? std::to_string(std::count_if(drawing.sheets.begin(), end, isCounted)) : std::string("-");
        }
        if (name == "SHEETS") {
            return std::to_string(std::count_if(drawing.sheets.begin(), drawing.sheets.end(), isCounted));
        }
        const auto it = block.more.find(name);
        if (it == block.more.end() || it->second.empty()) {
            if (name == "UNITS") {
                return info.unit > 1.0 ? "in" : "mm";
            }
            if (name == "STANDARD") {
                return drawing.standard == DimensionStandard::Asme ? kAsmeName : "ISO";
            }
            if (name == "TOLERANCES") {
                return either(block.tolerances, info.tolerances);
            }
            return property(name);
        }
        return it->second;
    };
}

/// Calls `found` for each name in angle brackets, with its place in the text.
void ForEachName(const std::string& text, const std::function<void(std::size_t from, std::size_t length, const std::string& name)>& found) {
    for (std::size_t from = text.find('<'); from != std::string::npos; from = text.find('<', from + 1)) {
        const std::size_t end = text.find('>', from);
        if (end == std::string::npos) {
            return;
        }
        const std::string name = text.substr(from + 1, end - from - 1);
        const bool isName = !name.empty() && name.front() != ' ' && name.back() != ' ' &&
                            std::all_of(name.begin(), name.end(), [](char c) {
                                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ';
                            });
        if (isName) {
            found(from, name.size() + 2, name);
        }
    }
}

std::string WithValues(const std::string& text, const ValueOfName& valueOf) {
    std::string out;
    std::size_t done = 0;
    ForEachName(text, [&](std::size_t from, std::size_t length, const std::string& name) {
        const auto value = valueOf(name);
        out += text.substr(done, from - done) + (value ? *value : text.substr(from, length));
        done = from + length;
    });
    return out + text.substr(done);
}

/// The standard title block with its lower left corner at `low`.
void DrawStandard(Painter& paint, const Vec2& low, const ValueOfName& valueOf, const std::optional<Projection>& projection) {
    const Vec2 high{low.u + kStandardWidth, low.v + kStandardHeight};
    paint.Box(Pen::Frame, low, high);
    const double x1 = low.u + 40.0;
    const double x2 = low.u + 80.0;
    const double x3 = low.u + 130.0;
    const double y1 = low.v + 12.0;
    const double y2 = low.v + 26.0;
    paint.Line(Pen::Thin, {low.u, y1}, {high.u, y1});
    paint.Line(Pen::Thin, {low.u, y2}, {high.u, y2});
    paint.Line(Pen::Thin, {x1, low.v}, {x1, y2});
    paint.Line(Pen::Thin, {x2, low.v}, {x2, y1});
    paint.Line(Pen::Thin, {x3, low.v}, {x3, high.v});
    const auto field = [&](const char* caption, const std::string& text, double x, double top, double right, double height, bool bold = false) {
        paint.Text(caption, {x + 1.5, top - 3.2}, 1.8);
        const std::string filled = WithValues(text, valueOf);
        const double room = right - x - 3.0;
        const double fits = HeightFor(filled, height, room, bold);
        paint.Text(Fitted(filled, fits, room, bold), {x + 1.5, top - 5.5 - height}, fits, Align::Left, 0.0, bold);
    };
    field("TITLE", "<TITLE>", low.u, high.v, x3, 5.0, true);
    field("DRAWING NO.", "<NUMBER>", x3, high.v, high.u, 3.5);
    field("DRAWN BY", "<AUTHOR>", low.u, y2, x1, 3.0);
    field("MATERIAL", "<MATERIAL>", x1, y2, x3, 3.0);
    field("DATE", "<DATE>", low.u, y1, x1, 3.0);
    field("SCALE", "<SCALE>", x1, y1, x2, 3.0);
    field("REVISION", "<REVISION>", x2, y1, x3, 3.0);
    field("SHEET", "<SHEET> / <SHEETS>", x3, y1, high.u, 3.0);
    const double middle = 0.5 * (y1 + y2);
    if (projection) {
        DrawProjectionSign(paint, {x3 + 14.0, middle}, *projection);
    } else {
        paint.Text(std::string("<") + kProjectionSign + ">", {x3 + 3.0, middle - 1.5}, 3.0);
    }
    paint.Text(WithValues("<UNITS>", valueOf), {high.u - 4.0, y2 - 4.2}, 2.5, Align::Right);
}

constexpr double kGeneralNotesWidth = 62.0;

bool IsNarrow(const Sheet& sheet) {
    return kStandardWidth + kGeneralNotesWidth > sheet.width - 2.0 * kFrameMargin;
}

/// What ASME drawings say about their dimensions as a whole, in a box beside the standard title block. On a
/// narrow sheet it is at the left of the other end of the sheet.
void DrawGeneralNotes(Painter& paint, const Sheet& sheet, const Vec2& block, bool isInch, const std::string& tolerances) {
    constexpr double kWidth = kGeneralNotesWidth;
    constexpr double kText = 2.2;
    constexpr double kStep = 3.6;
    constexpr std::size_t kMostTolerances = 5;
    std::vector<std::string> lines{"UNLESS OTHERWISE SPECIFIED:", isInch ? "DIMENSIONS ARE IN INCHES" : "DIMENSIONS ARE IN MILLIMETERS"};
    std::vector<std::string> values;
    std::istringstream parts(tolerances);
    for (std::string part; std::getline(parts, part, ';');) {
        part.erase(0, part.find_first_not_of(' '));
        if (!part.empty()) {
            values.push_back("  " + part);
        }
    }
    if (values.size() > kMostTolerances) { // The last line takes the rest.
        for (std::size_t i = kMostTolerances; i < values.size(); ++i) {
            values[kMostTolerances - 1] += ";" + values[i].substr(1);
        }
        values.resize(kMostTolerances);
    }
    if (!values.empty()) {
        lines.push_back("TOLERANCES:");
        lines.insert(lines.end(), values.begin(), values.end());
    }
    lines.push_back("DIMENSIONING AND TOLERANCING");
    lines.push_back(std::string("PER ") + kAsmeName);
    const bool isNarrow = IsNarrow(sheet);
    const double left = isNarrow ? kFrameMargin : IsRight(sheet.corner) ? block.u - kWidth
                                                                        : block.u + kStandardWidth;
    const double height = isNarrow ? kStep * static_cast<double>(lines.size()) + 2.0 : kStandardHeight;
    const double top = !isNarrow ? block.v + kStandardHeight : IsUpper(sheet.corner) ? kFrameMargin + height
                                                                                     : sheet.height - kFrameMargin;
    paint.Box(Pen::Frame, {left, top - height}, {left + kWidth, top});
    double v = top - 1.0 - kText;
    for (const auto& line : lines) {
        paint.Text(Fitted(line, kText, kWidth - 3.0), {left + 1.5, v - 0.4}, kText);
        v -= kStep;
    }
}

/// How far a level text can go before it meets an upright line of its title block.
double RoomFor(const OwnTitleBlock& block, const OwnTitleBlock::Text& text) {
    const double level = text.at.v + 0.5 * text.height;
    double right = block.width;
    double left = 0.0;
    for (const auto& stroke : block.strokes) {
        const auto& points = stroke.curve.points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec2& a = points[i];
            const Vec2& b = points[i + 1];
            if (std::abs(a.u - b.u) > 0.01 || std::min(a.v, b.v) > level || std::max(a.v, b.v) < level) {
                continue;
            }
            if (a.u > text.at.u) {
                right = std::min(right, a.u);
            } else {
                left = std::max(left, a.u);
            }
        }
    }
    constexpr double kGap = 1.0;
    const double before = text.at.u - left - kGap;
    const double after = right - text.at.u - kGap;
    return text.align == Align::Left ? after : text.align == Align::Right ? before
                                                                          : 2.0 * std::min(before, after);
}

void DrawOwn(Painter& paint, const OwnTitleBlock& block, const Vec2& low, const ValueOfName& valueOf, const std::optional<Projection>& projection) {
    for (const auto& stroke : block.strokes) {
        paint.Draw(stroke.thick ? Pen::Frame : Pen::Thin, Moved(stroke.curve, low));
    }
    const std::string sign = std::string("<") + kProjectionSign + ">";
    for (const auto& text : block.texts) {
        const Vec2 at = Add(low, text.at);
        if (projection && text.text == sign) {
            const double shift = text.align == Align::Left ? 11.0 : text.align == Align::Right ? -11.0
                                                                                               : 0.0;
            DrawProjectionSign(paint, {at.u + shift, at.v + 0.5 * text.height}, *projection);
            continue;
        }
        const std::string filled = WithValues(text.text, valueOf);
        const bool mayGrow = filled != text.text && std::abs(text.angle) < 1.0e-6;
        const double room = mayGrow ? std::max(RoomFor(block, text), 5.0) : 0.0;
        const double height = mayGrow ? HeightFor(filled, text.height, room) : text.height;
        paint.Text(mayGrow ? Fitted(filled, height, room) : filled, at, height, text.align, text.angle);
    }
}

} // namespace

bool Fits(const OwnTitleBlock& block, const Sheet& sheet) {
    constexpr double kMostOfHeight = 0.6;
    return block.width <= sheet.width - 2.0 * kFrameMargin + 0.01 && block.height <= kMostOfHeight * (sheet.height - 2.0 * kFrameMargin);
}

const OwnTitleBlock* BlockOf(const Sheet& sheet) {
    return sheet.block && Fits(*sheet.block, sheet) ? sheet.block.get() : nullptr;
}

std::array<Vec2, 2> TitleBlockArea(const Sheet& sheet) {
    const auto* own = BlockOf(sheet);
    const Vec2 size{own ? own->width : kStandardWidth, own ? own->height : kStandardHeight};
    const Vec2 low{IsRight(sheet.corner) ? sheet.width - kFrameMargin - size.u : kFrameMargin,
                   IsUpper(sheet.corner) ? sheet.height - kFrameMargin - size.v : kFrameMargin};
    return {low, Add(low, size)};
}

std::array<Vec2, 2> TitleBlockAndNotesArea(const Drawing& drawing, const Sheet& sheet) {
    auto area = TitleBlockArea(sheet);
    if (drawing.standard == DimensionStandard::Asme && !BlockOf(sheet) && !IsNarrow(sheet)) {
        area[0].u -= IsRight(sheet.corner) ? kGeneralNotesWidth : 0.0;
        area[1].u += IsRight(sheet.corner) ? 0.0 : kGeneralNotesWidth;
    }
    return area;
}

std::array<Vec2, 2> FreeArea(const Sheet& sheet) {
    const auto block = TitleBlockArea(sheet);
    const Vec2 high{sheet.width - kFrameMargin, sheet.height - kFrameMargin};
    if (IsUpper(sheet.corner)) {
        return {Vec2{kFrameMargin, kFrameMargin}, Vec2{high.u, block[0].v}};
    }
    return {Vec2{kFrameMargin, block[1].v}, high};
}

std::vector<std::string> ExtraFields(const OwnTitleBlock& block) {
    std::vector<std::string> out;
    for (const auto& text : block.texts) {
        ForEachName(text.text, [&](std::size_t, std::size_t, const std::string& name) {
            const bool isKnown = std::any_of(kNames.begin(), kNames.end(), [&](const char* known) { return name == known; });
            if (!isKnown && std::find(out.begin(), out.end(), name) == out.end()) {
                out.push_back(name);
            }
        });
    }
    return out;
}

namespace {

constexpr double kZoneMargin = 5.0; // From the edge of the paper to the outer line

/// How many zones one side of the paper has: always an even number, so that the middle is a line.
int ZonesAlong(double length, DimensionStandard standard) {
    if (standard == DimensionStandard::Iso) {
        return std::max(2, 2 * static_cast<int>(std::lround(length / 100.0))); // ISO 5457: 50 mm each
    }
    return length < 12.5 * 25.4 ? 2 : length < 23.0 * 25.4 ? 4 : 8; // As the sizes A to E of ASME Y14.1 have
}

/// ASME counts from the lower right corner, where the title block is, and ISO from the upper left one.
void DrawZones(Painter& paint, const Sheet& sheet, DimensionStandard standard) {
    static const std::string letters = "ABCDEFGHJKLMNPQRSTUVWXYZ"; // I and O look like numbers.
    const bool isIso = standard == DimensionStandard::Iso;
    const Vec2 high{sheet.width - kZoneMargin, sheet.height - kZoneMargin};
    paint.Box(Pen::Thin, {kZoneMargin, kZoneMargin}, high);
    constexpr double kText = 2.5;
    const double between = 0.5 * (kFrameMargin - kZoneMargin - kText);
    const int across = ZonesAlong(sheet.width, standard);
    for (int i = 0; i < across; ++i) {
        const double from = sheet.width * i / across;
        const double middle = sheet.width * (i + 0.5) / across;
        const std::string number = std::to_string(isIso ? i + 1 : across - i);
        for (const double low : {kZoneMargin, sheet.height - kFrameMargin}) {
            paint.Text(number, {middle, low + between}, kText, Align::Center);
            if (i > 0) {
                paint.Line(Pen::Thin, {from, low}, {from, low + kFrameMargin - kZoneMargin});
            }
        }
    }
    const int upward = std::min(ZonesAlong(sheet.height, standard), static_cast<int>(letters.size()));
    for (int i = 0; i < upward; ++i) {
        const double from = sheet.height * i / upward;
        const double middle = sheet.height * (i + 0.5) / upward;
        const std::string letter(1, letters[static_cast<std::size_t>(isIso ? upward - 1 - i : i)]);
        for (const double low : {kZoneMargin, sheet.width - kFrameMargin}) {
            paint.Text(letter, {low + 0.5 * (kFrameMargin - kZoneMargin), middle - 0.5 * kText}, kText, Align::Center);
            if (i > 0) {
                paint.Line(Pen::Thin, {low, from}, {low + kFrameMargin - kZoneMargin, from});
            }
        }
    }
}

} // namespace

void DrawTitleBlock(const Drawing& drawing, std::size_t index, const DocumentInfo& info, SheetGraphics& out) {
    const Sheet& sheet = drawing.sheets[index];
    Painter paint(out, 0);
    paint.Box(Pen::Frame, {kFrameMargin, kFrameMargin}, {sheet.width - kFrameMargin, sheet.height - kFrameMargin});
    if (drawing.zones) {
        DrawZones(paint, sheet, drawing.standard);
    }
    const Vec2 low = TitleBlockArea(sheet)[0];
    const auto valueOf = ValuesOf(drawing, index, info);
    if (const auto* own = BlockOf(sheet)) {
        DrawOwn(paint, *own, low, valueOf, drawing.projection);
    } else {
        DrawStandard(paint, low, valueOf, drawing.projection);
        if (drawing.standard == DimensionStandard::Asme) {
            DrawGeneralNotes(paint, sheet, low, info.unit > 1.0, valueOf("TOLERANCES").value_or(std::string()));
        }
    }
}

void DrawOwnSymbol(const Drawing& drawing, std::size_t index, const View* view, const Symbol& symbol, const DocumentInfo& info, SheetGraphics& out) {
    const auto& sign = std::get<OwnSign>(symbol.sign);
    Painter paint(out, symbol.id, DimensionStyleOf(out.styles, 0));
    const auto* own = FindOwnSymbol(drawing, sign.symbol);
    if (!own) {
        out.lost.push_back(symbol.id);
        paint.Text("?", {symbol.at.u, symbol.at.v - 0.5 * kTextHeight}, kTextHeight, Align::Center);
        return;
    }
    const auto& shape = *own->shape;
    const double angle = sign.angle * kPi / 180.0;
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const Vec2 middle{0.5 * shape.width, 0.5 * shape.height};
    const auto place = [&](const Vec2& p) {
        const Vec2 from = Mul(Sub(p, middle), sign.scale);
        return Add(symbol.at, Add(Mul(along, from.u), Mul(Left(along), from.v)));
    };
    for (const auto& stroke : shape.strokes) {
        Curve curve = stroke.curve;
        std::transform(curve.points.begin(), curve.points.end(), curve.points.begin(), place);
        curve.center = place(curve.center);
        curve.radius *= sign.scale;
        curve.start += angle;
        paint.Draw(stroke.thick ? Pen::Frame : Pen::Thin, std::move(curve));
    }
    const auto known = ValuesOf(drawing, index, info);
    const ValueOfName valueOf = [&](const std::string& name) {
        const auto it = sign.values.find(name);
        return it == sign.values.end() ? known(name) : std::optional(it->second);
    };
    for (const auto& text : shape.texts) {
        paint.Text(WithValues(text.text, valueOf), place(text.at), text.height * sign.scale, text.align, text.angle + angle);
    }
    const Vec2 half = Mul(middle, sign.scale);
    // The box around it, for the mouse
    const Vec2 reach{std::abs(along.u) * half.u + std::abs(along.v) * half.v, std::abs(along.v) * half.u + std::abs(along.u) * half.v};
    out.areas.push_back({symbol.id, Sub(symbol.at, reach), Add(symbol.at, reach)});
    if (!view || !sign.hasLeader) {
        return;
    }
    const Vec2 tip = ToSheet(*view, symbol.tip);
    const Vec2 to = Sub(tip, symbol.at);
    const Vec2 local{std::abs(Dot(to, along)), std::abs(Dot(to, Left(along)))};
    // Where the leader leaves the box, from 0 at the middle to 1 at the tip
    const double leave = std::min(local.u > 1.0e-9 ? half.u / local.u : 1.0e9, local.v > 1.0e-9 ? half.v / local.v : 1.0e9);
    if (leave < 1.0) {
        paint.Line(Pen::Thin, Add(symbol.at, Mul(to, leave)), tip);
        paint.Arrow(tip, Unit(to));
    }
}

SheetGraphics PlainTitleBlock(const OwnTitleBlock* block) {
    SheetGraphics out;
    out.width = block ? block->width : kStandardWidth;
    out.height = block ? block->height : kStandardHeight;
    Painter paint(out, 0);
    const ValueOfName keepNames = [](const std::string&) { return std::nullopt; };
    if (block) {
        DrawOwn(paint, *block, {0.0, 0.0}, keepNames, std::nullopt);
    } else {
        DrawStandard(paint, {0.0, 0.0}, keepNames, std::nullopt);
    }
    return out;
}

} // namespace spark3d::drawing
