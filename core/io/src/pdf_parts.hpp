#pragma once

#include "flat_curves.hpp"
#include "spark3d/io/io_pipeline.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Private to core/io: reads the lines of a PDF page.
namespace spark3d::io::pdf {

using detail::FlatMove;
using kernel::Vec2;

inline constexpr double kMostObjects = 1.0e9;                // The highest number of an object

struct Value {
    enum class Kind { Nothing,
                      Number,
                      Name,
                      Text,
                      List,
                      Dictionary,
                      Reference,
                      Word };
    Kind kind = Kind::Nothing;
    double number = 0.0; // Also the number of the object that a reference means
    std::string text;    // Without the slash of a name
    std::vector<Value> list;
    std::map<std::string, Value, std::less<>> entries;

    [[nodiscard]] bool Is(Kind wanted) const { return kind == wanted; }
};

using Kind = Value::Kind;

inline bool IsBlank(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }

/// Takes PDF text apart.
class Scanner {
public:
    explicit Scanner(std::string_view text, std::size_t at = 0) : text_(text), at_(at) {}

    [[nodiscard]] std::size_t At() const { return at_; }
    void MoveTo(std::size_t at) { at_ = std::min(at, text_.size()); }

    void SkipBlanks();

    [[nodiscard]] bool AtEnd();

    /// The next thing. An operator is a Word. With `references`, "5 0 R" is one thing.
    Value Next(bool references, int depth = 0);

private:
    static std::optional<double> NumberOf(std::string_view word);

    void TryReference(Value& number);

    std::string NameHere();

    std::string TextHere();

    std::string_view text_;
    std::size_t at_ = 0;
};

struct Object {
    Value value;
    std::string_view packed; // The stream behind it, as it is in the file
    bool hasStream = false;
};

/// All objects of a file. It is searched from front to back, so a damaged table of contents does not matter.
class File {
public:
    /// Empty when the file can be used.
    std::string Read(std::string text);

    /// The object with this number. A damaged file can name one that no int can hold.
    [[nodiscard]] std::map<int, Object>::const_iterator ObjectAt(double number) const {
        return number >= 0.0 && number <= kMostObjects ? objects_.find(static_cast<int>(number)) : objects_.end();
    }

    /// What it means, through any references.
    [[nodiscard]] const Value& Meaning(const Value& value) const;

    [[nodiscard]] const Value& Entry(const Value& of, std::string_view name) const;

    /// The unpacked stream that a reference means, or nothing.
    std::optional<std::string> Stream(const Value& reference);

    /// With what they take over from the group that they are in.
    [[nodiscard]] const std::vector<Value>& Pages() const { return pages_; }

private:
    void FindObjects();

    /// The number of the object whose "obj" is here
    [[nodiscard]] std::optional<int> NumberBefore(std::size_t at) const;

    std::optional<std::string> Unpacked(const Object& object);

    /// Newer files keep most objects in packed streams.
    void UnpackObjects();

    void CollectPages();

    void AddPages(const Value& node, Value inherited, std::set<const Value*>& seen, int depth);

    std::string text_;
    std::map<int, Object> objects_;
    Value root_;
    std::vector<Value> pages_;
    std::size_t unpacked_ = 0;
    bool isProtected_ = false;
};

struct Piece {
    std::vector<Vec2> points; // 2 for a line, 4 for a free curve
};

/// Goes through the drawing instructions of a page.
class Drawer {
public:
    Drawer(File& file, Sketch2DData& out) : file_(file), out_(out) {}

    /// Empty when all went well.
    std::string Draw(const std::string& content, const Value& resources, const FlatMove& move, int depth, const std::string& layer);

private:
    std::string Place(const std::string& name, const Value& resources, const FlatMove& move, int depth, const std::string& layer);

    static void SkipImage(const std::string& content, Scanner& scanner);

    /// A name without the marks of UTF-16, and without what is no plain letter there.
    static std::string Plain(const std::string& text);

    void Break() { path_.push_back({}); }

    void LineTo(const Vec2& to);

    void CurveTo(const Vec2& a, const Vec2& b, const Vec2& to);

    void Paint(const std::string& layer);

    File& file_;
    Sketch2DData& out_;
    std::vector<Piece> path_; // In the coordinates of the page. One without points ends a line of pieces
    Vec2 start_{};
    Vec2 pen_{};
    int placed_ = 0;
};

kernel::Result<std::unique_ptr<File>> Open(const std::filesystem::path& path);

} // namespace spark3d::io::pdf
