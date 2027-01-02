#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::io {

/// The text of a STEP file whose entities can be changed by their numbers. Open CASCADE has no way to write some of
/// what AP242 knows, such as views, so this is added to what it has written.
class StepFileText {
public:
    explicit StepFileText(std::string text);

    /// The numbers of all entities of a kind, also as a part of a complex one. Not for points, lines, and other geometry.
    [[nodiscard]] std::vector<int> All(std::string_view kind) const;
    /// What stands after "#12=", without the semicolon. Empty when there is no such entity.
    [[nodiscard]] std::string Body(int id) const;
    /// What an entity says for one of its kinds. Nothing when it is not of that kind.
    [[nodiscard]] std::optional<std::vector<std::string>> Fields(int id, std::string_view kind) const;
    void SetFields(int id, std::string_view kind, const std::vector<std::string>& fields);

    void Replace(int id, std::string body);
    void Remove(int id);
    /// Returns the number that the entity gets.
    int Add(std::string body);

    /// The whole file with all changes.
    [[nodiscard]] std::string Done() const;

private:
    struct Entity {
        int id = 0;
        std::size_t start = 0; // Of "#12="
        std::size_t from = 0;  // Of what stands after it
        std::size_t to = 0;    // Of the semicolon
    };
    [[nodiscard]] const Entity* Find(int id) const;

    std::string text_;
    std::vector<Entity> entities_;      // By their numbers
    std::vector<std::size_t> notPlain_; // The places of those that are no geometry, which are few
    std::size_t end_ = 0;          // Where new ones go
    int next_ = 1;
    std::map<int, std::string> changed_; // An empty text is one that is gone
};

/// Such as "#12". Nothing for anything else.
[[nodiscard]] std::optional<int> NumberIn(std::string_view field);
/// The numbers in a list such as "(#1,#2)".
[[nodiscard]] std::vector<int> NumbersIn(std::string_view field);
/// Such as "(#1,#2)".
[[nodiscard]] std::string ListOf(const std::vector<int>& ids);
[[nodiscard]] std::string Ref(int id);
/// The numbers in a list such as "(1.,0.,0.)".
[[nodiscard]] std::vector<double> RealsIn(std::string_view field);
/// The length of a unit, or of a measure with its unit, in mm. Nothing when the unit is not known.
[[nodiscard]] std::optional<double> UnitInMm(const StepFileText& file, int unit);
[[nodiscard]] std::optional<double> LengthInMm(const StepFileText& file, int measure);
/// A number as STEP files have it, always with a point.
[[nodiscard]] std::string RealText(double value);
/// A text between quotes. Letters that are not ASCII are written as numbers, as ISO 10303-21 says.
[[nodiscard]] std::string Quoted(const std::string& text);
/// Back from there. Empty for a field that is no text.
[[nodiscard]] std::string FromQuoted(std::string_view field);
/// The same as Quoted without the quotes, for what Open CASCADE writes.
[[nodiscard]] std::string WithoutSpecialLetters(const std::string& text);

/// A name in a STEP file while it is written or read, which says which picture or tolerance it belongs to. Several annotations
/// can have the same text.
[[nodiscard]] std::string WithMark(std::size_t which, const std::string& name);
/// Which one it is, and its name. Nothing for a name without a mark.
[[nodiscard]] std::optional<std::pair<std::size_t, std::string>> FromMark(const std::string& name);

} // namespace spark3d::io
