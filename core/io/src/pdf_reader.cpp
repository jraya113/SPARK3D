// Reads the lines and curves of a page of a PDF file. The file can come from anywhere, so nothing in it is trusted.
#include "spark3d/io/io_pipeline.hpp"

#include "flat_curves.hpp"
#include "text_parsing.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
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

constexpr std::size_t kLargestFile = 512U << 20U;
constexpr std::size_t kLargestStream = 128U << 20U; // After unpacking
constexpr std::size_t kMostUnpacked = 512U << 20U;  // Of the whole file
constexpr double kMostObjects = 1.0e9;                // The highest number of an object
constexpr std::size_t kMostCurves = 200000;
constexpr int kDeepest = 32; // Of lists in lists, of groups of pages, and of drawings in drawings

struct Value {
    enum class Kind { Nothing, Number, Name, Text, List, Dictionary, Reference, Word };
    Kind kind = Kind::Nothing;
    double number = 0.0; // Also the number of the object that a reference means
    std::string text;    // Without the slash of a name
    std::vector<Value> list;
    std::map<std::string, Value, std::less<>> entries;

    [[nodiscard]] bool Is(Kind wanted) const { return kind == wanted; }
};
using Kind = Value::Kind;

const Value kNothing{};

bool IsBlank(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool IsBreak(char c) {
    return IsBlank(c) || c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}
bool IsDigit(char c) { return c >= '0' && c <= '9'; }

int HexOf(char c) {
    return IsDigit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/// Takes PDF text apart.
class Scanner {
public:
    explicit Scanner(std::string_view text, std::size_t at = 0) : text_(text), at_(at) {}

    [[nodiscard]] std::size_t At() const { return at_; }
    void MoveTo(std::size_t at) { at_ = std::min(at, text_.size()); }

    void SkipBlanks() {
        while (at_ < text_.size()) {
            if (text_[at_] == '%') {
                at_ = std::min(text_.find_first_of("\r\n", at_), text_.size());
            } else if (IsBlank(text_[at_])) {
                ++at_;
            } else {
                return;
            }
        }
    }

    [[nodiscard]] bool AtEnd() {
        SkipBlanks();
        return at_ >= text_.size();
    }

    /// The next thing. An operator is a Word. With `references`, "5 0 R" is one thing.
    Value Next(bool references, int depth = 0) {
        SkipBlanks();
        Value out;
        if (at_ >= text_.size() || depth > kDeepest) {
            at_ = text_.size();
            return out;
        }
        const char c = text_[at_];
        if (c == '/') {
            ++at_;
            out.kind = Kind::Name;
            out.text = NameHere();
        } else if (c == '(') {
            out.kind = Kind::Text;
            out.text = TextHere();
        } else if (text_.substr(at_, 2) == "<<") {
            at_ += 2;
            out.kind = Kind::Dictionary;
            while (!AtEnd()) {
                if (text_.substr(at_, 2) == ">>") {
                    at_ += 2;
                    break;
                }
                const Value key = Next(references, depth + 1);
                if (!key.Is(Kind::Name)) {
                    continue; // Damaged, so look for the next name
                }
                out.entries.insert_or_assign(key.text, Next(references, depth + 1));
            }
        } else if (c == '<') {
            ++at_;
            out.kind = Kind::Text;
            int high = -1;
            for (; at_ < text_.size() && text_[at_] != '>'; ++at_) {
                if (const int digit = HexOf(text_[at_]); digit >= 0) {
                    if (high < 0) {
                        high = digit;
                    } else {
                        out.text += static_cast<char>(16 * high + digit);
                        high = -1;
                    }
                }
            }
            MoveTo(at_ + 1); // The end can be missing.
        } else if (c == '[') {
            ++at_;
            out.kind = Kind::List;
            while (!AtEnd()) {
                if (text_[at_] == ']') {
                    ++at_;
                    break;
                }
                out.list.push_back(Next(references, depth + 1));
            }
        } else if (IsBreak(c)) {
            ++at_; // A bracket that belongs to nothing
            out.kind = Kind::Word;
        } else {
            const auto start = at_;
            while (at_ < text_.size() && !IsBreak(text_[at_])) {
                ++at_;
            }
            const auto word = text_.substr(start, at_ - start);
            if (const auto number = NumberOf(word)) {
                out.kind = Kind::Number;
                out.number = *number;
                if (references && IsDigit(word[0])) {
                    TryReference(out);
                }
            } else {
                out.kind = Kind::Word;
                out.text = word;
            }
        }
        return out;
    }

private:
    static std::optional<double> NumberOf(std::string_view word) {
        if (word.empty() || (!IsDigit(word[0]) && word[0] != '.' && word[0] != '-' && word[0] != '+')) {
            return std::nullopt;
        }
        std::string plain(word); // Numbers such as ".5" and "5." are allowed here.
        if (plain[0] == '+') {
            plain.erase(0, 1);
        }
        if (const auto dot = plain.find('.'); dot != std::string::npos) {
            if (dot + 1 == plain.size()) {
                plain.pop_back();
            } else if (dot == 0 || !IsDigit(plain[dot - 1])) {
                plain.insert(dot, 1, '0');
            }
        }
        return detail::ParseDouble(plain);
    }

    void TryReference(Value& number) {
        const auto back = at_;
        std::size_t at = at_;
        while (at < text_.size() && IsBlank(text_[at])) {
            ++at;
        }
        const auto digits = at;
        while (at < text_.size() && IsDigit(text_[at])) {
            ++at;
        }
        const auto end = at;
        while (at < text_.size() && IsBlank(text_[at])) {
            ++at;
        }
        if (end > digits && at > end && at < text_.size() && text_[at] == 'R' && (at + 1 == text_.size() || IsBreak(text_[at + 1]))) {
            number.kind = Kind::Reference;
            at_ = at + 1;
        } else {
            at_ = back;
        }
    }

    std::string NameHere() {
        std::string out;
        for (; at_ < text_.size() && !IsBreak(text_[at_]); ++at_) {
            if (text_[at_] == '#' && at_ + 2 < text_.size() && HexOf(text_[at_ + 1]) >= 0 && HexOf(text_[at_ + 2]) >= 0) {
                out += static_cast<char>(16 * HexOf(text_[at_ + 1]) + HexOf(text_[at_ + 2]));
                at_ += 2;
            } else {
                out += text_[at_];
            }
        }
        return out;
    }

    std::string TextHere() {
        std::string out;
        int open = 0;
        for (; at_ < text_.size(); ++at_) {
            const char c = text_[at_];
            if (c == '\\' && at_ + 1 < text_.size()) {
                out += text_[++at_]; // Good enough for names of layers
                continue;
            }
            open += c == '(' ? 1 : c == ')' ? -1 : 0;
            if (open == 0) {
                ++at_;
                break;
            }
            if (c != '(' || open > 1) {
                out += c;
            }
        }
        return out;
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

struct Object {
    Value value;
    std::string_view packed; // The stream behind it, as it is in the file
    bool hasStream = false;
};

std::optional<std::string> Inflated(std::string_view packed) {
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) {
        return std::nullopt;
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.data())); // zlib only reads it.
    stream.avail_in = static_cast<uInt>(packed.size());
    std::string out;
    std::array<char, 65536> piece{};
    int state = Z_OK;
    while (state == Z_OK && out.size() <= kLargestStream) {
        stream.next_out = reinterpret_cast<Bytef*>(piece.data());
        stream.avail_out = static_cast<uInt>(piece.size());
        state = inflate(&stream, Z_NO_FLUSH);
        out.append(piece.data(), piece.size() - stream.avail_out);
    }
    inflateEnd(&stream);
    // Some programs leave out the end, and what came before it is still good.
    return out.size() > kLargestStream || (state != Z_STREAM_END && out.empty()) ? std::nullopt : std::optional(std::move(out));
}

std::string FromHex(std::string_view text) {
    std::string out;
    int high = -1;
    for (const char c : text) {
        if (c == '>') {
            break;
        }
        if (const int digit = HexOf(c); digit >= 0) {
            if (high < 0) {
                high = digit;
            } else {
                out += static_cast<char>(16 * high + digit);
                high = -1;
            }
        }
    }
    return out;
}

std::string FromAscii85(std::string_view text) {
    std::string out;
    std::array<std::uint32_t, 5> group{};
    std::size_t count = 0;
    const auto flush = [&](std::size_t bytes) {
        std::uint32_t all = 0;
        for (const auto digit : group) {
            all = all * 85U + digit;
        }
        for (std::size_t i = 0; i < bytes; ++i) {
            out += static_cast<char>((all >> (24U - 8U * i)) & 0xFFU);
        }
        count = 0;
    };
    for (const char c : text) {
        if (c == '~') {
            break;
        }
        if (c == 'z' && count == 0) {
            out.append(4, '\0');
        } else if (c >= '!' && c <= 'u') {
            group[count++] = static_cast<std::uint32_t>(c - '!');
            if (count == 5) {
                flush(4);
            }
        }
    }
    if (count > 1) {
        const auto bytes = count - 1;
        std::fill(group.begin() + static_cast<std::ptrdiff_t>(count), group.end(), 84U);
        flush(bytes);
    }
    return out;
}

/// All objects of a file. It is searched from front to back, so a damaged table of contents does not matter.
class File {
public:
    /// Empty when the file can be used.
    std::string Read(std::string text) {
        text_ = std::move(text);
        if (text_.substr(0, 1024).find("%PDF-") == std::string::npos) {
            return "The file is not a PDF file";
        }
        FindObjects();
        if (isProtected_) {
            return "The PDF file is protected with a password";
        }
        UnpackObjects();
        CollectPages();
        return pages_.empty() ? "The PDF file has no pages that can be read" : std::string();
    }

    /// The object with this number. A damaged file can name one that no int can hold.
    [[nodiscard]] std::map<int, Object>::const_iterator ObjectAt(double number) const {
        return number >= 0.0 && number <= kMostObjects ? objects_.find(static_cast<int>(number)) : objects_.end();
    }

    /// What it means, through any references.
    [[nodiscard]] const Value& Meaning(const Value& value) const {
        const Value* out = &value;
        for (int i = 0; out->Is(Kind::Reference); ++i) {
            const auto found = ObjectAt(out->number);
            if (found == objects_.end() || i > kDeepest) {
                return kNothing;
            }
            out = &found->second.value;
        }
        return *out;
    }

    [[nodiscard]] const Value& Entry(const Value& of, std::string_view name) const {
        const Value& dictionary = Meaning(of);
        const auto found = dictionary.entries.find(name);
        return found == dictionary.entries.end() ? kNothing : Meaning(found->second);
    }

    /// The unpacked stream that a reference means, or nothing.
    std::optional<std::string> Stream(const Value& reference) {
        if (!reference.Is(Kind::Reference)) {
            return std::nullopt;
        }
        const auto found = ObjectAt(reference.number);
        return found == objects_.end() ? std::nullopt : Unpacked(found->second);
    }

    /// With what they take over from the group that they are in.
    [[nodiscard]] const std::vector<Value>& Pages() const { return pages_; }

private:
    void FindObjects() {
        const std::string_view all(text_);
        std::size_t at = 0;
        while ((at = all.find("obj", at)) != std::string_view::npos) {
            const auto number = NumberBefore(at);
            at += 3;
            if (!number) {
                continue;
            }
            Scanner scanner(all, at);
            Object object;
            object.value = scanner.Next(true);
            scanner.SkipBlanks();
            at = std::max(at, scanner.At());
            if (object.value.Is(Kind::Dictionary) && all.substr(at, 6) == "stream") {
                at += 6;
                at += all.substr(at, 2) == "\r\n" ? 2 : all.substr(at, 1) == "\n" || all.substr(at, 1) == "\r" ? 1 : 0;
                const auto length = object.value.entries.find("Length");
                auto end = std::string_view::npos;
                if (length != object.value.entries.end() && length->second.Is(Kind::Number) && length->second.number >= 0.0 &&
                    length->second.number < static_cast<double>(all.size() - at)) {
                    const auto told = at + static_cast<std::size_t>(length->second.number);
                    if (const auto word = all.find("endstream", told); word != std::string_view::npos && word - told < 4) {
                        end = told;
                    }
                }
                end = end == std::string_view::npos ? std::min(all.find("endstream", at), all.size()) : end;
                object.packed = all.substr(at, end - at);
                object.hasStream = true;
                at = end;
            }
            isProtected_ = isProtected_ || object.value.entries.contains("Encrypt");
            objects_.insert_or_assign(*number, std::move(object)); // The last one counts.
        }
        for (std::size_t trailer = 0; (trailer = all.find("trailer", trailer)) != std::string_view::npos;) {
            Scanner scanner(all, trailer + 7);
            const auto value = scanner.Next(true);
            isProtected_ = isProtected_ || value.entries.contains("Encrypt");
            if (const auto root = value.entries.find("Root"); root != value.entries.end()) {
                root_ = root->second;
            }
            trailer = std::max(trailer + 7, scanner.At());
        }
    }

    /// The number of the object whose "obj" is here
    [[nodiscard]] std::optional<int> NumberBefore(std::size_t at) const {
        const auto digitsBefore = [&](std::size_t& end) {
            while (end > 0 && IsBlank(text_[end - 1])) {
                --end;
            }
            auto start = end;
            while (start > 0 && IsDigit(text_[start - 1])) {
                --start;
            }
            const auto digits = std::string_view(text_).substr(start, end - start);
            end = start;
            return detail::ParseInt<int>(digits);
        };
        if (!digitsBefore(at)) {
            return std::nullopt;
        }
        return digitsBefore(at);
    }

    std::optional<std::string> Unpacked(const Object& object) {
        if (!object.hasStream) {
            return std::nullopt;
        }
        std::string out(object.packed);
        const Value& filter = Entry(object.value, "Filter");
        std::vector<std::string> names;
        if (filter.Is(Kind::Name)) {
            names.push_back(filter.text);
        }
        for (const auto& each : filter.list) {
            names.push_back(Meaning(each).text);
        }
        for (const auto& name : names) {
            if (name == "FlateDecode" || name == "Fl") {
                auto bytes = Inflated(out);
                if (!bytes) {
                    return std::nullopt;
                }
                out = std::move(*bytes);
            } else if (name == "ASCIIHexDecode" || name == "AHx") {
                out = FromHex(out);
            } else if (name == "ASCII85Decode" || name == "A85") {
                out = FromAscii85(out);
            } else {
                return std::nullopt;
            }
        }
        const Value& how = Entry(object.value, "DecodeParms");
        if (Entry(how.list.empty() ? how : how.list.back(), "Predictor").number > 1.0) {
            return std::nullopt; // Only pictures and tables have this.
        }
        unpacked_ += out.size();
        return unpacked_ > kMostUnpacked ? std::nullopt : std::optional(std::move(out));
    }

    /// Newer files keep most objects in packed streams.
    void UnpackObjects() {
        std::vector<int> stores;
        for (const auto& [number, object] : objects_) {
            if (object.hasStream && Entry(object.value, "Type").text == "ObjStm") {
                stores.push_back(number);
            }
            if (Entry(object.value, "Type").text == "XRef" && object.value.entries.contains("Root")) {
                root_ = object.value.entries.at("Root");
            }
        }
        for (const int store : stores) {
            const Object object = objects_.at(store);
            const auto text = Unpacked(object);
            const double count = Entry(object.value, "N").number;
            const double first = Entry(object.value, "First").number;
            if (!text || !(count >= 0.0) || !(first >= 0.0) || first > static_cast<double>(text->size())) {
                continue;
            }
            Scanner index(*text);
            for (int i = 0; i < static_cast<int>(std::min(count, 1.0e6)) && !index.AtEnd(); ++i) {
                const Value number = index.Next(false);
                const Value place = index.Next(false);
                if (!number.Is(Kind::Number) || !place.Is(Kind::Number) || std::abs(number.number) > kMostObjects || place.number < 0.0 ||
                    place.number > static_cast<double>(text->size())) {
                    break;
                }
                Scanner scanner(*text, static_cast<std::size_t>(first + place.number));
                if (first + place.number < static_cast<double>(text->size())) {
                    objects_.try_emplace(static_cast<int>(number.number), Object{scanner.Next(true), {}, false});
                }
            }
        }
    }

    void CollectPages() {
        const Value* root = &Entry(root_, "Pages");
        if (!root->Is(Kind::Dictionary)) {
            for (const auto& [number, object] : objects_) {
                if (Entry(object.value, "Type").text == "Catalog") {
                    root = &Entry(object.value, "Pages");
                }
            }
        }
        std::set<const Value*> seen;
        AddPages(*root, {}, seen, 0);
        if (pages_.empty()) { // The groups are damaged, but the pages may be there.
            for (const auto& [number, object] : objects_) {
                if (Entry(object.value, "Type").text == "Page") {
                    pages_.push_back(object.value);
                }
            }
        }
    }

    void AddPages(const Value& node, Value inherited, std::set<const Value*>& seen, int depth) {
        if (!node.Is(Kind::Dictionary) || depth > kDeepest || pages_.size() > 10000 || !seen.insert(&node).second) {
            return;
        }
        for (const char* name : {"Resources", "MediaBox", "Rotate"}) {
            if (const auto found = node.entries.find(name); found != node.entries.end()) {
                inherited.entries.insert_or_assign(name, found->second);
            }
        }
        const Value& kids = Entry(node, "Kids");
        if (kids.Is(Kind::List)) {
            for (const auto& kid : kids.list) {
                AddPages(Meaning(kid), inherited, seen, depth + 1);
            }
            return;
        }
        Value page = node;
        page.entries.merge(inherited.entries);
        pages_.push_back(std::move(page));
    }

    std::string text_;
    std::map<int, Object> objects_;
    Value root_;
    std::vector<Value> pages_;
    std::size_t unpacked_ = 0;
    bool isProtected_ = false;
};

double Distance(const Vec2& a, const Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v); }

/// A piece of a circle, which PDF files can only write as a free curve.
struct Round {
    Vec2 center;
    double radius = 0.0;
    double from = 0.0;
    double sweep = 0.0; // Counterclockwise when it is positive, in radians
};

std::optional<Round> RoundOf(const std::array<Vec2, 4>& p) {
    const Vec2 a{p[1].u - p[0].u, p[1].v - p[0].v};
    const Vec2 b{p[3].u - p[2].u, p[3].v - p[2].v};
    const double cross = a.u * b.v - a.v * b.u;
    const double chord = Distance(p[0], p[3]);
    if (chord < 1.0e-9 || std::abs(cross) < 1.0e-4 * std::hypot(a.u, a.v) * std::hypot(b.u, b.v)) {
        return std::nullopt;
    }
    // The center lies across both ends.
    const double t = ((p[3].u - p[0].u) * b.u + (p[3].v - p[0].v) * b.v) / -cross;
    const Vec2 center{p[0].u + a.v * t, p[0].v - a.u * t};
    const double radius = Distance(center, p[0]);
    if (!std::isfinite(radius) || radius > 1.0e4 * chord) {
        return std::nullopt;
    }
    for (int i = 1; i <= 8; ++i) {
        const double s = i / 8.0;
        const double r = 1.0 - s;
        const std::array<double, 4> w{r * r * r, 3 * r * r * s, 3 * r * s * s, s * s * s};
        Vec2 at;
        for (std::size_t k = 0; k < 4; ++k) {
            at = {at.u + w[k] * p[k].u, at.v + w[k] * p[k].v};
        }
        if (std::abs(Distance(center, at) - radius) > 6.0e-4 * radius) {
            return std::nullopt;
        }
    }
    Round out{center, radius, std::atan2(p[0].v - center.v, p[0].u - center.u), 0.0};
    out.sweep = std::remainder(std::atan2(p[3].v - center.v, p[3].u - center.u) - out.from, 2.0 * std::numbers::pi);
    return (out.sweep > 0.0) == (cross > 0.0) ? std::optional(out) : std::nullopt;
}

struct Piece {
    std::vector<Vec2> points; // 2 for a line, 4 for a free curve
};

/// Goes through the drawing instructions of a page.
class Drawer {
public:
    Drawer(File& file, Sketch2DData& out) : file_(file), out_(out) {}

    /// Empty when all went well.
    std::string Draw(const std::string& content, const Value& resources, const FlatMove& move, int depth, const std::string& layer) {
        struct State {
            FlatMove move;
            bool paintsWhite = false;
        };
        std::vector<State> saved;
        State now{move, false};
        std::vector<std::string> layers{layer};
        std::vector<Value> operands;
        Scanner scanner(content);
        while (!scanner.AtEnd()) {
            Value next = scanner.Next(false);
            if (!next.Is(Kind::Word)) {
                if (operands.size() < 256) {
                    operands.push_back(std::move(next));
                }
                continue;
            }
            const std::string& op = next.text;
            const auto n = [&](std::size_t i) { return i < operands.size() ? operands[i].number : 0.0; };
            const auto at = [&](std::size_t i) { return now.move(Vec2{n(i), n(i + 1)}); };
            const std::size_t count = operands.size();
            if (op == "q" && saved.size() < 1000) {
                saved.push_back(now);
            } else if (op == "Q" && !saved.empty()) {
                now = saved.back();
                saved.pop_back();
            } else if (op == "cm" && count == 6) {
                now.move = now.move.After({n(0), n(1), n(2), n(3), n(4), n(5)});
            } else if (op == "m" && count == 2) {
                start_ = pen_ = at(0);
            } else if (op == "l" && count == 2) {
                LineTo(at(0));
            } else if (op == "c" && count == 6) {
                CurveTo(at(0), at(2), at(4));
            } else if (op == "v" && count == 4) {
                CurveTo(pen_, at(0), at(2));
            } else if (op == "y" && count == 4) {
                CurveTo(at(0), at(2), at(2));
            } else if (op == "h") {
                LineTo(start_);
                Break();
            } else if (op == "re" && count == 4) {
                Break();
                const Vec2 corner{n(0), n(1)};
                start_ = pen_ = now.move(corner);
                LineTo(now.move({corner.u + n(2), corner.v}));
                LineTo(now.move({corner.u + n(2), corner.v + n(3)}));
                LineTo(now.move({corner.u, corner.v + n(3)}));
                LineTo(start_);
                Break();
            } else if (op == "S" || op == "B" || op == "B*") {
                Paint(layers.back());
            } else if (op == "s" || op == "b" || op == "b*") {
                LineTo(start_);
                Paint(layers.back());
            } else if (op == "f" || op == "F" || op == "f*") {
                LineTo(start_);
                now.paintsWhite ? path_.clear() : Paint(layers.back()); // White areas only cover something.
            } else if (op == "n") {
                path_.clear();
            } else if (op == "g") {
                now.paintsWhite = n(0) >= 1.0;
            } else if (op == "rg" || ((op == "sc" || op == "scn") && count == 3)) {
                now.paintsWhite = n(0) >= 1.0 && n(1) >= 1.0 && n(2) >= 1.0;
            } else if (op == "k" || ((op == "sc" || op == "scn") && count == 4)) {
                now.paintsWhite = n(0) + n(1) + n(2) + n(3) <= 0.0;
            } else if (op == "sc" || op == "scn") {
                now.paintsWhite = count == 1 && operands[0].Is(Kind::Number) && n(0) >= 1.0;
            } else if (op == "cs") {
                now.paintsWhite = false;
            } else if (op == "BMC" || op == "BDC") {
                std::string name = layers.back();
                if (op == "BDC" && count == 2 && operands[0].text == "OC") {
                    const Value& group = file_.Entry(file_.Entry(resources, "Properties"), operands[1].text);
                    name = Plain(file_.Entry(group, "Name").text);
                }
                if (layers.size() < 1000) {
                    layers.push_back(name);
                }
            } else if (op == "EMC" && layers.size() > 1) {
                layers.pop_back();
            } else if (op == "Do" && count == 1) {
                if (auto error = Place(operands[0].text, resources, now.move, depth, layers.back()); !error.empty()) {
                    return error;
                }
            } else if (op == "BI") {
                ++out_.skipped["IMAGE"];
                SkipImage(content, scanner);
            } else if (op == "Tj" || op == "TJ" || op == "'" || op == "\"") {
                ++out_.skipped["TEXT"];
            }
            operands.clear();
            if (out_.curves.size() + out_.segments.size() + path_.size() > kMostCurves) {
                return "The page has too many lines for a sketch";
            }
        }
        return {};
    }

private:
    std::string Place(const std::string& name, const Value& resources, const FlatMove& move, int depth, const std::string& layer) {
        const Value& all = file_.Entry(resources, "XObject");
        const auto found = all.entries.find(name);
        if (found == all.entries.end()) {
            return {};
        }
        const Value& what = file_.Meaning(found->second);
        if (file_.Entry(what, "Subtype").text != "Form") {
            ++out_.skipped["IMAGE"];
            return {};
        }
        if (depth > 12 || ++placed_ > 20000) {
            return "The drawings in the PDF file contain each other too often";
        }
        const auto content = file_.Stream(found->second);
        if (!content) {
            return {};
        }
        FlatMove own;
        if (const Value& m = file_.Entry(what, "Matrix"); m.list.size() == 6) {
            own = {m.list[0].number, m.list[1].number, m.list[2].number, m.list[3].number, m.list[4].number, m.list[5].number};
        }
        const Value& its = file_.Entry(what, "Resources");
        const auto before = std::exchange(path_, {});
        const auto error = Draw(*content, its.Is(Kind::Dictionary) ? its : resources, move.After(own), depth + 1, layer);
        path_ = before;
        return error;
    }

    static void SkipImage(const std::string& content, Scanner& scanner) {
        for (auto at = content.find("EI", scanner.At()); at != std::string::npos; at = content.find("EI", at + 2)) {
            if (at > 0 && IsBlank(content[at - 1]) && (at + 2 >= content.size() || IsBlank(content[at + 2]))) {
                scanner.MoveTo(at + 2);
                return;
            }
        }
        scanner.MoveTo(content.size());
    }

    /// A name without the marks of UTF-16, and without what is no plain letter there.
    static std::string Plain(const std::string& text) {
        if (!text.starts_with("\xFE\xFF")) {
            std::string out;
            std::copy_if(text.begin(), text.end(), std::back_inserter(out), [](char c) { return c >= ' ' && c <= '~'; });
            return out;
        }
        std::string out;
        for (std::size_t i = 2; i + 1 < text.size(); i += 2) {
            out += text[i] == '\0' && text[i + 1] >= ' ' ? text[i + 1] : '?';
        }
        return out;
    }

    void Break() { path_.push_back({}); }

    void LineTo(const Vec2& to) {
        if (Distance(pen_, to) > 1.0e-7) {
            path_.push_back({{pen_, to}});
        }
        pen_ = to;
    }

    void CurveTo(const Vec2& a, const Vec2& b, const Vec2& to) {
        path_.push_back({{pen_, a, b, to}});
        pen_ = to;
    }

    void Paint(const std::string& layer) {
        std::optional<Round> round;
        const auto finish = [&]() {
            if (!round) {
                return;
            }
            const auto at = [&](double angle) {
                return Vec2{round->center.u + round->radius * std::cos(angle), round->center.v + round->radius * std::sin(angle)};
            };
            if (std::abs(round->sweep) > 2.0 * std::numbers::pi - 1.0e-3) {
                out_.curves.push_back({{SketchCurveKind::Circle, {round->center}, round->radius}, layer});
            } else {
                const Vec2 from = at(round->from);
                const Vec2 to = at(round->from + round->sweep);
                out_.curves.push_back({{SketchCurveKind::Arc, {round->center, round->sweep > 0.0 ? from : to, round->sweep > 0.0 ? to : from}, 0.0}, layer});
            }
            round.reset();
        };
        for (const auto& piece : path_) {
            const bool isFinite = std::all_of(piece.points.begin(), piece.points.end(),
                                              [](const Vec2& p) { return std::abs(p.u) < 1.0e9 && std::abs(p.v) < 1.0e9; });
            if (piece.points.size() != 4 || !isFinite) {
                finish();
                if (piece.points.size() == 2 && isFinite) {
                    out_.segments.push_back({piece.points[0], piece.points[1], layer});
                }
                continue;
            }
            const std::array<Vec2, 4> p{piece.points[0], piece.points[1], piece.points[2], piece.points[3]};
            if (const auto next = RoundOf(p)) {
                const double near = 1.0e-3 * next->radius;
                if (round && Distance(round->center, next->center) < near && std::abs(round->radius - next->radius) < near &&
                    (round->sweep > 0.0) == (next->sweep > 0.0) &&
                    std::abs(std::remainder(round->from + round->sweep - next->from, 2.0 * std::numbers::pi)) < 1.0e-3 &&
                    std::abs(round->sweep) < 2.0 * std::numbers::pi - 1.0e-3) {
                    round->sweep += next->sweep;
                } else {
                    finish();
                    round = next;
                }
                continue;
            }
            finish();
            if (const auto length = Distance(p[0], p[1]) + Distance(p[1], p[2]) + Distance(p[2], p[3]); length > 1.0e-7) {
                if (length - Distance(p[0], p[3]) < 1.0e-6 * length) {
                    out_.segments.push_back({p[0], p[3], layer});
                } else {
                    out_.curves.push_back({detail::Sound({SketchCurveKind::ControlSpline, piece.points, 0.0}), layer});
                }
            }
        }
        finish();
        path_.clear();
    }

    File& file_;
    Sketch2DData& out_;
    std::vector<Piece> path_; // In the coordinates of the page. One without points ends a line of pieces
    Vec2 start_{};
    Vec2 pen_{};
    int placed_ = 0;
};

kernel::Result<std::unique_ptr<File>> Open(const std::filesystem::path& path) {
    using Out = kernel::Result<std::unique_ptr<File>>;
    std::error_code failed;
    if (!std::filesystem::is_regular_file(path, failed) || std::filesystem::file_size(path, failed) > kLargestFile || failed) {
        return Out::Failure("The PDF file cannot be read");
    }
    std::ifstream in(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto file = std::make_unique<File>();
    if (auto error = file->Read(std::move(text)); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    return Out::Success(std::move(file));
}

} // namespace

kernel::Result<int> IoPipeline::CountPdfPages(const std::filesystem::path& path) {
    const auto file = Open(path);
    return file ? kernel::Result<int>::Success(static_cast<int>(file.value->Pages().size())) : kernel::Result<int>::Failure(file.error);
}

kernel::Result<Sketch2DData> IoPipeline::ImportPdf(const std::filesystem::path& path, int page) {
    using Out = kernel::Result<Sketch2DData>;
    auto opened = Open(path);
    if (!opened) {
        return Out::Failure(opened.error);
    }
    File& file = *opened.value;
    if (page < 1 || page > static_cast<int>(file.Pages().size())) {
        return Out::Failure("The PDF file has no page " + std::to_string(page));
    }
    const Value& sheet = file.Pages()[static_cast<std::size_t>(page - 1)];
    std::string content;
    const auto contents = sheet.entries.find("Contents");
    if (contents != sheet.entries.end()) {
        const Value& what = file.Meaning(contents->second);
        const std::vector<Value> parts = what.Is(Kind::List) ? what.list : std::vector<Value>{contents->second};
        for (const auto& part : parts) {
            const auto text = file.Stream(part);
            if (!text) {
                return Out::Failure("The page is packed in a way that cannot be read");
            }
            content += *text + "\n";
        }
    }
    Sketch2DData out;
    const Value& unit = file.Entry(sheet, "UserUnit");
    out.millimetersPerUnit = 25.4 / 72.0 * (unit.number > 0.0 && unit.number < 1.0e6 ? unit.number : 1.0);
    const double turn = -std::remainder(file.Entry(sheet, "Rotate").number, 360.0) * std::numbers::pi / 180.0;
    const FlatMove upright{std::round(std::cos(turn)), std::round(std::sin(turn)), -std::round(std::sin(turn)), std::round(std::cos(turn)), 0.0, 0.0};
    Drawer drawer(file, out);
    if (auto error = drawer.Draw(content, file.Entry(sheet, "Resources"), upright, 0, {}); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::io
