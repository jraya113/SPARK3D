#pragma once

#include "ifc_shapes.hpp"
#include "ifc_values.hpp"
#include "spark3d/bim/building_types.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace spark3d::bim {

using Properties = Texts;

[[nodiscard]] inline std::string Take(const Properties& from, const std::string& key) {
    const auto found = from.find(key);
    return found == from.end() ? std::string{} : found->second;
}

[[nodiscard]] inline int IdAt(const std::vector<StepValue>& values, std::size_t index) {
    return index < values.size() ? values[index].id : 0;
}

[[nodiscard]] inline const std::vector<StepValue>& ListAt(const std::vector<StepValue>& values, std::size_t index) {
    static const std::vector<StepValue> none;
    return index < values.size() ? values[index].items : none;
}

/// Makes a building of the objects in an IFC file.
class IfcReader {
public:
    explicit IfcReader(const StepFile& step);
    IfcDocument Run();

private:
    /// Makes the shapes from the lines and outlines that SPARK3D wrote. Another program may have moved or changed a part
    /// since then without knowing them, and then the shape in the file counts.
    void MakeForms();

    // --- Project and relations ---
    void ReadProject();
    /// Degrees, minutes, seconds and millionths of a second
    static std::optional<double> AngleOf(const std::vector<StepValue>& parts);
    /// Where the building stands, and which way north is there
    void ReadSite(const std::vector<StepValue>& contexts);
    void ReadRelations();
    /// One set of properties, or a list of them
    void AddSets(int object, const StepValue& sets);
    static int Find(const std::unordered_map<int, int>& from, int id);

    // --- Properties, names and materials ---
    Properties OwnOf(int object, Properties* other = nullptr, std::map<std::string, PropertyHome>* homes = nullptr) const;
    /// The ID for the model. No two objects get the same one.
    std::string NameFor(int id, const Properties& own);
    std::string NameOf(int id) const;
    /// The names of the materials below this one, each once
    void AddMaterials(int id, std::vector<std::string>& names, int depth) const;
    std::string MaterialOf(int object) const;
    /// The layers of a set, or of the use of one, with their order as SPARK3D keeps it
    std::vector<TypeLayer> LayersOf(int object) const;

    // --- Levels, grids and types ---
    void ReadLevel(int id);
    void ReadGrid(int id);
    /// The object that the type is for, such as IFCWALL for IFCWALLTYPE
    static std::string_view ObjectOf(std::string_view type);
    /// Coverings are ceilings, floor finishes and claddings. `at` is where their kind is.
    bool IsCeiling(int id, std::size_t at) const;
    bool IsType(int id, std::string_view entity) const;
    void ReadType(int id, std::string_view entity);

    // --- Elements ---
    /// True for a part of an object that has no shape itself, such as a flight of a stair. The object takes its shape.
    bool IsPartOnly(int id) const;
    std::string LevelOf(int id) const;
    /// Adds the shape of the object and of its parts, in meters
    void AddShape(int id, ElementMesh& mesh, int depth);
    /// Other programs give a wall without its openings, and each opening as a shape of its own. SPARK3D gives the
    /// walls as they are, so that every part comes back unchanged.
    void CutOpenings(int id, ElementMesh& mesh);
    /// IFC2x3 has only IfcFlowSegment and IfcFlowFitting for all networks. Their type says whether it is a duct or a pipe.
    IfcElementType KindOf(std::string_view entity, int type) const;
    /// The type for parts that have layers and no type. Parts with the same layers share it.
    std::string TypeWith(const IfcElement& element, std::vector<TypeLayer> layers);
    /// The kind of object for the element. Flow segments and others of IFC2x3 are what their type is.
    std::string ClassFor(std::string_view entity, const std::vector<StepValue>& values, int type, IfcElementType kind) const;
    /// Many programs name the layers only at the walls and not at their type.
    void GiveLayers(IfcElement& element, std::vector<TypeLayer> layers);
    void ReadElement(int id);
    /// A bar that is given by its line
    bool PutBar(int placement, IfcElement& element) const;

    // --- Systems and other groups ---
    void AddToGroup(int object, int group);
    /// Parts that are put together, such as a cage of bars. Each of them stays a part, and the assembly becomes a group.
    bool IsAssembly(int id, std::string_view entity) const;
    void ReadGroups();
    void PutShape(int id, const Properties& own, int placement, IfcElement& element);
    void AddNotes();

    const StepFile& step_;
    IfcValues units_;
    IfcShapes shapes_;
    IfcDocument document_;
    double meter_ = 1.0;
    int withoutShape_ = 0;
    int withoutOpening_ = 0;
    double cutsLeft_ = 5.0e7; // Pairs of triangles, so that a damaged file can't take forever
    std::vector<int> found_;
    std::vector<int> read_;   // In the order of the elements
    std::vector<int> groups_; // Their members are in parts_.
    std::map<std::string, std::string> madeTypes_; // By their layers
    std::unordered_set<int> objects_;
    std::unordered_set<int> usedTypes_;
    std::unordered_set<int> levels_;
    std::set<std::string> taken_;
    std::unordered_map<int, std::string> names_;
    std::unordered_map<int, int> whole_;
    std::unordered_map<int, int> placeOf_;
    std::unordered_map<int, int> hostOf_;
    std::unordered_map<int, int> openingOf_;
    std::unordered_map<int, std::vector<int>> openingsIn_; // Of a wall, floor or roof
    std::unordered_map<int, int> typeOf_;
    std::unordered_map<int, int> materialOf_;
    std::unordered_set<std::string> layeredTypes_; // That were given the layers of a part
    std::unordered_map<int, std::vector<int>> parts_;
    std::unordered_map<int, std::vector<int>> setsOf_;
};

} // namespace spark3d::bim
