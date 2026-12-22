#include "spark3d/services/voice/spoken_command.hpp"

#include "spoken_words.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::services::voice {

namespace {

using Action = SpokenCommand::Action;
using json = nlohmann::json;

constexpr std::array<const char*, 6> kSides{"top", "bottom", "front", "back", "left", "right"};

SpokenCommand Simple(Action action, std::string name = {}) {
    SpokenCommand c;
    c.action = action;
    c.name = std::move(name);
    return c;
}

SpokenCommand Missing(Action action, std::string problem) {
    auto c = Simple(action);
    c.problem = std::move(problem);
    return c;
}

SpokenCommand With(Action action, const json& arguments) {
    auto c = Simple(action);
    c.arguments = arguments.dump();
    return c;
}

/// "top", "left" and so on, or an empty text.
std::string SideIn(const Words& w) {
    for (const auto* side : kSides) {
        if (w.Has(side)) {
            return side;
        }
    }
    return w.HasAny({"upper"}) ? "top" : w.HasAny({"lower", "underside"}) ? "bottom" : w.HasAny({"rear"}) ? "back" : "";
}

std::string PlaneIn(const Words& w) {
    for (const auto& [word, plane] : {std::pair{"xy", "XY"}, std::pair{"xz", "XZ"}, std::pair{"yz", "YZ"}}) {
        if (w.Has(word)) {
            return plane;
        }
    }
    if (!w.Has("plane")) {
        return {};
    }
    const auto side = SideIn(w);
    return side == "top" || side == "bottom" || w.HasAny({"ground", "horizontal"}) ? "XY" : side == "front" || side == "back" ? "XZ" : side == "left" || side == "right" ? "YZ" : "";
}

/// X, Y or Z after "around", "about", "axis" and so on.
std::string AxisIn(const Words& w) {
    for (const auto& [word, axis] : {std::pair{"x", "X"}, std::pair{"y", "Y"}, std::pair{"z", "Z"}}) {
        if (w.Has(word)) {
            return axis;
        }
    }
    return {};
}

/// The place after "at", or the origin.
json PlaceIn(const Words& w) {
    for (const auto* word : {"at", "position", "centered", "center"}) {
        if (const auto at = w.NumbersAfter(word, 2); at.size() == 2) {
            return {at[0], at[1]};
        }
    }
    return {0.0, 0.0};
}

bool Cuts(const Words& w) {
    return w.HasAny({"cut", "cuts", "cutting", "remove", "subtract"});
}

std::optional<double> FirstNumber(const Words& w) {
    for (const auto& word : w.All()) {
        if (word.IsNumber()) {
            return word.number;
        }
    }
    return std::nullopt;
}

// --- Shapes of a sketch ---

SpokenCommand Rectangle(const Words& w, bool square) {
    json shape{{"kind", "rectangle"}};
    const auto sizes = w.NumbersBefore({"at", "corner", "position"});
    const auto width = w.NumberFor({"width", "wide"});
    const auto height = w.NumberFor({"height", "high", "tall", "length", "long"});
    if (square && !sizes.empty()) {
        shape["width"] = shape["height"] = sizes[0];
    } else if (width && height) {
        shape["width"] = *width;
        shape["height"] = *height;
    } else if (sizes.size() >= 2) {
        shape["width"] = sizes[0];
        shape["height"] = sizes[1];
    } else {
        return Missing(Action::Draw, square ? "Say the size, such as \"square 30\"" : "Say both sizes, such as \"rectangle 40 by 25\"");
    }
    shape[w.Has("corner") ? "corner" : "center"] = PlaceIn(w);
    return With(Action::Draw, shape);
}

SpokenCommand Circle(const Words& w) {
    json shape{{"kind", "circle"}, {"center", PlaceIn(w)}};
    const auto sizes = w.NumbersBefore({"at", "position"});
    if (const auto radius = w.NumberFor({"radius"})) {
        shape["diameter"] = 2.0 * *radius;
    } else if (const auto diameter = w.NumberFor({"diameter"})) {
        shape["diameter"] = *diameter;
    } else if (!sizes.empty()) {
        shape["diameter"] = sizes[0];
    } else {
        return Missing(Action::Draw, "Say the size, such as \"circle, diameter 12\"");
    }
    return With(Action::Draw, shape);
}

SpokenCommand Line(const Words& w) {
    const auto from = w.NumbersAfter("from", 2);
    const auto to = w.NumbersAfter("to", 2);
    if (to.size() == 2) {
        json shape{{"kind", "line"}, {"to", to}};
        if (from.size() == 2) {
            shape["from"] = from;
        }
        return With(Action::Draw, shape);
    }
    const auto length = FirstNumber(w);
    const auto* direction = w.Has("left")                         ? "left"
                            : w.Has("right")                      ? "right"
                            : w.HasAny({"up", "upwards", "upward"}) ? "up"
                            : w.HasAny({"down", "downwards", "downward"}) ? "down"
                                                                         : "";
    if (!length || *direction == '\0') {
        return Missing(Action::Draw, "Say where the line goes, such as \"line from 0, 0 to 40, 0\" or \"line 40 right\"");
    }
    return With(Action::Draw, {{"kind", "line"}, {"length", *length}, {"direction", direction}});
}

SpokenCommand Slot(const Words& w) {
    const auto from = w.NumbersAfter("from", 2);
    const auto to = w.NumbersAfter("to", 2);
    const auto sizes = w.NumbersBefore({"at", "from"});
    const auto width = w.NumberFor({"width", "wide"});
    if (from.size() == 2 && to.size() == 2 && (width || !sizes.empty())) {
        return With(Action::Draw, {{"kind", "slot"}, {"from", from}, {"to", to}, {"width", width ? *width : sizes[0]}});
    }
    if (sizes.size() < 2) {
        return Missing(Action::Draw, "Say the length and the width, such as \"slot 40 by 8\"");
    }
    // The length is over all, as on a drawing.
    const double half = 0.5 * (sizes[0] - sizes[1]);
    if (half <= 0.0) {
        return Missing(Action::Draw, "A slot must be longer than it is wide");
    }
    const auto at = PlaceIn(w);
    const double x = at[0].get<double>();
    const double y = at[1].get<double>();
    return With(Action::Draw, {{"kind", "slot"}, {"from", {x - half, y}}, {"to", {x + half, y}}, {"width", sizes[1]}});
}

SpokenCommand Polygon(const Words& w, int sides) {
    auto sizes = w.NumbersBefore({"at"});
    if (sides == 0) {
        const auto said = w.NumberFor({"sides", "sided", "corners"});
        if (!said || *said < 3.0 || *said > 60.0) {
            return Missing(Action::Draw, "Say the number of sides, such as \"polygon with 5 sides, diameter 30\"");
        }
        sides = static_cast<int>(*said);
        std::erase(sizes, *said);
    }
    double radius = 0.0;
    if (const auto r = w.NumberFor({"radius"})) {
        radius = *r;
    } else if (const auto flats = w.NumberFor({"across", "flats"})) {
        radius = 0.5 * *flats / std::cos(std::numbers::pi / sides);
    } else if (!sizes.empty()) {
        radius = 0.5 * sizes[0];
    }
    if (radius <= 0.0) {
        return Missing(Action::Draw, "Say the size, such as \"hexagon, 20 across flats\"");
    }
    const auto at = PlaceIn(w);
    return With(Action::Draw, {{"kind", "polygon"}, {"center", at}, {"corner", {at[0].get<double>() + radius, at[1]}}, {"sides", sides}});
}

std::optional<SpokenCommand> Shape(const Words& w) {
    if (w.HasAny({"rectangle", "rectangles", "rect"})) {
        return Rectangle(w, false);
    }
    if (w.Has("square")) {
        return Rectangle(w, true);
    }
    if (w.HasAny({"circle", "circles"})) {
        return Circle(w);
    }
    if (w.HasAny({"slot"})) {
        return Slot(w);
    }
    for (const auto& [name, sides] : {std::pair{"triangle", 3}, std::pair{"pentagon", 5}, std::pair{"hexagon", 6}, std::pair{"octagon", 8}, std::pair{"polygon", 0}}) {
        if (w.Has(name)) {
            return Polygon(w, sides);
        }
    }
    if (w.Has("line")) {
        return Line(w);
    }
    if (w.Has("point") && w.Has("at")) {
        return With(Action::Draw, {{"kind", "point"}, {"at", PlaceIn(w)}});
    }
    return std::nullopt;
}

// --- Features ---

SpokenCommand Extrude(const Words& w) {
    json f{{"type", "ExtrudeSketch"}};
    if (Cuts(w)) {
        f["operation"] = "Cut";
    } else if (w.HasAny({"new", "separate"}) && w.Has("body")) {
        f["operation"] = "New";
    }
    if (w.HasPhrase({"through"}) || w.HasPhrase({"all", "the", "way"})) {
        f["extent"] = "ThroughAll";
        f["operation"] = "Cut"; // Only a cut can go through everything.
    } else {
        // The taper is not the distance.
        const auto taper = w.NumberFor({"taper", "tapered"});
        for (const auto& word : w.All()) {
            if (word.IsNumber() && word.unit != Unit::Angle && !(taper && word.number == *taper && word.unit == Unit::None && f.contains("distance"))) {
                if (!f.contains("distance")) {
                    f["distance"] = std::abs(word.number);
                    if (word.number < 0.0) {
                        f["side"] = "AgainstNormal";
                    }
                }
            }
        }
        if (!f.contains("distance")) {
            return Missing(Action::AddFeature, Cuts(w) ? "Say how deep, such as \"cut 5 deep\" or \"cut through all\"" : "Say how far, such as \"extrude 10\"");
        }
        if (taper) {
            f["taperDeg"] = *taper;
        }
    }
    if (w.HasAny({"both", "symmetric", "symmetrical", "symmetrically"}) || w.HasPhrase({"mid", "plane"})) {
        f["side"] = "BothSides";
    } else if (w.HasAny({"down", "downward", "downwards", "reverse", "reversed", "opposite", "backwards", "backward"})) {
        f["side"] = "AgainstNormal";
    }
    return With(Action::AddFeature, f);
}

SpokenCommand Revolve(const Words& w) {
    json f{{"type", "RevolveSketch"}, {"angleDeg", FirstNumber(w).value_or(360.0)}};
    if (w.Has("half")) {
        f["angleDeg"] = 180.0;
    }
    if (Cuts(w)) {
        f["operation"] = "Cut";
    }
    f["axisLine"] = w.HasAny({"x", "u", "horizontal"}) ? "U" : "V";
    return With(Action::AddFeature, f);
}

SpokenCommand EdgeFeature(const Words& w, bool round) {
    const auto size = FirstNumber(w);
    if (!size || *size <= 0.0) {
        return Missing(Action::AddFeature, round ? "Say the radius, such as \"fillet all edges 2\"" : "Say the size, such as \"chamfer all edges 1\"");
    }
    json f{{"type", round ? "Fillet" : "Chamfer"}, {round ? "radius" : "distance", *size}};
    const auto side = SideIn(w);
    f["edges"] = w.HasAny({"all", "every", "everything"})    ? "all"
                 : w.HasAny({"vertical", "upright"})          ? "vertical"
                 : !side.empty()                              ? side
                 : w.Has("side")                              ? "vertical"
                                                              : "selected";
    return With(Action::AddFeature, f);
}

SpokenCommand Shell(const Words& w) {
    const auto size = FirstNumber(w);
    if (!size || *size == 0.0) {
        return Missing(Action::AddFeature, "Say how thick the walls are, such as \"shell 2\"");
    }
    const auto side = SideIn(w);
    // Negative keeps the outside.
    return With(Action::AddFeature, {{"type", "Shell"}, {"thickness", -std::abs(*size)}, {"faces", side.empty() ? "selected" : side}});
}

SpokenCommand Hole(const Words& w) {
    json f{{"type", "Hole"}};
    const auto sizes = w.NumbersBefore({"at", "position"});
    const auto depth = w.NumberFor({"deep", "depth"});
    if (const auto radius = w.NumberFor({"radius"})) {
        f["diameter"] = 2.0 * *radius;
    } else if (const auto diameter = w.NumberFor({"diameter"})) {
        f["diameter"] = *diameter;
    } else {
        for (const double size : sizes) {
            if (!depth || size != *depth || sizes.size() == 1) {
                f["diameter"] = size;
                break;
            }
        }
    }
    if (!f.contains("diameter")) {
        return Missing(Action::AddFeature, "Say the diameter, such as \"hole 6\"");
    }
    if (depth) {
        f["depth"] = *depth;
    } else {
        f["throughAll"] = true;
    }
    const auto side = SideIn(w);
    f["face"] = side.empty() ? "selected" : side;
    const auto at = PlaceIn(w);
    f["offsetU"] = at[0];
    f["offsetV"] = at[1];
    return With(Action::AddFeature, f);
}

SpokenCommand MoveFace(const Words& w) {
    const auto distance = FirstNumber(w);
    if (!distance || *distance == 0.0) {
        return Missing(Action::AddFeature, "Say how far, such as \"pull the top face 5\"");
    }
    const auto side = SideIn(w);
    const bool inwards = w.HasAny({"push", "in", "inward", "inwards"});
    return With(Action::AddFeature, {{"type", "PushPullFace"}, {"offset", inwards ? -std::abs(*distance) : *distance}, {"face", side.empty() ? "selected" : side}});
}

std::optional<SpokenCommand> Solid(const Words& w) {
    if (w.HasAny({"box", "cube", "block"})) {
        const auto sizes = w.NumbersBefore({"at"});
        if (sizes.empty() || (sizes.size() < 3 && !w.Has("cube"))) {
            return Missing(Action::AddFeature, "Say three sizes, such as \"box 40 by 30 by 10\"");
        }
        const bool all = sizes.size() >= 3;
        return With(Action::AddFeature, {{"type", "Box"}, {"dx", sizes[0]}, {"dy", all ? sizes[1] : sizes[0]}, {"dz", all ? sizes[2] : sizes[0]}});
    }
    const auto radiusOf = [&](const std::vector<double>& sizes) {
        const auto radius = w.NumberFor({"radius"});
        const auto diameter = w.NumberFor({"diameter"});
        return radius ? *radius : diameter ? 0.5 * *diameter : sizes.empty() ? 0.0 : 0.5 * sizes[0];
    };
    if (w.Has("cylinder")) {
        const auto sizes = w.NumbersBefore({"at"});
        const auto height = w.NumberFor({"height", "high", "tall", "long", "length"});
        if (sizes.size() < 2) {
            return Missing(Action::AddFeature, "Say both sizes, such as \"cylinder, diameter 20, height 40\"");
        }
        return With(Action::AddFeature, {{"type", "Cylinder"}, {"radius", radiusOf(sizes)}, {"height", height.value_or(sizes[1])}});
    }
    if (w.HasAny({"sphere", "ball"}) && !w.Has("bearing")) {
        const auto sizes = w.NumbersBefore({"at"});
        if (sizes.empty()) {
            return Missing(Action::AddFeature, "Say the size, such as \"sphere, diameter 20\"");
        }
        return With(Action::AddFeature, {{"type", "Sphere"}, {"radius", radiusOf(sizes)}});
    }
    return std::nullopt;
}

SpokenCommand Mirror(const Words& w) {
    const auto plane = PlaneIn(w);
    if (plane.empty()) {
        return Missing(Action::AddFeature, "Say the plane, such as \"mirror on the YZ plane\"");
    }
    json f{{"type", "Mirror"}, {"plane", plane}};
    if (!w.HasAny({"body", "part", "everything"})) {
        f["repeat"] = "last";
    }
    return With(Action::AddFeature, f);
}

SpokenCommand Pattern(const Words& w) {
    json f;
    const bool turns = w.HasAny({"circular", "around", "polar", "round"});
    const auto axis = AxisIn(w);
    if (turns) {
        const auto count = w.NumberFor({"copies", "by", "instances", "pieces", "holes"});
        const auto number = count ? count : FirstNumber(w);
        if (!number || *number < 2.0) {
            return Missing(Action::AddFeature, "Say how many, such as \"circular pattern, 6 copies around Z\"");
        }
        f = {{"type", "PatternCircular"}, {"count", std::round(*number)}, {"angleDeg", 360.0}, {"axis", axis.empty() ? "Z" : axis}};
        for (const auto& word : w.All()) {
            if (word.unit == Unit::Angle) {
                f["angleDeg"] = word.number;
            }
        }
    } else {
        const auto counts = w.NumbersBefore({"spacing", "spaced", "apart", "distance", "every"});
        auto spacing = w.NumbersAfter("spacing", 2);
        for (const auto* word : {"spaced", "distance", "every"}) {
            if (spacing.empty()) {
                spacing = w.NumbersAfter(word, 2);
            }
        }
        const std::size_t given = counts.size();
        if (spacing.empty() && given >= 2 && w.Has("apart")) {
            spacing = {counts.back()};
        }
        if (given == 0 || spacing.empty() || counts[0] < 1.0) {
            return Missing(Action::AddFeature, "Say how many and how far apart, such as \"rectangular pattern 3 by 2, spacing 20 by 15\"");
        }
        const bool rows = given >= 2 && !w.Has("apart");
        f = {{"type", "PatternRectangular"}, {"countX", std::round(counts[0])}, {"spacingX", spacing[0]}, {"countY", rows ? std::round(counts[1]) : 1.0}, {"spacingY", spacing.back()}, {"axis", axis.empty() ? "X" : axis}, {"axis2", axis == "Y" ? "X" : "Y"}};
    }
    if (!w.HasAny({"body", "part"})) {
        f["repeat"] = "last";
    }
    return With(Action::AddFeature, f);
}

std::optional<SpokenCommand> Feature(const Words& w) {
    if (w.HasAny({"extrude", "extruding"}) || (w.StartsWithAny({"cut"}) && !w.HasAny({"hole", "revolve"}))) {
        return Extrude(w);
    }
    if (w.HasAny({"revolve", "revolved"})) {
        return Revolve(w);
    }
    if (w.HasAny({"pattern"})) {
        return Pattern(w);
    }
    if (w.Has("mirror")) {
        return Mirror(w);
    }
    if (w.Has("fillet") || (w.Has("round") && w.HasAny({"edge", "edges", "corners"}))) {
        return EdgeFeature(w, true);
    }
    // Speech recognizers know few machinists: "filled", "flay" and "fole" all edges are fillets.
    if (w.HasAny({"edges", "edge"}) && FirstNumber(w) && !w.HasAny({"chamfer", "bevel"})) {
        const auto& first = w.All().front().text;
        if (first.starts_with("f") || first.starts_with("ph")) {
            return EdgeFeature(w, true);
        }
    }
    if (w.HasAny({"chamfer", "bevel"})) {
        return EdgeFeature(w, false);
    }
    if (w.HasAny({"shell", "hollow"})) {
        return Shell(w);
    }
    if (w.HasAny({"hole", "holes", "drill"})) {
        return Hole(w);
    }
    if ((w.HasAny({"push", "pull", "move", "offset"}) && w.Has("face")) || (w.StartsWithAny({"push", "pull"}) && FirstNumber(w))) {
        return MoveFace(w);
    }
    return Solid(w);
}

// --- Everything else ---

std::optional<SpokenCommand> Look(const Words& w) {
    if (w.HasPhrase({"zoom", "all"}) || w.HasPhrase({"zoom", "out"}) || w.HasPhrase({"zoom", "extents"}) || w.StartsWithAny({"fit"}) || (w.Has("zoom") && w.Has("fit")) || w.HasPhrase({"show", "everything"})) {
        return Simple(Action::View, "fit");
    }
    const bool looks = w.HasAny({"view", "look"}) || (w.Has("show") && w.Has("from"));
    if (w.HasAny({"isometric", "iso"}) || w.HasPhrase({"home", "view"})) {
        return Simple(Action::View, "home");
    }
    if (looks && w.Has("previous")) {
        return Simple(Action::View, "previous");
    }
    if (looks && w.HasPhrase({"look", "at"})) {
        return Simple(Action::View, "face");
    }
    if (const auto side = SideIn(w); looks && !side.empty() && w.All().size() <= 7) {
        return Simple(Action::View, side);
    }
    return std::nullopt;
}

std::optional<SpokenCommand> Sketch(const Words& w) {
    if (!w.HasAny({"sketch", "sketching"})) {
        return std::nullopt;
    }
    if (w.HasAny({"finish", "finished", "close", "exit", "end", "done", "complete", "leave", "stop"})) {
        return Simple(Action::FinishSketch);
    }
    if (w.HasAny({"cancel", "discard", "abort"})) {
        return Simple(Action::CancelSketch);
    }
    if (!w.HasAny({"start", "new", "create", "begin", "make", "open", "add", "on", "draw"}) && w.All().size() > 1) {
        return std::nullopt; // Such as "delete sketch 2"
    }
    auto place = PlaneIn(w);
    if (place.empty()) {
        place = SideIn(w);
        if (place.empty() && !w.HasAny({"face", "this", "selected", "here"})) {
            return Missing(Action::StartSketch, "Say where, such as \"sketch on the XZ plane\" or \"sketch on the top face\"");
        }
    }
    return Simple(Action::StartSketch, place);
}

std::optional<SpokenCommand> Change(const Words& w) {
    if (!w.StartsWithAny({"set", "change", "make"}) || w.All().size() < 3 || !w.All().back().IsNumber()) {
        return std::nullopt;
    }
    // "Set the width to 60", "change the depth of hole 1 to 20"
    const auto& all = w.All();
    std::size_t end = all.size() - 1;
    if (all[end - 1].text == "to" || all[end - 1].text == "equals" || all[end - 1].text == "equal") {
        --end;
    } else if (w.StartsWithAny({"make"})) {
        return std::nullopt; // "Make a box 10 by 10 by 10"
    }
    std::vector<Word> name;
    for (std::size_t i = 1; i < end; ++i) {
        const auto& text = all[i].text;
        if (all[i].IsNumber() || (text != "the" && text != "a" && text != "parameter" && text != "value")) {
            name.push_back(all[i]);
        }
    }
    if (name.empty()) {
        return std::nullopt;
    }
    auto c = Simple(Action::ChangeValue, Words(name).Joined());
    c.value = all.back().number;
    return c;
}

std::optional<SpokenCommand> Remove(const Words& w) {
    if (!w.StartsWithAny({"delete", "remove", "erase"})) {
        return std::nullopt;
    }
    if (w.HasAny({"last", "that", "it", "this"}) || w.All().size() == 1) {
        return Simple(Action::DeleteLast);
    }
    const std::size_t skip = w.All()[1].text == "the" ? 2 : 1;
    return Simple(Action::Delete, w.Joined(skip));
}

SpokenCommand Understand(const Words& w) {
    const auto size = w.All().size();
    if (w.Has("listening") || w.HasPhrase({"microphone", "off"})) {
        return Simple(Action::StopListening);
    }
    if (w.StartsWithAny({"undo"}) || w.HasPhrase({"go", "back"}) || w.HasPhrase({"scratch", "that"}) || w.HasPhrase({"take", "that", "back"})) {
        return Simple(Action::Undo);
    }
    if (w.StartsWithAny({"redo"})) {
        return Simple(Action::Redo);
    }
    if (size <= 5 && w.StartsWithAny({"new", "start", "create", "begin"}) && w.Has("new") && w.HasAny({"part", "document", "file"})) {
        return Simple(Action::NewPart);
    }
    if (size <= 3 && w.StartsWithAny({"save"}) && !w.Has("as")) {
        return Simple(Action::Save);
    }
    if (size == 1 && w.StartsWithAny({"ok", "okay", "apply", "accept", "yes", "confirm", "enter"})) {
        return Simple(Action::Accept);
    }
    if (size == 1 && w.StartsWithAny({"cancel", "escape", "no", "nevermind"})) {
        return Simple(Action::Cancel);
    }
    if (w.StartsWithAny({"help"}) || w.HasPhrase({"what", "can", "i", "say"})) {
        return Simple(Action::Help);
    }
    if (w.HasAny({"close", "complete", "finish"}) && w.HasAny({"shape", "loop", "profile", "outline"})) {
        return Simple(Action::CloseShape);
    }
    if (w.StartsWithAny({"select", "pick", "choose"})) {
        if (const auto side = SideIn(w); !side.empty()) {
            return Simple(Action::Select, side);
        }
        if (w.HasAny({"nothing", "none"})) {
            return Simple(Action::Select);
        }
    }
    if (w.HasPhrase({"clear", "selection"}) || w.HasPhrase({"clear", "the", "selection"})) {
        return Simple(Action::Select);
    }
    for (const auto& reader : {Remove, Change, Sketch, Look, Feature, Shape}) {
        if (auto command = reader(w)) {
            return *command;
        }
    }
    std::size_t skip = 0;
    static const std::vector<std::string_view> kOpeners{"open", "show", "start", "run", "press", "click", "the", "a", "an", "go", "to", "use", "me", "insert", "add"};
    while (skip + 1 < size && std::find(kOpeners.begin(), kOpeners.end(), std::string_view(w.All()[skip].text)) != kOpeners.end()) {
        ++skip;
    }
    return Simple(Action::Unknown, w.Joined(skip));
}

} // namespace

std::vector<SpokenCommand> ParseSpeech(const std::string& text) {
    const auto parts = SplitSpeech(text);
    std::vector<SpokenCommand> commands;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        auto words = parts[i];
        auto command = Understand(words);
        // A recognizer may write a pause as the end of a sentence: "Shell 2. Open at the top."
        if (command.action != Action::Unknown && i + 1 < parts.size() && Understand(parts[i + 1]).action == Action::Unknown) {
            auto all = words.All();
            all.insert(all.end(), parts[i + 1].All().begin(), parts[i + 1].All().end());
            auto joined = Understand(Words(all));
            if (joined.action == command.action && joined.problem.empty() && (joined.arguments != command.arguments || joined.name != command.name)) {
                command = std::move(joined);
                words = Words(std::move(all));
                ++i;
            }
        }
        command.heard = words.Joined();
        // It may also write a short phrase twice.
        if (command.action == Action::Draw || command.action == Action::AddFeature) {
            if (!commands.empty() && commands.back() == command) {
                continue;
            }
        }
        commands.push_back(std::move(command));
    }
    return commands;
}

const std::vector<SpokenExamples>& ExamplesOfSpeech() {
    static const std::vector<SpokenExamples> kExamples{
        {"Sketch", {"Start a sketch on the XZ plane", "Sketch on the top face", "Finish sketch", "Cancel sketch"}},
        {"Draw",
         {"Rectangle 40 by 25", "Square 30 at 10, 5", "Circle, diameter 12, at 10, 5", "Slot 40 by 8", "Hexagon, 20 across flats",
          "Line from 0, 0 to 40, 0", "Line 20 up", "Close the shape"}},
        {"Build",
         {"Extrude 10 millimeters", "Extrude 20 both sides", "Cut 5 deep", "Cut through all", "Revolve 360 degrees around the vertical axis",
          "Box 40 by 30 by 10", "Cylinder, diameter 20, height 40"}},
        {"Change",
         {"Fillet all edges 2", "Chamfer the top edges 1", "Shell 2, open at the top", "Hole 6 at 10, 5", "Hole, diameter 8, 12 deep",
          "Pull the top face 5", "Circular pattern, 6 copies around Z", "Rectangular pattern 3 by 2, spacing 20 by 15", "Mirror on the YZ plane"}},
        {"Edit", {"Undo", "Redo", "Delete that", "Delete fillet 1", "Set width to 60", "Change the diameter of hole 1 to 8", "Select the top face"}},
        {"View and program", {"Front view", "Home view", "Zoom all", "New part", "Save", "Materials", "OK", "Cancel", "Stop listening"}},
    };
    return kExamples;
}

const char* SpeechHint() {
    return "Start a sketch on the X-Z plane. Rectangle 40 by 25. Circle, diameter 12.5, at 10, 5. Finish sketch. Extrude 10 mm. "
           "Fillet all edges 2 mm. Chamfer. Shell 2. Hole 6 through all. Revolve. Slot. Hexagon. Undo. Front view.";
}

} // namespace spark3d::services::voice
