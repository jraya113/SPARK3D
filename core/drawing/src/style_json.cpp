// Styles in the file of a drawing.
#include "spark3d/drawing/drawing_file.hpp"

#include "drawing_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace spark3d::drawing {

using nlohmann::json;

namespace detail {

namespace {

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kPenNames{
    NamedValue<Pen>{Pen::Outline, "outline"}, NamedValue<Pen>{Pen::Tangent, "tangent"}, NamedValue<Pen>{Pen::Hidden, "hidden"},
    NamedValue<Pen>{Pen::Center, "center"}, NamedValue<Pen>{Pen::Thin, "thin"}, NamedValue<Pen>{Pen::Cut, "cut"},
    NamedValue<Pen>{Pen::Frame, "frame"}, NamedValue<Pen>{Pen::Phantom, "phantom"}, NamedValue<Pen>{Pen::Text, "text"}};

constexpr std::array kLinePatterns{
    NamedValue<LinePattern>{LinePattern::Usual, "usual"}, NamedValue<LinePattern>{LinePattern::Solid, "solid"},
    NamedValue<LinePattern>{LinePattern::Dashed, "dashed"}, NamedValue<LinePattern>{LinePattern::Dotted, "dotted"},
    NamedValue<LinePattern>{LinePattern::Center, "center"}, NamedValue<LinePattern>{LinePattern::Phantom, "phantom"}};

constexpr std::array kArrowHeads{
    NamedValue<ArrowHead>{ArrowHead::Filled, "filled"}, NamedValue<ArrowHead>{ArrowHead::Open, "open"},
    NamedValue<ArrowHead>{ArrowHead::Dot, "dot"}, NamedValue<ArrowHead>{ArrowHead::Slash, "slash"}};

constexpr std::array kTextPlaces{
    NamedValue<TextPlace>{TextPlace::Standard, "standard"}, NamedValue<TextPlace>{TextPlace::Above, "above"}, NamedValue<TextPlace>{TextPlace::InLine, "inLine"}};

LayerLook LookFrom(const json& j) {
    LayerLook look;
    if (const auto color = j.find("color"); color != j.end()) {
        look.color = Color{package::WholeNumber<std::uint8_t>(color->at(0)), package::WholeNumber<std::uint8_t>(color->at(1)), package::WholeNumber<std::uint8_t>(color->at(2))};
    }
    if (const auto width = j.find("width"); width != j.end()) {
        look.width = std::min(Positive(*width), 10.0);
    }
    if (const auto pattern = j.find("pattern"); pattern != j.end()) {
        look.pattern = ValueOf(kLinePatterns, *pattern);
    }
    look.isShown = j.value("shown", true);
    return look;
}

/// Letters and arrows of a size that fits on a sheet
double SizeFrom(const json& j) {
    const double value = Positive(j);
    if (value > 100.0) {
        throw std::runtime_error("a style is too large");
    }
    return value;
}

} // namespace

static json ToJson(const LayerLook& look) {
    json j = json::object();
    if (look.color) {
        j["color"] = {look.color->red, look.color->green, look.color->blue};
    }
    if (look.width > 0.0) {
        j["width"] = look.width;
    }
    if (look.pattern != LinePattern::Usual) {
        j["pattern"] = NameOf(kLinePatterns, look.pattern);
    }
    if (!look.isShown) {
        j["shown"] = false;
    }
    return j;
}

json ToJson(const Styles& styles) {
    json j{{"clearsTexts", styles.clearsTexts}, {"lines", json::object()}, {"layers", json::array()}, {"dimensions", json::array()}, {"texts", json::array()}};
    for (const auto& [pen, look] : styles.pens) {
        j["lines"][NameOf(kPenNames, pen)] = ToJson(look);
    }
    for (const auto& layer : styles.layers) {
        j["layers"].push_back({{"id", layer.id}, {"name", layer.name}, {"look", ToJson(layer.look)}});
    }
    for (const auto& s : styles.dimensions) {
        j["dimensions"].push_back({{"id", s.id},
                                   {"name", s.name},
                                   {"font", s.font},
                                   {"height", s.height},
                                   {"head", NameOf(kArrowHeads, s.head)},
                                   {"arrow", s.arrow},
                                   {"gap", s.gap},
                                   {"overshoot", s.overshoot},
                                   {"place", NameOf(kTextPlaces, s.place)},
                                   {"decimals", s.decimals},
                                   {"otherUnit", s.hasOtherUnit}});
    }
    for (const auto& s : styles.texts) {
        j["texts"].push_back({{"id", s.id}, {"name", s.name}, {"font", s.font}, {"height", s.height}, {"bold", s.isBold}, {"italic", s.isItalic}});
    }
    return j;
}

Styles StylesFrom(const json& j) {
    Styles styles;
    styles.clearsTexts = j.value("clearsTexts", true);
    for (const auto& [name, look] : j.at("lines").items()) {
        styles.pens[ValueOf(kPenNames, json(name))] = LookFrom(look);
    }
    for (const auto& each : j.at("layers")) {
        styles.layers.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), LookFrom(each.at("look"))});
    }
    styles.dimensions.clear();
    for (const auto& each : j.at("dimensions")) {
        styles.dimensions.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), each.at("font").get<std::string>(), SizeFrom(each.at("height")),
                                     ValueOf(kArrowHeads, each.at("head")), SizeFrom(each.at("arrow")), NotNegative(each.at("gap")), NotNegative(each.at("overshoot")),
                                     ValueOf(kTextPlaces, each.at("place")), std::clamp(package::WholeNumber(each.at("decimals")), 0, 6), each.at("otherUnit").get<bool>()});
    }
    styles.texts.clear();
    for (const auto& each : j.at("texts")) {
        styles.texts.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), each.at("font").get<std::string>(), SizeFrom(each.at("height")),
                                each.at("bold").get<bool>(), each.at("italic").get<bool>()});
    }
    if (styles.dimensions.empty() || styles.texts.empty()) {
        throw std::runtime_error("there is no style");
    }
    return styles;
}

} // namespace detail

} // namespace spark3d::drawing
