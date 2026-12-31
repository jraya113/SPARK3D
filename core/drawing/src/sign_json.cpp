// The signs of symbols in the file of a drawing.
#include "spark3d/drawing/drawing_file.hpp"

#include "drawing_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <array>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <utility>

namespace spark3d::drawing {

using nlohmann::json;

namespace detail {

namespace {

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kBalloonShapes{
    NamedValue<BalloonShape>{BalloonShape::Circle, "circle"}, NamedValue<BalloonShape>{BalloonShape::Split, "split"},
    NamedValue<BalloonShape>{BalloonShape::Hexagon, "hexagon"}, NamedValue<BalloonShape>{BalloonShape::Square, "square"},
    NamedValue<BalloonShape>{BalloonShape::Plain, "plain"}};

constexpr std::array kReaches{NamedValue<ToleranceReach>{ToleranceReach::Feature, "feature"},
                              NamedValue<ToleranceReach>{ToleranceReach::AllAround, "allAround"},
                              NamedValue<ToleranceReach>{ToleranceReach::AllOver, "allOver"}};

constexpr std::array kSurfaceProcesses{
    NamedValue<SurfaceProcess>{SurfaceProcess::Any, "any"}, NamedValue<SurfaceProcess>{SurfaceProcess::Machined, "machined"},
    NamedValue<SurfaceProcess>{SurfaceProcess::NotMachined, "notMachined"}};

constexpr std::array kCharacteristics{
    NamedValue<Characteristic>{Characteristic::Straightness, "straightness"},
    NamedValue<Characteristic>{Characteristic::Flatness, "flatness"},
    NamedValue<Characteristic>{Characteristic::Roundness, "roundness"},
    NamedValue<Characteristic>{Characteristic::Cylindricity, "cylindricity"},
    NamedValue<Characteristic>{Characteristic::LineProfile, "lineProfile"},
    NamedValue<Characteristic>{Characteristic::SurfaceProfile, "surfaceProfile"},
    NamedValue<Characteristic>{Characteristic::Angularity, "angularity"},
    NamedValue<Characteristic>{Characteristic::Perpendicularity, "perpendicularity"},
    NamedValue<Characteristic>{Characteristic::Parallelism, "parallelism"},
    NamedValue<Characteristic>{Characteristic::Position, "position"},
    NamedValue<Characteristic>{Characteristic::Concentricity, "concentricity"},
    NamedValue<Characteristic>{Characteristic::Symmetry, "symmetry"},
    NamedValue<Characteristic>{Characteristic::Runout, "runout"},
    NamedValue<Characteristic>{Characteristic::TotalRunout, "totalRunout"}};

constexpr std::array kWeldKinds{
    NamedValue<WeldKind>{WeldKind::Fillet, "fillet"}, NamedValue<WeldKind>{WeldKind::Square, "square"},
    NamedValue<WeldKind>{WeldKind::V, "v"}, NamedValue<WeldKind>{WeldKind::Bevel, "bevel"},
    NamedValue<WeldKind>{WeldKind::U, "u"}, NamedValue<WeldKind>{WeldKind::J, "j"},
    NamedValue<WeldKind>{WeldKind::FlareV, "flareV"}, NamedValue<WeldKind>{WeldKind::FlareBevel, "flareBevel"},
    NamedValue<WeldKind>{WeldKind::Plug, "plug"}, NamedValue<WeldKind>{WeldKind::Spot, "spot"},
    NamedValue<WeldKind>{WeldKind::Seam, "seam"}, NamedValue<WeldKind>{WeldKind::Back, "back"},
    NamedValue<WeldKind>{WeldKind::Surfacing, "surfacing"}, NamedValue<WeldKind>{WeldKind::Edge, "edge"}};

constexpr std::array kWeldContours{
    NamedValue<WeldContour>{WeldContour::None, "none"}, NamedValue<WeldContour>{WeldContour::Flush, "flush"},
    NamedValue<WeldContour>{WeldContour::Convex, "convex"}, NamedValue<WeldContour>{WeldContour::Concave, "concave"}};

constexpr std::array kWeldStandards{NamedValue<WeldStandard>{WeldStandard::Aws, "aws"},
                                    NamedValue<WeldStandard>{WeldStandard::Iso, "iso"}};

WeldSign WeldSignFrom(const json& j) {
    const auto text = [&j](const char* name) { return j.at(name).get<std::string>(); };
    return {ValueOf(kWeldKinds, j.at("weld")), text("size"), text("length"), text("angle"), text("root"),
            ValueOf(kWeldContours, j.at("contour")), text("finish")};
}

Weld WeldFrom(const json& j) {
    Weld weld;
    weld.tail = j.at("tail").get<std::string>();
    weld.allAround = j.at("allAround").get<bool>();
    weld.onSite = j.at("onSite").get<bool>();
    weld.arrow.reset();
    if (j.contains("side")) { // Before version 4, both sides were the same.
        const WeldSign sign{ValueOf(kWeldKinds, j.at("weld")), j.at("size").get<std::string>(), j.at("length").get<std::string>(),
                            {}, {}, WeldContour::None, {}};
        const auto side = j.at("side").get<std::string>();
        if (side != "other") {
            weld.arrow = sign;
        }
        if (side != "arrow") {
            weld.other = sign;
        }
        return weld;
    }
    weld.staggered = j.at("staggered").get<bool>();
    weld.standard = ValueOf(kWeldStandards, j.at("standard"));
    if (const auto side = j.find("arrow"); side != j.end()) {
        weld.arrow = WeldSignFrom(*side);
    }
    if (const auto side = j.find("other"); side != j.end()) {
        weld.other = WeldSignFrom(*side);
    }
    if (!weld.arrow && !weld.other) {
        throw std::runtime_error("a weld symbol has no weld");
    }
    return weld;
}

} // namespace

static json ToJson(const Balloon& s) {
    json j{{"kind", "balloon"}, {"body", s.body}};
    if (s.shape != BalloonShape::Circle) {
        j["shape"] = NameOf(kBalloonShapes, s.shape);
    }
    return j;
}

static json ToJson(const OwnSign& s) {
    return {{"kind", "own"}, {"symbol", s.symbol}, {"scale", s.scale}, {"angle", s.angle}, {"leader", s.hasLeader}, {"values", s.values}};
}

static json ToJson(const Datum& s) { return {{"kind", "datum"}, {"letter", s.letter}}; }

static json ToJson(const SurfaceTexture& s) {
    return {{"kind", "surface"}, {"process", NameOf(kSurfaceProcesses, s.process)}, {"value", s.value}};
}

static json ToJson(const GeometricTolerance& s) {
    json j{{"kind", "tolerance"},
           {"characteristic", NameOf(kCharacteristics, s.characteristic)},
           {"diameter", s.diameter},
           {"value", s.value},
           {"datums", s.datums}};
    for (const auto& row : s.more) {
        json r{{"diameter", row.diameter}, {"value", row.value}, {"datums", row.datums}};
        if (row.characteristic) {
            r["characteristic"] = NameOf(kCharacteristics, *row.characteristic);
        }
        j["more"].push_back(std::move(r));
    }
    if (s.reach != ToleranceReach::Feature) {
        j["reach"] = NameOf(kReaches, s.reach);
    }
    return j;
}

static json ToJson(const WeldSign& s) {
    return {{"weld", NameOf(kWeldKinds, s.kind)},
            {"size", s.size},
            {"length", s.length},
            {"angle", s.angle},
            {"root", s.root},
            {"contour", NameOf(kWeldContours, s.contour)},
            {"finish", s.finish}};
}

static json ToJson(const Weld& s) {
    json j{{"kind", "weld"},
           {"tail", s.tail},
           {"allAround", s.allAround},
           {"onSite", s.onSite},
           {"staggered", s.staggered},
           {"standard", NameOf(kWeldStandards, s.standard)}};
    if (s.arrow) {
        j["arrow"] = ToJson(*s.arrow);
    }
    if (s.other) {
        j["other"] = ToJson(*s.other);
    }
    return j;
}

json ToJson(const Sign& s) {
    return std::visit([](const auto& sign) { return ToJson(sign); }, s);
}

Sign SignFrom(const json& sign) {
    const auto text = [&sign](const char* name) { return sign.at(name).get<std::string>(); };
    const auto kind = text("kind");
    if (kind == "balloon") {
        const auto shape = sign.find("shape");
        return Balloon{text("body"), shape == sign.end() ? BalloonShape::Circle : ValueOf(kBalloonShapes, *shape)};
    }
    if (kind == "own") {
        const double scale = Positive(sign.at("scale"));
        if (scale > 1000.0) {
            throw std::runtime_error("a symbol is too large");
        }
        return OwnSign{package::WholeNumber(sign.at("symbol")), scale, Number(sign.at("angle")), sign.at("leader").get<bool>(), sign.at("values").get<std::map<std::string, std::string>>()};
    }
    if (kind == "datum") {
        return Datum{text("letter")};
    }
    if (kind == "surface") {
        return SurfaceTexture{ValueOf(kSurfaceProcesses, sign.at("process")), text("value")};
    }
    if (kind == "tolerance") {
        GeometricTolerance out{ValueOf(kCharacteristics, sign.at("characteristic")), sign.at("diameter").get<bool>(),
                               text("value"), sign.at("datums").get<std::vector<std::string>>()};
        for (const auto& r : ListIn(sign, "more")) {
            ToleranceRow row{std::nullopt, r.at("diameter").get<bool>(), r.at("value").get<std::string>(), r.at("datums").get<std::vector<std::string>>()};
            if (const auto what = r.find("characteristic"); what != r.end()) {
                row.characteristic = ValueOf(kCharacteristics, *what);
            }
            out.more.push_back(std::move(row));
        }
        if (const auto reach = sign.find("reach"); reach != sign.end()) {
            out.reach = ValueOf(kReaches, *reach);
        }
        return out;
    }
    if (kind == "weld") {
        return WeldFrom(sign);
    }
    throw std::runtime_error("unknown symbol " + kind);
}

} // namespace detail

} // namespace spark3d::drawing
