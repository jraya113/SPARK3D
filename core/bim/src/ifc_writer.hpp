#pragma once

#include "ifc_classes.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spark3d::bim {

/// Everything that is written once stays, with its step numbers, until it changes. What refers to many parts comes at the
/// end of the file and is written each time.
class IfcWriter {
public:
    /// With quantities, which other programs count with. SPARK3D itself has no need of them.
    explicit IfcWriter(bool hasQuantities = false);
    std::string Run(const IfcDocument& document);

private:
    struct Written {
        int step = 0;
        int placement = 0; // Of the storey that it is in
        double elevation = 0.0;
    };

    /// The text of one part or type, and what it was written from
    template <typename Value>
    struct Block {
        Value value{};
        bool hasType = false;
        std::string text;
        std::vector<std::string> ids;
        int step = 0;
        unsigned run = 0;   // That needed it last
        unsigned added = 0; // Whose file has it already
    };

    using TypeBlock = Block<IfcFamilyType>;
    using ElementBlock = Block<IfcElement>;
    [[nodiscard]] bool AreIdsUnique() const;
    /// Writes the block again when it is not from this value. Gives back its size.
    template <typename Value, typename Write>
    std::size_t Keep(Block<Value>& block, const Value& value, bool hasType, const Write& write) {
        // Two parts with one ID can't share a block. Both are written then, one after the other.
        const bool isTwice = block.run == run_;
        if (isTwice || block.text.empty() || block.hasType != hasType || !(block.value == value)) {
            const std::string before = isTwice ? block.text : std::string();
            if (!isTwice) {
                for (const auto& id : block.ids) {
                    ids_.erase(id);
                }
                block.ids.clear();
            }
            block.value = value;
            block.hasType = hasType;
            const std::size_t first = ownIds_.size();
            write(block);
            block.ids.insert(block.ids.end(), ownIds_.begin() + static_cast<std::ptrdiff_t>(first), ownIds_.end());
            ownIds_.clear();
            block.text = before + std::exchange(data_, {});
        }
        block.run = run_;
        return block.text.size();
    }
    template <typename Blocks>
    void Forget(Blocks& blocks) {
        for (auto at = blocks.begin(); at != blocks.end();) {
            if (at->second.run == run_) {
                ++at;
                continue;
            }
            for (const auto& id : at->second.ids) {
                ids_.erase(id);
            }
            at = blocks.erase(at);
        }
    }
    template <typename Value>
    void Append(std::string& out, Block<Value>& block) const {
        if (block.added != run_) {
            out += block.text;
            block.added = run_;
        }
    }
    /// Forgets what is written each time, and gives its step numbers free
    void EndTail(int last);
    /// What the relations at the end need to know about a part
    void Note(const IfcElement& element, const ElementBlock& block, const TypeBlock* type);
    int Add(const char* type, const std::string& values);
    /// The first values that every object has. An ID that IFC does not know becomes one that it knows.
    std::string Root(const std::string& kind, const std::string& id, const std::string& name);
    int Relation(const char* type, int from, const std::string& values);
    int Point(const Vec3& p);
    int Placement(int within, const Vec3& at);
    std::vector<int> WriteUnits();
    /// Degrees, minutes, seconds and millionths of a second, all with the same sign
    static std::string Angle(double degrees);
    void WriteProject();
    /// Without the empty ones. 0 when none is left.
    int PropertySet(const std::string& name, int owner, const std::map<std::string, std::string>& properties);
    void AddProperties(int owner, const std::string& name, const std::map<std::string, std::string>& properties);
    /// The properties of a part or a type, each in the set that it came from
    std::vector<int> SortedSets(int owner, const std::map<std::string, std::string>& properties, const std::string& entity);
    static const PropertyHome* FindHome(const std::map<std::string, PropertyHome>& homes, const std::string& key);
    void AddQuantities(int owner, const IfcElement& element);
    void AddOwn(int owner, const std::string& id, std::map<std::string, std::string> properties);
    void WriteType(const IfcFamilyType& type, TypeBlock& block);
    static std::string AfterTypeName(IfcElementType category);
    int Pushed(int area, double height);
    /// An area with any outline, seen from the lowest corner of the box
    int Profile(const std::vector<std::vector<Vec3>>& loops, const Aabb3& box, const std::string& name = {});
    /// The section of a beam that is pushed along its line
    int AlongLine(const PartForm& form, const Aabb3& box);
    static bool IsPushedUp(const IfcElement& element);
    /// One set of faces for each color. They share their points.
    std::vector<int> Triangles(const ElementMesh& mesh, const Aabb3& box);
    void Paint(int item, const PartColor& color);
    /// Many parts share a style. It stays in the text once it is there.
    int StyleOf(const PartColor& color);
    /// The body as a box or an outline that is pushed up, or as triangles. "$" when there is none.
    std::string Shape(const IfcElement& element, const Aabb3& box, bool plain);
    const Written& PlaceOf(const IfcElement& element) const;
    static Vec3 Within(const Written& place, const Aabb3& box);
    /// What comes behind the shape: the tag, sizes and the predefined kind
    static std::string BehindShape(const IfcElement& element);
    void WriteElement(const IfcElement& element, ElementBlock& block);
    /// The hole in the wall that a door or a window is in
    void WriteOpening(const IfcElement& element);
    void WriteGrid();
    void WriteSystems();
    std::string CategoryOf(const std::string& material) const;
    int MaterialStep(const std::string& name);
    void WriteRelations();

    // --- What stays from one file to the next ---
    unsigned run_ = 0;
    std::string name_;
    std::vector<IfcLevel> storeys_;
    PropertyHomes homes_;
    bool hasQuantities_ = false;
    std::string styles_; // The text of the colors
    std::map<PartColor, int> styleSteps_;
    std::string project_; // Its text, with the storeys
    int last_ = 0;
    int context_ = 0;
    int body_ = 0;
    int up_ = 0;
    Written building_;
    std::map<std::string, Written> levels_;
    std::unordered_map<std::string, TypeBlock> typeBlocks_;
    std::unordered_map<std::string, ElementBlock> blocks_;
    std::unordered_set<std::string> ids_;

    // --- Only while a file is written ---
    const IfcDocument* document_ = nullptr;
    const PartAmounts* amounts_ = nullptr;
    std::string data_;
    struct Group {
        int place = 0; // Of its first part
        std::vector<int> members;
    };

    std::map<std::string, Group> systems_;
    std::set<std::string> assemblies_;
    bool inTail_ = false;
    std::unordered_set<std::string> tailIds_;
    std::vector<std::string> ownIds_; // Of the block that is written now
    std::map<std::string, std::pair<int, bool>> elements_; // And whether it is a space
    std::map<int, std::vector<int>> inside_;
    std::map<int, std::vector<int>> spaces_;
    std::map<int, std::vector<int>> ofType_;
    std::map<std::string, std::vector<int>> materials_;
    std::map<int, std::pair<std::vector<TypeLayer>, std::vector<int>>> layered_; // By the type: its layers and its parts
    std::map<std::string, int> materialSteps_;
};

} // namespace spark3d::bim
