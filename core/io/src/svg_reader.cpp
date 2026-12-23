#include "spark3d/io/io_pipeline.hpp"

#include "flat_curves.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

using detail::FlatMove;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

using SvgAttributes = std::map<std::string_view, std::string_view>;

/// Parses the attributes of a tag, starting just after the tag name and leaving `pos` after
/// the closing '>'. Returns nothing when the tag is malformed.
std::optional<SvgAttributes> ParseSvgAttributes(std::string_view xml, std::size_t& pos) {
    SvgAttributes attributes;
    while (true) {
        pos = xml.find_first_not_of(detail::kWhitespace, pos);
        if (pos == std::string_view::npos) {
            return std::nullopt;
        }
        if (xml[pos] == '>') {
            ++pos;
            return attributes;
        }
        if (xml[pos] == '/') {
            ++pos;
            continue;
        }
        const auto equals = xml.find_first_of("=>", pos);
        if (equals == std::string_view::npos || xml[equals] != '=') {
            return std::nullopt;
        }
        const auto name = detail::Trim(xml.substr(pos, equals - pos));
        const auto open = xml.find_first_not_of(detail::kWhitespace, equals + 1);
        if (open == std::string_view::npos || (xml[open] != '"' && xml[open] != '\'')) {
            return std::nullopt;
        }
        const auto close = xml.find(xml[open], open + 1);
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        attributes[name] = xml.substr(open + 1, close - open - 1);
        pos = close + 1;
    }
}

/// Parses an SVG coordinate in user units or pixels. A missing attribute is 0, as in the SVG standard.
/// "mm" is read as one user unit, because SPARK3D drawings use millimetres.
std::optional<double> ParseSvgCoordinate(const SvgAttributes& attributes, std::string_view name) {
    const auto it = attributes.find(name);
    if (it == attributes.end()) {
        return 0.0;
    }
    std::string_view text = detail::Trim(it->second);
    if (text.ends_with("px") || text.ends_with("mm")) {
        text.remove_suffix(2);
    }
    return detail::ParseDouble(text);
}

/// Reads numbers that need nothing between them, such as "1.5.5-3".
class NumberReader {
public:
    explicit NumberReader(std::string_view text) : text_(text) {}

    void SkipBlanks() {
        while (pos_ < text_.size() && (std::isspace(static_cast<unsigned char>(text_[pos_])) != 0 || text_[pos_] == ',')) {
            ++pos_;
        }
    }
    [[nodiscard]] bool AtEnd() {
        SkipBlanks();
        return pos_ >= text_.size();
    }
    /// The letter that is next, or nothing when a number is.
    char Letter() {
        SkipBlanks();
        return pos_ < text_.size() && std::isalpha(static_cast<unsigned char>(text_[pos_])) != 0 ? text_[pos_++] : char{0};
    }
    std::optional<double> Number() {
        SkipBlanks();
        const std::size_t start = pos_;
        const auto digits = [&]() {
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_])) != 0) {
                ++pos_;
            }
        };
        const auto sign = [&]() { pos_ += pos_ < text_.size() && (text_[pos_] == '-' || text_[pos_] == '+') ? 1U : 0U; };
        sign();
        digits();
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            digits();
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            sign();
            digits();
        }
        return detail::ParseDouble(text_.substr(start, pos_ - start));
    }
    /// A 0 or 1, which may touch the number behind it.
    std::optional<bool> Flag() {
        SkipBlanks();
        if (pos_ >= text_.size() || (text_[pos_] != '0' && text_[pos_] != '1')) {
            return std::nullopt;
        }
        return text_[pos_++] == '1';
    }

private:
    std::string_view text_;
    std::size_t pos_ = 0;
};

std::optional<FlatMove> TransformOf(std::string_view text) {
    FlatMove all;
    while (!(text = detail::Trim(text)).empty()) {
        const auto open = text.find('(');
        const auto close = text.find(')');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
            return std::nullopt;
        }
        const auto name = detail::Trim(text.substr(0, open));
        NumberReader reader(text.substr(open + 1, close - open - 1));
        std::vector<double> n;
        while (!reader.AtEnd()) {
            const auto number = reader.Number();
            if (!number) {
                return std::nullopt;
            }
            n.push_back(*number);
        }
        text.remove_prefix(close + 1);
        text.remove_prefix(std::min(text.find_first_not_of(", \t\r\n"), text.size()));
        constexpr double kDegree = std::numbers::pi / 180.0;
        FlatMove next;
        if (name == "matrix" && n.size() == 6) {
            next = {n[0], n[1], n[2], n[3], n[4], n[5]};
        } else if (name == "translate" && !n.empty()) {
            next = {1.0, 0.0, 0.0, 1.0, n[0], n.size() > 1 ? n[1] : 0.0};
        } else if (name == "scale" && !n.empty()) {
            next = {n[0], 0.0, 0.0, n.size() > 1 ? n[1] : n[0], 0.0, 0.0};
        } else if (name == "rotate" && !n.empty()) {
            const double c = std::cos(n[0] * kDegree);
            const double s = std::sin(n[0] * kDegree);
            const Vec2 at = n.size() > 2 ? Vec2{n[1], n[2]} : Vec2{};
            next = {c, s, -s, c, at.u - c * at.u + s * at.v, at.v - s * at.u - c * at.v};
        } else if (name == "skewX" && !n.empty()) {
            next.c = std::tan(n[0] * kDegree);
        } else if (name == "skewY" && !n.empty()) {
            next.b = std::tan(n[0] * kDegree);
        } else {
            return std::nullopt;
        }
        all = all.After(next);
    }
    return all;
}

/// An arc of a path, from its ends and radii as the SVG standard describes.
ProfileCurve PathArc(const Vec2& from, const Vec2& to, double rx, double ry, double tilt, bool isLong, bool sweeps) {
    const double c = std::cos(tilt);
    const double s = std::sin(tilt);
    const Vec2 half{0.5 * (from.u - to.u), 0.5 * (from.v - to.v)};
    const double x = c * half.u + s * half.v;
    const double y = -s * half.u + c * half.v;
    const double large = x * x / (rx * rx) + y * y / (ry * ry);
    if (large > 1.0) { // Radii that are too small to reach grow until they do.
        rx *= std::sqrt(large);
        ry *= std::sqrt(large);
    }
    const double below = rx * rx * y * y + ry * ry * x * x;
    const double root = std::sqrt(std::max(rx * rx * ry * ry - below, 0.0) / below) * (isLong == sweeps ? -1.0 : 1.0);
    const double cx = root * rx * y / ry;
    const double cy = -root * ry * x / rx;
    const Vec2 center{c * cx - s * cy + 0.5 * (from.u + to.u), s * cx + c * cy + 0.5 * (from.v + to.v)};
    if (std::abs(rx - ry) < 1.0e-9 * rx) {
        return {SketchCurveKind::Arc, sweeps ? std::vector<Vec2>{center, from, to} : std::vector<Vec2>{center, to, from}, 0.0};
    }
    const double start = std::atan2((y - cy) / ry, (x - cx) / rx);
    double sweep = std::atan2((-y - cy) / ry, (-x - cx) / rx) - start;
    if (sweeps && sweep < 0.0) {
        sweep += 2.0 * std::numbers::pi;
    } else if (!sweeps && sweep > 0.0) {
        sweep -= 2.0 * std::numbers::pi;
    }
    return detail::EllipseArc(center, {rx * c, rx * s}, {-ry * s, ry * c}, start, sweep);
}

/// The pieces of the `d` attribute of a path. Nothing when it is damaged.
std::optional<std::vector<ProfileCurve>> PathOf(std::string_view text) {
    std::vector<ProfileCurve> out;
    NumberReader reader(text);
    Vec2 now{};
    Vec2 start{};
    Vec2 pull{}; // The last control point, which S and T mirror
    char command = 0;
    char before = 0;
    const auto line = [&](const Vec2& to) {
        if (std::hypot(to.u - now.u, to.v - now.v) > 1.0e-9) {
            out.push_back({SketchCurveKind::Line, {now, to}, 0.0});
        }
        now = to;
    };
    while (!reader.AtEnd()) {
        if (const char letter = reader.Letter()) {
            command = letter;
        } else if (command == 0 || command == 'Z' || command == 'z') {
            return std::nullopt;
        }
        const bool isRelative = std::islower(static_cast<unsigned char>(command)) != 0;
        const char kind = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
        const Vec2 origin = isRelative ? now : Vec2{};
        bool failed = false;
        const auto number = [&]() {
            const auto value = reader.Number();
            failed = failed || !value;
            return value.value_or(0.0);
        };
        const auto point = [&]() {
            const double u = number();
            const double v = number();
            return Vec2{origin.u + u, origin.v + v};
        };
        const auto mirrored = [&](bool joins) { return joins ? Vec2{2.0 * now.u - pull.u, 2.0 * now.v - pull.v} : now; };
        switch (kind) {
        case 'M':
            now = start = point();
            command = isRelative ? 'l' : 'L'; // More places after the first one draw lines.
            break;
        case 'L': line(point()); break;
        case 'H': line({origin.u + number(), now.v}); break;
        case 'V': line({now.u, origin.v + number()}); break;
        case 'Z': line(start); break;
        case 'C':
        case 'S': {
            const Vec2 first = kind == 'C' ? point() : mirrored(before == 'C' || before == 'S');
            pull = point();
            const Vec2 to = point();
            out.push_back({SketchCurveKind::ControlSpline, {now, first, pull, to}, 0.0});
            now = to;
            break;
        }
        case 'Q':
        case 'T': {
            pull = kind == 'Q' ? point() : mirrored(before == 'Q' || before == 'T');
            const Vec2 to = point();
            // As a cubic curve, because equal points next to each other would change a shorter one.
            const auto between = [&](const Vec2& end) { return Vec2{end.u + 2.0 / 3.0 * (pull.u - end.u), end.v + 2.0 / 3.0 * (pull.v - end.v)}; };
            out.push_back({SketchCurveKind::ControlSpline, {now, between(now), between(to), to}, 0.0});
            now = to;
            break;
        }
        case 'A': {
            const double rx = std::abs(number());
            const double ry = std::abs(number());
            const double tilt = number() * std::numbers::pi / 180.0;
            const auto isLong = reader.Flag();
            const auto sweeps = reader.Flag();
            const Vec2 to = point();
            failed = failed || !isLong || !sweeps;
            if (failed || rx < 1.0e-9 || ry < 1.0e-9) {
                line(to);
            } else if (std::hypot(to.u - now.u, to.v - now.v) > 1.0e-9) {
                out.push_back(PathArc(now, to, rx, ry, tilt, *isLong, *sweeps));
                now = to;
            }
            break;
        }
        default: return std::nullopt;
        }
        if (failed) {
            return std::nullopt;
        }
        before = kind;
    }
    return out;
}

/// A sketch leaves out a control point that lies on the one before, which changes the curve. Then a
/// spline through points of the curve takes its place.
ProfileCurve Sound(const ProfileCurve& curve) {
    if (curve.kind != SketchCurveKind::ControlSpline || curve.points.size() != 4) {
        return curve;
    }
    const auto& p = curve.points;
    bool isSound = true;
    for (std::size_t i = 1; i < 4; ++i) {
        isSound = isSound && std::hypot(p[i].u - p[i - 1].u, p[i].v - p[i - 1].v) > 1.0e-6;
    }
    if (isSound) {
        return curve;
    }
    ProfileCurve out{SketchCurveKind::Spline, {}, 0.0};
    constexpr int kPieces = 8;
    for (int i = 0; i <= kPieces; ++i) {
        const double t = static_cast<double>(i) / kPieces;
        const double s = 1.0 - t;
        const auto mix = [&](double a, double b, double c, double d) {
            return s * s * s * a + 3.0 * s * s * t * b + 3.0 * s * t * t * c + t * t * t * d;
        };
        out.points.push_back({mix(p[0].u, p[1].u, p[2].u, p[3].u), mix(p[0].v, p[1].v, p[2].v, p[3].v)});
    }
    return out;
}

/// A length with its unit in millimetres, or 0 when it has none that is absolute.
double MillimetersOf(std::string_view text) {
    text = detail::Trim(text);
    static const std::map<std::string_view, double> kUnits{
        {"mm", 1.0}, {"cm", 10.0}, {"in", 25.4}, {"pt", 25.4 / 72.0}, {"pc", 25.4 / 6.0}, {"px", 25.4 / 96.0}};
    double unit = 25.4 / 96.0;
    if (text.size() > 2) {
        if (const auto found = kUnits.find(text.substr(text.size() - 2)); found != kUnits.end()) {
            unit = found->second;
            text.remove_suffix(2);
        }
    }
    return detail::ParseDouble(text).value_or(0.0) * unit;
}

struct Group {
    std::string_view name;
    FlatMove move;
    bool hidden = false;
};

} // namespace

kernel::Result<Sketch2DData> IoPipeline::ImportSvg(const std::filesystem::path& path) {
    using Out = kernel::Result<Sketch2DData>;
    std::ifstream in(path, std::ios::binary);
    if (!in || !std::filesystem::is_regular_file(path)) {
        return Out::Failure("ImportSvg: unable to open file");
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const std::string_view xml(text);
    const auto fail = [](const std::string& what) { return Out::Failure("ImportSvg: " + what); };

    // A plain scan over the tags. (std::regex can overflow the stack on long input.)
    Sketch2DData out;
    std::vector<Group> groups;
    std::size_t pos = 0;
    while ((pos = xml.find('<', pos)) != std::string_view::npos) {
        const auto rest = xml.substr(pos);
        const auto skipTo = [&](std::string_view end) {
            const auto found = xml.find(end, pos);
            pos = found == std::string_view::npos ? xml.size() : found + end.size();
            return found != std::string_view::npos;
        };
        if (rest.starts_with("<!--")) {
            pos += 4;
            if (!skipTo("-->")) {
                return fail("unterminated comment");
            }
            continue;
        }
        if (rest.starts_with("<![CDATA[")) {
            (void)skipTo("]]>");
            continue;
        }
        if (rest.starts_with("<?") || rest.starts_with("<!")) {
            (void)skipTo(">");
            continue;
        }
        const bool closes = rest.starts_with("</");
        pos += closes ? 2 : 1;
        const auto nameEnd = xml.find_first_of(" \t\r\n\f\v/>", pos);
        const std::string_view name = xml.substr(pos, nameEnd == std::string_view::npos ? nameEnd : nameEnd - pos);
        if (closes) {
            const auto open = std::find_if(groups.rbegin(), groups.rend(), [&](const auto& g) { return g.name == name; });
            if (open != groups.rend()) {
                groups.erase(std::prev(open.base()), groups.end());
            }
            continue;
        }
        if (nameEnd == std::string_view::npos) {
            return fail("unterminated element");
        }
        pos = nameEnd;
        const auto attributes = ParseSvgAttributes(xml, pos);
        if (!attributes) {
            return fail("malformed element");
        }
        const auto attribute = [&](std::string_view wanted) {
            const auto found = attributes->find(wanted);
            return found == attributes->end() ? std::string_view() : found->second;
        };
        const auto move = TransformOf(attribute("transform"));
        if (!move) {
            return fail("invalid transform");
        }
        std::string style(attribute("style"));
        std::erase_if(style, [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
        const bool isHidden = (!groups.empty() && groups.back().hidden) || attribute("display") == "none" ||
                              style.find("display:none") != std::string::npos;
        const FlatMove here = groups.empty() ? *move : groups.back().move.After(*move);
        const bool isEmpty = xml[pos - 2] == '/';
        const bool isStore = name == "defs" || name == "symbol" || name == "clipPath" || name == "mask" || name == "marker" ||
                             name == "pattern";
        if (!isEmpty) {
            groups.push_back({name, here, isHidden || isStore});
        }
        if (name == "svg" && out.millimetersPerUnit == 0.0 && !attribute("width").empty()) {
            const auto box = detail::SplitFields(attribute("viewBox"), ", \t\r\n");
            const double wide = box.size() == 4 ? detail::ParseDouble(box[2]).value_or(0.0) : 0.0;
            const double width = MillimetersOf(attribute("width"));
            out.millimetersPerUnit = wide > 0.0 ? width / wide : 25.4 / 96.0;
        }
        if (isHidden) {
            continue;
        }

        bool isSound = true;
        const auto get = [&](std::string_view wanted) {
            const auto value = ParseSvgCoordinate(*attributes, wanted);
            isSound = isSound && value.has_value();
            return value.value_or(0.0);
        };
        const auto put = [&](const ProfileCurve& curve) {
            ProfileCurve moved = detail::Moved(Sound(curve), here);
            if (moved.kind == SketchCurveKind::Line) {
                out.segments.push_back({moved.points[0], moved.points[1], "svg"});
            } else {
                out.curves.push_back({std::move(moved), "svg"});
            }
        };
        if (name == "line") {
            const ProfileCurve line{SketchCurveKind::Line, {{get("x1"), get("y1")}, {get("x2"), get("y2")}}, 0.0};
            if (!isSound) {
                return fail("line has an invalid coordinate");
            }
            put(line);
        } else if (name == "polyline" || name == "polygon") {
            const auto fields = detail::SplitFields(attribute("points"), ", \t\r\n\f\v");
            if (fields.size() % 2 != 0) {
                return fail("polyline has an odd number of coordinates");
            }
            Polyline2D poly;
            poly.closed = name == "polygon";
            poly.points.reserve(fields.size() / 2);
            for (std::size_t i = 0; i < fields.size(); i += 2) {
                const auto x = detail::ParseDouble(fields[i]);
                const auto y = detail::ParseDouble(fields[i + 1]);
                if (!x || !y) {
                    return fail("polyline has an invalid coordinate");
                }
                poly.points.push_back(here({*x, *y}));
            }
            if (poly.points.size() >= 2) {
                out.polylines.push_back(std::move(poly));
            }
        } else if (name == "circle" || name == "ellipse") {
            const Vec2 center{get("cx"), get("cy")};
            const double rx = get(name == "circle" ? "r" : "rx");
            const double ry = get(name == "circle" ? "r" : "ry");
            if (!isSound) {
                return fail("circle has an invalid size");
            }
            if (rx > 0.0 && ry > 0.0) {
                put(rx == ry ? ProfileCurve{SketchCurveKind::Circle, {center}, rx}
                             : ProfileCurve{SketchCurveKind::Ellipse, {center, {center.u + rx, center.v}}, ry});
            }
        } else if (name == "rect") {
            const double x = get("x");
            const double y = get("y");
            const double w = get("width");
            const double h = get("height");
            const bool hasBoth = attributes->contains("rx") && attributes->contains("ry");
            double rx = get(attributes->contains("rx") ? "rx" : "ry");
            double ry = hasBoth ? get("ry") : rx;
            if (!isSound) {
                return fail("rect has an invalid size");
            }
            rx = std::clamp(rx, 0.0, std::max(0.5 * w, 0.0));
            ry = std::clamp(ry, 0.0, std::max(0.5 * h, 0.0));
            if (w > 0.0 && h > 0.0) {
                const std::vector<Vec2> ends{{x + rx, y}, {x + w - rx, y}, {x + w, y + ry}, {x + w, y + h - ry},
                                             {x + w - rx, y + h}, {x + rx, y + h}, {x, y + h - ry}, {x, y + ry}};
                for (std::size_t i = 0; i < ends.size(); ++i) {
                    const Vec2& a = ends[i];
                    const Vec2& b = ends[(i + 1) % ends.size()];
                    if (std::hypot(b.u - a.u, b.v - a.v) < 1.0e-9) {
                        continue;
                    }
                    put(i % 2 == 0 ? ProfileCurve{SketchCurveKind::Line, {a, b}, 0.0} : PathArc(a, b, rx, ry, 0.0, false, true));
                }
            }
        } else if (name == "path") {
            const auto pieces = PathOf(attribute("d"));
            if (!pieces) {
                return fail("path is damaged");
            }
            for (const auto& piece : *pieces) {
                put(piece);
            }
        } else if (name == "text" || name == "image" || name == "use") {
            ++out.skipped[std::string(name)];
        }
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::io
