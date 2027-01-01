#pragma once

#include "spark3d/bim/bim_types.hpp"
#include "spark3d/bim/sun_position.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

/// Native-IFC4/4.3 single-source-of-truth BIM document model (zero Qt).
/// Supports:
/// - Levels / Stories, Grids, Architectural / Structural / MEP elements
/// - Real ISO-10303-21 STEP ASCII .ifc export and re-import round-tripping
/// - Level, Discipline, and 3D Section Box filtering
/// - Cross-discipline Clash Detection & BCF issue JSON export
/// - Quantity Take-Off (QTO) Schedules grouped by type, level, and material
class IfcDocument {
public:
    explicit IfcDocument(std::string projectName = "Spark Designer BIM Project");

    [[nodiscard]] const std::string& ProjectName() const noexcept { return projectName_; }
    void SetProjectName(std::string name) { projectName_ = std::move(name); }

    /// Where the building stands. Nothing when nobody has said it.
    [[nodiscard]] const std::optional<SitePlace>& Site() const noexcept { return site_; }
    void SetSite(std::optional<SitePlace> site) { site_ = site; }

    // --- Levels & Grids ---
    void AddLevel(const IfcLevel& level);
    bool UpdateLevel(const IfcLevel& updated);
    bool RemoveLevel(std::string_view globalId);
    [[nodiscard]] const std::vector<IfcLevel>& Levels() const noexcept { return levels_; }
    [[nodiscard]] std::optional<IfcLevel> FindLevel(std::string_view globalId) const;

    void AddGridLine(const IfcGridLine& grid);
    bool RemoveGridLine(std::string_view label);
    [[nodiscard]] const std::vector<IfcGridLine>& GridLines() const noexcept { return grids_; }

    // --- Families & Types (Revit-style Parametric Type Registry) ---
    void AddFamilyType(const IfcFamilyType& familyType);
    bool UpdateFamilyType(const IfcFamilyType& updated, bool propagateToInstances = true);
    bool RemoveFamilyType(std::string_view typeId);
    [[nodiscard]] const std::vector<IfcFamilyType>& FamilyTypes() const noexcept { return familyTypes_; }
    [[nodiscard]] std::optional<IfcFamilyType> FindFamilyType(std::string_view typeId) const;
    /// Propagates material and type metadata from a FamilyType to all matching instances.
    /// Returns the number of element instances updated.
    int PropagateFamilyType(std::string_view typeId);

    // --- Elements ---
    /// When the bounds were moved or resized, the lines and outlines of the part go along. The same for UpdateElement.
    void AddElement(const IfcElement& element);
    bool UpdateElement(const IfcElement& updated);
    bool RemoveElement(std::string_view globalId, bool cascadeHosted = true);
    [[nodiscard]] const std::vector<IfcElement>& Elements() const noexcept { return elements_; }
    /// To change all parts at once. The IDs have to stay.
    [[nodiscard]] std::vector<IfcElement>& EditElements() noexcept { return elements_; }
    [[nodiscard]] std::optional<IfcElement> FindElement(std::string_view globalId) const;

    // --- Systems, and the sets that the properties of the parts come from ---
    [[nodiscard]] const std::vector<BuildingSystem>& Systems() const noexcept { return systems_; }
    [[nodiscard]] std::vector<BuildingSystem>& EditSystems() noexcept { return systems_; }
    /// Such as "steel", by the name of the material. Only materials from other programs have them.
    [[nodiscard]] const std::map<std::string, std::string>& MaterialCategories() const noexcept { return materialCategories_; }
    [[nodiscard]] std::map<std::string, std::string>& EditMaterialCategories() noexcept { return materialCategories_; }
    [[nodiscard]] const PropertyHomes& Homes() const noexcept { return homes_; }
    [[nodiscard]] PropertyHomes& EditHomes() noexcept { return homes_; }

    // --- Filtering & Section Box ---
    [[nodiscard]] std::vector<IfcElement> FilterElements(
        std::optional<std::string_view> levelGlobalId = std::nullopt,
        std::optional<IfcDiscipline> discipline = std::nullopt,
        const SectionBox3D& sectionBox = {}) const;

    // --- Coordination: Clash Detection & BCF ---
    [[nodiscard]] std::vector<ClashIssue> DetectClashes(
        bool crossDisciplineOnly = true,
        double clearanceToleranceMeters = 0.0) const;

    /// Computes a safe vertical offset (lowering the MEP element below the obstructing
    /// element + clearance) and applies it in place. Returns true if resolved.
    bool AutoFixClash(std::string_view clashId, double extraClearanceMeters = 0.05);

    [[nodiscard]] std::vector<BcfTopic> BuildBcfTopicsFromClashes(
        const std::vector<ClashIssue>& clashes) const;

    [[nodiscard]] static Result<bool> ExportBcfJson(
        const std::vector<BcfTopic>& topics,
        const std::filesystem::path& outputPath);

    /// Exports industry-standard BCF 2.1 markup XML (project.bcfp + markup.bcf compatible).
    [[nodiscard]] static Result<std::string> SerializeBcf21Xml(
        const std::vector<BcfTopic>& topics);

    [[nodiscard]] static Result<bool> ExportBcf21Xml(
        const std::vector<BcfTopic>& topics,
        const std::filesystem::path& outputPath);

    /// Parses BCF 2.1 markup XML back into structured `BcfTopic` records (bidirectional).
    [[nodiscard]] static Result<std::vector<BcfTopic>> ParseBcf21Xml(std::string_view xmlText);

    // --- Quantity Take-Off Schedules ---
    [[nodiscard]] std::vector<ScheduleRow> BuildSchedule() const;

    // --- Native IFC4 STEP ASCII I/O ---
    [[nodiscard]] Result<std::string> SerializeIfc4() const;
    [[nodiscard]] Result<bool> ExportIfc4(const std::filesystem::path& outputPath) const;
    [[nodiscard]] static Result<IfcDocument> ImportIfc4(const std::filesystem::path& inputPath);
    [[nodiscard]] static Result<IfcDocument> ParseIfc4(std::string_view ifcText);
    /// What an import could not read, in sentences for the user.
    [[nodiscard]] const std::vector<std::string>& ImportNotes() const noexcept { return importNotes_; }
    void AddImportNote(std::string note) { importNotes_.push_back(std::move(note)); }
    /// The number of entities. Fails when the text is damaged or refers to something that is not in it.
    [[nodiscard]] static Result<int> ValidateIfc4Text(std::string_view ifcText);

private:
    std::string projectName_;
    std::optional<SitePlace> site_;
    std::vector<IfcLevel> levels_;
    std::vector<IfcGridLine> grids_;
    std::vector<IfcFamilyType> familyTypes_;
    std::vector<IfcElement> elements_;
    std::vector<BuildingSystem> systems_;
    PropertyHomes homes_;
    std::map<std::string, std::string> materialCategories_;
    std::vector<std::string> importNotes_;
};

} // namespace spark3d::bim
