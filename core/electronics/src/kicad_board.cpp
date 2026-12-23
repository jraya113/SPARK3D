#include "spark3d/electronics/kicad.hpp"

#include "spark3d/package/linked_file.hpp"
#include "spark3d/process/process_runner.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::electronics {

namespace {

/// A word, or a list in parentheses. The text belongs to the caller.
struct Item {
    std::string_view word; // Of a text in quotes, everything between them
    bool isList = false;
    std::vector<Item> items;

    /// The first word of the list, which says what it is.
    [[nodiscard]] std::string_view Kind() const { return items.empty() ? std::string_view() : items.front().word; }
    [[nodiscard]] const Item* Find(std::string_view kind) const {
        const auto it = std::find_if(items.begin(), items.end(),
                                     [kind](const Item& i) { return i.isList && i.Kind() == kind; });
        return it == items.end() ? nullptr : &*it;
    }
    [[nodiscard]] std::string_view Word(std::size_t index) const {
        return index < items.size() && !items[index].isList ? items[index].word : std::string_view();
    }
    [[nodiscard]] double Number(std::size_t index, double otherwise = 0.0) const {
        return io::detail::ParseDouble(Word(index)).value_or(otherwise);
    }
};

std::string Unescape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            out += text[i] == 'n' ? '\n' : text[i];
        } else {
            out += text[i];
        }
    }
    // KiCad writes a slash inside a name this way, because a slash also separates sheets.
    constexpr std::string_view kSlash = "{slash}";
    for (auto at = out.find(kSlash); at != std::string::npos; at = out.find(kSlash, at + 1)) {
        out.replace(at, kSlash.size(), "/");
    }
    return out;
}

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/// Real boards need about ten levels. The limit keeps a damaged file from using up the stack.
constexpr std::size_t kMaxDepth = 100;

std::optional<Item> ParseText(std::string_view text) {
    Item root;
    root.isList = true;
    std::vector<Item> open;
    open.push_back(std::move(root));
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (IsSpace(c)) {
            ++i;
        } else if (c == '(') {
            if (open.size() >= kMaxDepth) {
                return std::nullopt;
            }
            open.emplace_back().isList = true;
            ++i;
        } else if (c == ')') {
            if (open.size() < 2) {
                return std::nullopt;
            }
            Item done = std::move(open.back());
            open.pop_back();
            open.back().items.push_back(std::move(done));
            ++i;
        } else if (c == '"') {
            std::size_t end = i + 1;
            while (end < text.size() && text[end] != '"') {
                end += text[end] == '\\' ? 2 : 1;
            }
            if (end >= text.size()) {
                return std::nullopt;
            }
            open.back().items.push_back({text.substr(i + 1, end - i - 1), false, {}});
            i = end + 1;
        } else {
            std::size_t end = i;
            while (end < text.size() && !IsSpace(text[end]) && text[end] != '(' && text[end] != ')') {
                ++end;
            }
            open.back().items.push_back({text.substr(i, end - i), false, {}});
            i = end;
        }
    }
    if (open.size() != 1) {
        return std::nullopt;
    }
    return std::move(open.front());
}

/// Turns by an angle in degrees the way KiCad does it on its sheet, where Y points down.
kernel::Vec2 Turned(const kernel::Vec2& p, double degrees) {
    const double a = degrees * std::numbers::pi / 180.0;
    return {p.u * std::cos(a) + p.v * std::sin(a), -p.u * std::sin(a) + p.v * std::cos(a)};
}

class Bounds {
public:
    void Add(const kernel::Vec2& p) {
        low_ = empty_ ? p : kernel::Vec2{std::min(low_.u, p.u), std::min(low_.v, p.v)};
        high_ = empty_ ? p : kernel::Vec2{std::max(high_.u, p.u), std::max(high_.v, p.v)};
        empty_ = false;
    }
    [[nodiscard]] bool Empty() const { return empty_; }
    [[nodiscard]] kernel::Vec2 Middle() const { return {(low_.u + high_.u) / 2, (low_.v + high_.v) / 2}; }
    [[nodiscard]] kernel::Vec2 Size() const { return {high_.u - low_.u, high_.v - low_.v}; }

private:
    kernel::Vec2 low_{};
    kernel::Vec2 high_{};
    bool empty_ = true;
};

/// Where a footprint lies on the sheet.
struct Place {
    kernel::Vec2 at{};
    double angle = 0.0;

    [[nodiscard]] kernel::Vec2 Of(const kernel::Vec2& local) const {
        const auto p = Turned(local, angle);
        return {at.u + p.u, at.v + p.v};
    }
};

kernel::Vec2 Point(const Item& item) {
    return {item.Number(1), item.Number(2)};
}

/// The points of an arc that can be the outermost ones: its ends, and where it crosses the
/// horizontal and vertical lines through its center.
void AddArc(const kernel::Vec2& a, const kernel::Vec2& mid, const kernel::Vec2& b, Bounds& bounds) {
    bounds.Add(a);
    bounds.Add(mid);
    bounds.Add(b);
    const double d = 2 * (a.u * (mid.v - b.v) + mid.u * (b.v - a.v) + b.u * (a.v - mid.v));
    if (std::abs(d) < 1e-9) {
        return; // The three points lie on a line.
    }
    const double aa = a.u * a.u + a.v * a.v;
    const double mm = mid.u * mid.u + mid.v * mid.v;
    const double bb = b.u * b.u + b.v * b.v;
    const kernel::Vec2 c{(aa * (mid.v - b.v) + mm * (b.v - a.v) + bb * (a.v - mid.v)) / d,
                         (aa * (b.u - mid.u) + mm * (a.u - b.u) + bb * (mid.u - a.u)) / d};
    const double r = std::hypot(a.u - c.u, a.v - c.v);
    const auto turn = [](double angle) { return std::fmod(angle + 4 * std::numbers::pi, 2 * std::numbers::pi); };
    const double start = std::atan2(a.v - c.v, a.u - c.u);
    const double toMid = turn(std::atan2(mid.v - c.v, mid.u - c.u) - start);
    const double toEnd = turn(std::atan2(b.v - c.v, b.u - c.u) - start);
    const bool forward = toMid <= toEnd;
    for (int quarter = 0; quarter < 4; ++quarter) {
        const double angle = quarter * std::numbers::pi / 2;
        const double to = turn(angle - start);
        if (forward ? to <= toEnd : to >= toEnd) {
            bounds.Add({c.u + r * std::cos(angle), c.v + r * std::sin(angle)});
        }
    }
}

/// Adds a drawn line of the board or of a footprint when it belongs to the board outline.
void AddOutline(const Item& item, const Place& place, Bounds& bounds) {
    const auto kind = item.Kind();
    const bool isDrawing = kind.starts_with("gr_") || kind.starts_with("fp_");
    const auto* layer = isDrawing ? item.Find("layer") : nullptr;
    if (!layer || layer->Word(1) != "Edge.Cuts") {
        return;
    }
    const auto shape = kind.substr(3);
    const auto* start = item.Find("start");
    const auto* mid = item.Find("mid");
    const auto* end = item.Find("end");
    const auto* center = item.Find("center");
    if (shape == "circle" && center && end) {
        const auto c = place.Of(Point(*center));
        const auto e = place.Of(Point(*end));
        const double r = std::hypot(e.u - c.u, e.v - c.v);
        bounds.Add({c.u - r, c.v - r});
        bounds.Add({c.u + r, c.v + r});
    } else if (shape == "arc" && start && mid && end) {
        AddArc(place.Of(Point(*start)), place.Of(Point(*mid)), place.Of(Point(*end)), bounds);
    } else if (shape == "rect" && start && end) {
        const auto a = Point(*start);
        const auto b = Point(*end);
        for (const auto& corner : {a, kernel::Vec2{a.u, b.v}, b, kernel::Vec2{b.u, a.v}}) {
            bounds.Add(place.Of(corner));
        }
    } else if (start && end) {
        bounds.Add(place.Of(Point(*start)));
        bounds.Add(place.Of(Point(*end)));
    } else if (const auto* points = item.Find("pts")) {
        for (const auto& p : points->items) {
            if (p.Kind() == "xy") {
                bounds.Add(place.Of(Point(p)));
            }
        }
    }
}

/// The reference or value of a footprint. Its place in the file changed with KiCad 8.
std::string Text(const Item& footprint, std::string_view name, std::string_view oldName) {
    for (const auto& item : footprint.items) {
        if ((item.Kind() == "property" && item.Word(1) == name) ||
            (item.Kind() == "fp_text" && item.Word(1) == oldName)) {
            return Unescape(item.Word(2));
        }
    }
    return {};
}

/// Jumpers ("JP") are set by hand and take no wires.
bool IsConnector(const Component& c) {
    const std::string_view package = c.package;
    if (package.starts_with("Connector") || package.starts_with("TerminalBlock")) {
        return true;
    }
    const auto digits = c.reference.find_first_of("0123456789");
    const std::string_view letters = std::string_view(c.reference).substr(0, digits);
    return letters == "J" || letters == "P" || letters == "CN" || letters == "CON";
}

/// Reads one footprint. Positions are still those on the KiCad sheet.
Component ReadFootprint(const Item& item, const Place& place) {
    Component out;
    out.package = Unescape(item.Word(1));
    out.reference = Text(item, "Reference", "reference");
    out.value = Text(item, "Value", "value");
    const auto* layer = item.Find("layer");
    out.onBottom = layer && layer->Word(1) == "B.Cu";
    out.position = {place.at.u, place.at.v, 0.0};
    for (const auto& pad : item.items) {
        // A pad without a number holds the part to the board and carries no signal.
        if (pad.Kind() != "pad" || pad.Word(1).empty()) {
            continue;
        }
        const auto* at = pad.Find("at");
        const auto where = place.Of(at ? Point(*at) : kernel::Vec2{});
        Pin pin;
        pin.number = Unescape(pad.Word(1));
        pin.position = {where.u, where.v, 0.0};
        if (const auto* net = pad.Find("net")) {
            // Older versions write a number before the name.
            pin.net = Unescape(net->items.back().word);
        }
        if (const auto* name = pad.Find("pinfunction")) {
            pin.name = Unescape(name->Word(1));
        }
        out.pins.push_back(std::move(pin));
    }
    out.isConnector = !out.pins.empty() && IsConnector(out);
    return out;
}

/// With the values of the text variables in it, such as "${LIBRARY}/part.step". A value can use others.
std::string FilledIn(std::string text, const std::map<std::string, std::string>& variables) {
    for (int round = 0; round < 10 && text.size() < 10000; ++round) {
        const auto from = text.find("${");
        const auto to = from == std::string::npos ? from : text.find('}', from);
        const auto known = to == std::string::npos ? variables.end() : variables.find(text.substr(from + 2, to - from - 2));
        if (known == variables.end()) {
            break;
        }
        text.replace(from, to - from + 1, known->second);
    }
    return text;
}

} // namespace

kernel::Result<KicadBoard> ParseKicadBoard(std::string_view text) {
    using Res = kernel::Result<KicadBoard>;
    const auto file = ParseText(text);
    const Item* board = file ? file->Find("kicad_pcb") : nullptr;
    if (!board) {
        return Res::Failure("The file is not a complete KiCad board");
    }
    KicadBoard out;
    out.device.thickness = 1.6;
    if (const auto* general = board->Find("general")) {
        if (const auto* thickness = general->Find("thickness")) {
            out.device.thickness = thickness->Number(1, out.device.thickness);
        }
    }

    std::map<std::string, std::string> variables;
    for (const auto& item : board->items) {
        if (item.Kind() == "property") {
            variables.insert_or_assign(Unescape(item.Word(1)), Unescape(item.Word(2)));
        }
    }

    Bounds bounds;
    for (const auto& item : board->items) {
        if (item.Kind() != "footprint" && item.Kind() != "module") {
            AddOutline(item, {}, bounds);
            continue;
        }
        Place place;
        if (const auto* at = item.Find("at")) {
            place = {Point(*at), at->Number(3)};
        }
        for (const auto& part : item.items) {
            AddOutline(part, place, bounds);
            if (part.Kind() == "model") {
                out.models.push_back(FilledIn(Unescape(part.Word(1)), variables));
            }
        }
        out.device.components.push_back(ReadFootprint(item, place));
    }
    if (bounds.Empty()) {
        return Res::Failure("The KiCad board has no outline. Draw it on the Edge.Cuts layer first");
    }

    out.origin = bounds.Middle();
    out.device.size = bounds.Size();
    const auto toDevice = [&out](kernel::Vec3& p, bool onBottom) {
        p = {p.x - out.origin.u, out.origin.v - p.y, onBottom ? 0.0 : out.device.thickness};
    };
    for (auto& component : out.device.components) {
        toDevice(component.position, component.onBottom);
        for (auto& pin : component.pins) {
            toDevice(pin.position, component.onBottom);
        }
    }
    return Res::Success(std::move(out));
}

kernel::Result<KicadBoard> ReadKicadBoard(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return kernel::Result<KicadBoard>::Failure("The KiCad board could not be read");
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto out = ParseKicadBoard(text);
    const auto own = package::ServerOf(process::PathToUtf8(path));
    for (const auto& model : out.value.models) {
        if (const auto server = package::ServerOf(model); !server.empty() && server != own) {
            return kernel::Result<KicadBoard>::Failure("Some 3D models of the board are on another computer (" + server +
                                                       "). Copy them next to the board and choose them there in KiCad");
        }
    }
    if (out) {
        out.value.device.name = process::PathToUtf8(path.stem());
    }
    return out;
}

} // namespace spark3d::electronics
