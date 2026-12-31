#include "spark3d/io/io_pipeline.hpp"

#include "dxf_words.hpp"
#include "flat_curves.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

using detail::FlatMove;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr int kDeepest = 12;               // Blocks inside blocks
constexpr std::size_t kMostSteps = 10000000; // Blocks can also hold only what is left out.
constexpr std::size_t kMostCurves = 200000; // A small file with nested blocks could ask for billions.
constexpr std::size_t kMostLetters = 20000000; // The same for texts in blocks

struct Entity {
    std::string type;
    std::string layer;
    std::string block; // Of an INSERT or a DIMENSION
    std::string words; // Of a text, as they are in the file
    std::vector<std::pair<int, double>> numbers;
    std::vector<Entity> vertices; // Of a POLYLINE

    [[nodiscard]] double Get(int code, double otherwise = 0.0) const {
        const auto found = std::find_if(numbers.begin(), numbers.end(), [&](const auto& n) { return n.first == code; });
        return found == numbers.end() ? otherwise : found->second;
    }
    [[nodiscard]] int Flags() const { return static_cast<int>(std::clamp(Get(70), 0.0, 1.0e6)); }
    [[nodiscard]] Vec2 At(int code) const { return {Get(code), Get(code + 10)}; }
    /// Every place whose first coordinate has this code.
    [[nodiscard]] std::vector<Vec2> Places(int code) const {
        std::vector<Vec2> out;
        for (const auto& [key, value] : numbers) {
            if (key == code) {
                out.push_back({value, 0.0});
            } else if (key == code + 10 && !out.empty()) {
                out.back().v = value;
            }
        }
        return out;
    }
    [[nodiscard]] std::vector<double> All(int code) const {
        std::vector<double> out;
        for (const auto& [key, value] : numbers) {
            if (key == code) {
                out.push_back(value);
            }
        }
        return out;
    }
};

struct Block {
    Vec2 base{};
    std::vector<Entity> entities;
};

struct DxfFile {
    std::map<std::string, Block> blocks;
    std::vector<Entity> entities;
    int unit = 0;
};

/// The codes of numbers that say where and how large something is.
bool IsMeasure(int code) {
    return (code >= 10 && code <= 59) || (code >= 210 && code <= 239);
}

bool IsText(const std::string& type) {
    return type == "TEXT" || type == "MTEXT" || type == "ATTRIB";
}

double MillimetersOf(int unit) {
    static const std::map<int, double> kUnits{{1, 25.4},   {2, 304.8},   {3, 1609344.0}, {4, 1.0},    {5, 10.0},
                                              {6, 1000.0}, {7, 1.0e6},   {8, 2.54e-5},   {9, 0.0254}, {10, 914.4},
                                              {11, 1.0e-7}, {12, 1.0e-6}, {13, 1.0e-3},   {14, 100.0}};
    const auto found = kUnits.find(unit);
    return found == kUnits.end() ? 0.0 : found->second;
}

/// Reads pairs of lines, a code and a value. Returns what is wrong, or nothing.
std::string Read(std::istream& in, DxfFile& file) {
    std::string codeLine;
    std::string valueLine;
    std::size_t lineNo = 0;
    std::string section = "ENTITIES"; // Also of a file without sections
    bool namesSection = false;
    std::string variable;
    Block* block = nullptr;
    std::string blockName;
    Entity current;
    bool inPolyline = false;
    bool inEmbedded = false;
    const auto flush = [&]() {
        if (current.type.empty()) {
            return;
        }
        auto* list = section == "ENTITIES" ? &file.entities : block ? &block->entities : nullptr;
        if (current.type == "BLOCK") {
            block = &file.blocks[blockName];
            block->base = current.At(10);
        } else if (current.type == "ENDBLK") {
            block = nullptr;
        } else if (list && current.type == "SEQEND") {
            inPolyline = false;
        } else if (list && current.type == "VERTEX" && inPolyline && !list->empty()) {
            list->back().vertices.push_back(std::move(current));
        } else if (list && current.Get(67) == 0.0) { // 67 marks what is on a sheet instead of in the model.
            inPolyline = current.type == "POLYLINE";
            list->push_back(std::move(current));
        }
        current = {};
    };
    while (std::getline(in, codeLine) && std::getline(in, valueLine)) {
        lineNo += 2;
        const auto code = detail::ParseInt<int>(detail::Trim(codeLine));
        const std::string value(detail::Trim(valueLine));
        if (!code) {
            return "no group code at line " + std::to_string(lineNo - 1);
        }
        if (*code == 0) {
            flush();
            inEmbedded = false;
            namesSection = value == "SECTION";
            if (value == "ENDSEC") {
                section.clear();
                block = nullptr;
            } else if (value != "SECTION" && value != "EOF" && (section == "ENTITIES" || section == "BLOCKS")) {
                current.type = value;
            }
            continue;
        }
        if (namesSection && *code == 2) {
            section = value;
            namesSection = false;
            continue;
        }
        if (section == "HEADER") {
            if (*code == 9) {
                variable = value;
            } else if (variable == "$INSUNITS" && *code == 70) {
                file.unit = detail::ParseInt<int>(value).value_or(0);
            }
            continue;
        }
        inEmbedded = inEmbedded || *code == 101; // The columns of a text, which use the same codes for other values
        if (current.type.empty() || inEmbedded) {
            continue;
        }
        if (*code == 8) {
            current.layer = value;
        } else if (*code == 2 && current.type == "BLOCK") {
            blockName = value;
        } else if (*code == 2 && (current.type == "INSERT" || current.type == "DIMENSION")) {
            current.block = value;
        } else if ((*code == 1 || *code == 3) && IsText(current.type)) {
            current.words += valueLine; // In pieces when it is long. A space at the end counts.
            if (current.words.ends_with('\r')) {
                current.words.pop_back();
            }
        } else if (IsMeasure(*code) || (*code >= 60 && *code <= 79)) {
            const auto number = detail::ParseDouble(value);
            if (number) {
                current.numbers.emplace_back(*code, *number);
            } else if (IsMeasure(*code)) {
                return "invalid coordinate at line " + std::to_string(lineNo);
            }
        }
    }
    flush();
    return {};
}

/// The arc between two corners of a polyline. `bulge` is the tangent of a quarter of its angle.
ProfileCurve Bulged(const Vec2& a, const Vec2& b, double bulge) {
    if (std::abs(bulge) < 1.0e-9) {
        return {SketchCurveKind::Line, {a, b}, 0.0};
    }
    const double offset = (1.0 - bulge * bulge) / (4.0 * bulge);
    const Vec2 center{0.5 * (a.u + b.u) - offset * (b.v - a.v), 0.5 * (a.v + b.v) + offset * (b.u - a.u)};
    return {SketchCurveKind::Arc, bulge > 0.0 ? std::vector<Vec2>{center, a, b} : std::vector<Vec2>{center, b, a}, 0.0};
}

/// A point of a B-spline, by de Boor's scheme.
Vec2 OnSpline(int degree, const std::vector<double>& knots, const std::vector<Vec2>& poles, const std::vector<double>& weights,
              std::size_t span, double t) {
    const auto p = static_cast<std::size_t>(degree);
    std::vector<std::array<double, 3>> d;
    for (std::size_t i = 0; i <= p; ++i) {
        const std::size_t k = span - p + i;
        const double w = weights.empty() ? 1.0 : weights[k];
        d.push_back({poles[k].u * w, poles[k].v * w, w});
    }
    for (std::size_t r = 1; r <= p; ++r) {
        for (std::size_t i = p; i >= r; --i) {
            const double low = knots[span - p + i];
            const double high = knots[span + 1 + i - r];
            const double s = high > low ? (t - low) / (high - low) : 0.0;
            for (std::size_t c = 0; c < 3; ++c) {
                d[i][c] = (1.0 - s) * d[i - 1][c] + s * d[i][c];
            }
        }
    }
    return {d[p][0] / d[p][2], d[p][1] / d[p][2]};
}

std::optional<ProfileCurve> SplineOf(const Entity& e) {
    const auto poles = e.Places(10);
    const auto fit = e.Places(11);
    if (poles.empty()) {
        return fit.size() >= 2 ? std::optional(ProfileCurve{SketchCurveKind::Spline, fit, 0.0}) : std::nullopt;
    }
    const auto knots = e.All(40);
    const auto weights = e.All(41);
    const int degree = static_cast<int>(std::clamp(e.Get(71, 3.0), 0.0, 100.0));
    const auto p = static_cast<std::size_t>(degree);
    if (degree < 1 || degree > 25 || poles.size() <= p || knots.size() != poles.size() + p + 1 ||
        !std::is_sorted(knots.begin(), knots.end()) || (!weights.empty() && weights.size() != poles.size()) ||
        std::any_of(weights.begin(), weights.end(), [](double w) { return w <= 0.0; })) {
        return std::nullopt;
    }
    // The form that a sketch can keep: three times smooth, even steps, starting and ending on its points.
    const std::size_t steps = poles.size() - p;
    const double step = (knots[poles.size()] - knots[p]) / static_cast<double>(steps);
    bool isPlain = degree == 3 && step > 0.0 && std::all_of(weights.begin(), weights.end(), [&](double w) { return w == weights[0]; });
    for (std::size_t i = 0; i < knots.size() && isPlain; ++i) {
        const double inner = std::clamp(static_cast<double>(i) - 3.0, 0.0, static_cast<double>(steps));
        isPlain = std::abs(knots[i] - knots[p] - inner * step) < 1.0e-6 * step;
    }
    for (std::size_t i = 1; i < poles.size() && isPlain; ++i) { // A sketch leaves out points that repeat.
        isPlain = std::hypot(poles[i].u - poles[i - 1].u, poles[i].v - poles[i - 1].v) > 1.0e-6;
    }
    if (isPlain) {
        return ProfileCurve{SketchCurveKind::ControlSpline, poles, 0.0};
    }
    ProfileCurve out{SketchCurveKind::Spline, {}, 0.0};
    constexpr int kPieces = 6; // Of each piece between two knots
    for (std::size_t span = p; span < poles.size(); ++span) {
        if (!(knots[span + 1] > knots[span])) {
            continue;
        }
        for (int i = out.points.empty() ? 0 : 1; i <= kPieces; ++i) {
            const double t = knots[span] + (knots[span + 1] - knots[span]) * i / kPieces;
            out.points.push_back(OnSpline(degree, knots, poles, weights, span, t));
        }
    }
    return out.points.size() >= 2 ? std::optional(out) : std::nullopt;
}

class Collector {
public:
    Collector(const DxfFile& file, DrawingNotes notes) : file_(file), withNotes_(notes == DrawingNotes::Read) {}

    void Add(const std::vector<Entity>& entities, const FlatMove& move, const std::string& layer, int depth) {
        for (const auto& e : entities) {
            if (++steps_ > kMostSteps || out.curves.size() + out.segments.size() + out.points.size() + out.texts.size() > kMostCurves) {
                out.skipped["Too many curves"] = 1;
                return;
            }
            // What lies on layer 0 of a block belongs to the layer where the block is placed.
            Add(e, move, (e.layer.empty() || e.layer == "0") && depth > 0 ? layer : e.layer, depth);
        }
    }

    Sketch2DData out;

private:
    void Put(const ProfileCurve& curve, const FlatMove& move, const std::string& layer) {
        ProfileCurve moved = detail::Moved(curve, move);
        if (moved.kind == SketchCurveKind::Line) {
            out.segments.push_back({moved.points[0], moved.points[1], layer});
        } else {
            out.curves.push_back({std::move(moved), layer});
        }
    }

    void Add(const Entity& e, const FlatMove& world, const std::string& layer, int depth) {
        // Flat things are drawn in a plane of their own, which is seen from behind when it points down.
        const double up = e.Get(230, 1.0);
        const bool isFlat = std::abs(e.Get(210)) < 1.0e-6 && std::abs(e.Get(220)) < 1.0e-6 && up != 0.0;
        if (!isFlat) {
            ++out.skipped[e.type];
            return;
        }
        const FlatMove move = up < 0.0 ? world.After({-1.0, 0.0, 0.0, 1.0, 0.0, 0.0}) : world;
        constexpr double kDegree = std::numbers::pi / 180.0;
        if (e.type == "LINE") {
            Put({SketchCurveKind::Line, {e.At(10), e.At(11)}, 0.0}, world, layer);
        } else if (e.type == "POINT") {
            out.points.push_back({world(e.At(10)), layer});
        } else if (e.type == "CIRCLE" && e.Get(40) > 0.0) {
            Put({SketchCurveKind::Circle, {e.At(10)}, e.Get(40)}, move, layer);
        } else if (e.type == "ARC" && e.Get(40) > 0.0) {
            const Vec2 center = e.At(10);
            const auto at = [&](int code) {
                const double angle = e.Get(code) * kDegree;
                return Vec2{center.u + e.Get(40) * std::cos(angle), center.v + e.Get(40) * std::sin(angle)};
            };
            Put({SketchCurveKind::Arc, {center, at(50), at(51)}, 0.0}, move, layer);
        } else if (e.type == "ELLIPSE" && e.Get(40) > 0.0) {
            const Vec2 center = e.At(10);
            const Vec2 along = e.At(11);
            const double side = up < 0.0 ? -e.Get(40) : e.Get(40);
            const double from = e.Get(41);
            double sweep = e.Get(42, 2.0 * std::numbers::pi) - from;
            sweep = sweep <= 0.0 ? sweep + 2.0 * std::numbers::pi : sweep;
            if (sweep > 2.0 * std::numbers::pi - 1.0e-6) {
                Put({SketchCurveKind::Ellipse, {center, {center.u + along.u, center.v + along.v}}, e.Get(40) * std::hypot(along.u, along.v)},
                    world, layer);
            } else {
                Put(detail::EllipseArc(center, along, {-along.v * side, along.u * side}, from, sweep), world, layer);
            }
        } else if (e.type == "LWPOLYLINE" || (e.type == "POLYLINE" && (e.Flags() & (16 | 64)) == 0)) {
            AddPolyline(e, (e.Flags() & 8) != 0 && e.type == "POLYLINE" ? world : move, layer);
        } else if (e.type == "SPLINE") {
            if (const auto spline = SplineOf(e)) {
                Put(*spline, world, layer);
            } else {
                ++out.skipped[e.type];
            }
        } else if (e.type == "INSERT") {
            AddBlock(e, move, layer, depth);
        } else if (withNotes_ && IsText(e.type)) {
            AddText(e, move, layer);
        } else if (withNotes_ && e.type == "DIMENSION") {
            AddDimension(e, world, layer, depth);
        } else if (withNotes_ && e.type == "SOLID") { // The head of an arrow. Its corners go from side to side.
            const Vec2 last{e.Get(13, e.Get(12)), e.Get(23, e.Get(22))}; // Missing in a triangle
            AddOutline({e.At(10), e.At(11), last, e.At(12)}, move, layer);
        } else if (e.type != "VIEWPORT" && e.type != "ATTRIB" && e.type != "ATTDEF") {
            ++out.skipped[e.type];
        }
    }

    void AddOutline(const std::array<Vec2, 4>& corners, const FlatMove& move, const std::string& layer) {
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const Vec2& a = corners[i];
            const Vec2& b = corners[(i + 1) % corners.size()];
            if (std::hypot(b.u - a.u, b.v - a.v) > 1.0e-9) {
                Put({SketchCurveKind::Line, {a, b}, 0.0}, move, layer);
            }
        }
    }

    void AddText(const Entity& e, const FlatMove& move, const std::string& layer) {
        const bool isLong = e.type == "MTEXT";
        if (e.type == "ATTRIB" && (e.Flags() & 1) != 0) {
            return; // It is hidden.
        }
        Sketch2DText text;
        text.words = isLong ? detail::WordsOfLongText(e.words) : detail::WordsOfText(e.words);
        letters_ += text.words.size();
        if (text.words.empty() || letters_ > kMostLetters) {
            return;
        }
        Vec2 at = e.At(10);
        double angle = e.Get(50) * std::numbers::pi / 180.0;
        if (isLong) {
            const int place = static_cast<int>(std::clamp(e.Get(71, 1.0), 1.0, 9.0)) - 1; // From the top left, line by line
            text.across = static_cast<TextAcross>(place % 3);
            text.up = std::array{TextUp::Top, TextUp::Middle, TextUp::Bottom}.at(static_cast<std::size_t>(place / 3));
            if (e.Get(11) != 0.0 || e.Get(21) != 0.0) {
                angle = std::atan2(e.Get(21), e.Get(11));
            }
        } else {
            const int across = static_cast<int>(std::clamp(e.Get(72), 0.0, 5.0));
            const int up = static_cast<int>(std::clamp(e.Get(e.type == "ATTRIB" ? 74 : 73), 0.0, 3.0));
            if (across == 3 || across == 5) { // Between two points
                angle = std::atan2(e.Get(21) - at.v, e.Get(11) - at.u);
            } else if (across != 0 || up != 0) {
                at = e.At(11);
                text.across = across == 2 ? TextAcross::Right : across == 0 ? TextAcross::Left : TextAcross::Center;
                text.up = across == 4 ? TextUp::Middle : static_cast<TextUp>(up);
            }
        }
        Vec2 along{move.a * std::cos(angle) + move.c * std::sin(angle), move.b * std::cos(angle) + move.d * std::sin(angle)};
        if (move.a * move.d < move.b * move.c) { // In a mirrored block, the text covers the same place but can still be read.
            along = {-along.u, -along.v};
            text.across = text.across == TextAcross::Left ? TextAcross::Right : text.across == TextAcross::Right ? TextAcross::Left : text.across;
        }
        const double stretch = std::hypot(along.u, along.v);
        if (stretch < 1.0e-12) {
            return;
        }
        text.at = move(at);
        text.height = e.Get(40) * std::abs(move.a * move.d - move.b * move.c) / stretch;
        text.angleDegrees = std::atan2(along.v, along.u) * 180.0 / std::numbers::pi;
        text.layer = layer;
        out.texts.push_back(std::move(text));
    }

    /// A dimension has a block with its picture, which is where it belongs already.
    void AddDimension(const Entity& e, const FlatMove& world, const std::string& layer, int depth) {
        const auto found = file_.blocks.find(e.block);
        if (found == file_.blocks.end() || depth >= kDeepest) {
            ++out.skipped[e.type];
            return;
        }
        const Vec2 by = e.At(12); // Of a copy
        const std::size_t before = out.points.size();
        Add(found->second.entities, world.After({1.0, 0.0, 0.0, 1.0, by.u, by.v}), layer, depth + 1);
        out.points.resize(std::min(before, out.points.size())); // The points that it measures are not drawn.
    }

    void AddPolyline(const Entity& e, const FlatMove& move, const std::string& layer) {
        std::vector<Vec2> corners;
        std::vector<double> bulges;
        if (e.type == "POLYLINE") {
            for (const auto& v : e.vertices) {
                if ((v.Flags() & 16) == 0) { // Not a point that only shapes the curve
                    corners.push_back(v.At(10));
                    bulges.push_back(v.Get(42));
                }
            }
        } else {
            for (const auto& [code, value] : e.numbers) {
                if (code == 10) {
                    corners.push_back({value, 0.0});
                    bulges.push_back(0.0);
                } else if (code == 20 && !corners.empty()) {
                    corners.back().v = value;
                } else if (code == 42 && !bulges.empty()) {
                    bulges.back() = value;
                }
            }
        }
        const std::size_t count = corners.size();
        const std::size_t sides = (e.Flags() & 1) != 0 ? count : std::max<std::size_t>(count, 1) - 1;
        for (std::size_t i = 0; i < sides && count > 1; ++i) {
            const Vec2& a = corners[i];
            const Vec2& b = corners[(i + 1) % count];
            if (std::hypot(b.u - a.u, b.v - a.v) > 1.0e-9) {
                Put(Bulged(a, b, bulges[i]), move, layer);
            }
        }
    }

    void AddBlock(const Entity& e, const FlatMove& move, const std::string& layer, int depth) {
        const auto found = file_.blocks.find(e.block);
        if (found == file_.blocks.end() || depth >= kDeepest) {
            ++out.skipped[e.type];
            return;
        }
        const double angle = e.Get(50) * std::numbers::pi / 180.0;
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        const double wide = e.Get(41, 1.0);
        const double tall = e.Get(42, 1.0);
        const int columns = static_cast<int>(std::clamp(e.Get(70, 1.0), 1.0, 1000.0));
        const int rows = static_cast<int>(std::clamp(e.Get(71, 1.0), 1.0, 1000.0));
        const Vec2 at = e.At(10);
        const Vec2 base = found->second.base;
        for (int i = 0; i < columns * rows && ++steps_ <= kMostSteps; ++i) {
            const double x = i % columns * e.Get(44);
            const double y = i / columns * e.Get(45);
            const FlatMove place{c * wide, s * wide, -s * tall, c * tall, at.u + c * x - s * y, at.v + s * x + c * y};
            Add(found->second.entities, move.After(place).After({1.0, 0.0, 0.0, 1.0, -base.u, -base.v}), layer, depth + 1);
        }
    }

    const DxfFile& file_;
    bool withNotes_ = false;
    std::size_t steps_ = 0;
    std::size_t letters_ = 0;
};

} // namespace

kernel::Result<Sketch2DData> IoPipeline::ImportDxf(const std::filesystem::path& path, DrawingNotes notes) {
    using Out = kernel::Result<Sketch2DData>;
    std::ifstream in(path, std::ios::binary);
    if (!in || !std::filesystem::is_regular_file(path)) {
        return Out::Failure("The file could not be opened");
    }
    std::string start(22, '\0');
    in.read(start.data(), static_cast<std::streamsize>(start.size()));
    if (start.starts_with("AutoCAD Binary DXF")) {
        return Out::Failure("This is a binary DXF file. Save the drawing as a text (ASCII) DXF file");
    }
    in.clear();
    in.seekg(0);
    DxfFile file;
    if (const auto error = Read(in, file); !error.empty()) {
        return Out::Failure("The file could not be read: " + error);
    }
    Collector collector(file, notes);
    collector.Add(file.entities, {}, "0", 0);
    collector.out.millimetersPerUnit = MillimetersOf(file.unit);
    return Out::Success(std::move(collector.out));
}

} // namespace spark3d::io
