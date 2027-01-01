#pragma once

#include "spark3d/document/part_drafts.hpp"
#include "spark3d/document/part_parameter.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/document/noted_threads.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The contents of a saved document, ready to be placed in an assembly. Every place where the same
/// file is used shares one of these.
struct ComponentPart {
    /// A part of this part, when the file is an assembly itself.
    struct Child {
        std::string name;
        std::shared_ptr<const ComponentPart> part;
        bool mirrored = false; // Its opposite hand
    };

    /// One body of the file, for documents that derive it.
    struct Body {
        std::string id;
        std::string name;
        kernel::Shape shape;
        std::vector<std::string> faceIds; // In the order of `shape`
        std::vector<std::string> edgeIds;
        std::string shownName{}; // What people see in the browser of the file
        int child = -1;          // The one of `children` that this body is, or negative
    };
    /// One sketch of the file. Its lines and dimensions no longer depend on anything else there.
    struct Sketch {
        std::string id;
        std::string name;
        kernel::Plane3 plane{};
        std::shared_ptr<const SketchData> sketch;
    };

    /// A place for joints that the file has. See FeatureType::JointOrigin.
    struct Origin {
        std::string id;
        std::string name;
        kernel::Plane3 frame{};
    };

    /// A work plane, axis or point that the file has. Constraints can hold on to them.
    struct WorkFeature {
        std::string id;
        std::string name;
        DatumKind kind = DatumKind::Plane;
        kernel::Plane3 place{}; // An axis runs along the normal
    };

    /// A pattern of features or bodies that the file has. See FeatureType::PatternFollow.
    struct Pattern {
        std::string id;
        std::string name;
        std::vector<kernel::Plane3> places; // As FeatureNode::frames. A mirrored hole is one of its own
    };

    std::string file; // As in FeatureNode::componentFile
    std::vector<Origin> jointOrigins{};
    std::string name; // The file name without its extension
    kernel::Shape shape; // All bodies, around the origin of the part. Null when the file cannot be used
    std::string error;   // Why `shape` is null
    bool isEmpty = false; // The file can be used, but it has no bodies yet. `shape` is null
    kernel::BoundingBox bounds{};
    /// IDs that the faces and edges have in the part, in the order of `shape`. A constraint on such
    /// a face still finds it after the part has changed. Empty when the order is not known.
    std::vector<std::string> faceIds;
    std::vector<std::string> edgeIds;
    std::map<std::string, std::string> properties; // As in DocumentState, for example the material
    std::map<std::string, std::string> records;    // As in DocumentState, for example the annotations
    double ownVolume = 0.0; // Without the children
    double weighedKg = 0.0; // What its maker says it weighs. Then that counts, whatever its material. Otherwise 0
    /// How much of `ownVolume` has another material than the rest, by its name. See BodyMaterials.
    std::map<std::string, double> otherMaterials;
    std::vector<Child> children;
    std::string configuration;               // As in FeatureNode::componentConfiguration
    std::string shownConfiguration;          // The one that this is. Empty when the file has none
    std::vector<std::string> configurations; // All that the file has
    bool hasVersionLook = false;             // Its version says which material or appearance it has
    std::vector<Body> bodies;
    std::vector<Sketch> sketches;
    std::map<std::string, double> parameters;
    std::vector<std::shared_ptr<const ComponentPart>> sources; // Files that this one derives something from
    std::vector<WorkFeature> workFeatures{};
    std::vector<Pattern> patterns{};
    std::vector<NotedThread> threads{}; // On the faces of `shape`
    std::vector<Decal> decals{};        // The same
    std::vector<PartParameter> sizes{}; // What an assembly can change, see part_parameters.hpp
    std::optional<std::uint64_t> stamp{}; // Of the file when it was read, see package::StampOf
    std::string copy{}; // As FeatureNode::componentCopy. Then this is the part as the document that uses it took it over
    /// Reads the file. Only a stand-in has it, for a component that is not loaded yet.
    std::function<std::shared_ptr<const ComponentPart>()> read{};
};

/// In kg/m³, for a part whose material has the density `ofMaterial`: that, or what makes it as heavy as its maker says.
[[nodiscard]] double DensityOfPart(const ComponentPart& part, double ofMaterial);

/// True when an assembly can place this part. It may still be empty.
[[nodiscard]] inline bool IsUsable(const ComponentPart& part) { return !part.shape.IsNull() || part.isEmpty; }

/// True when the file of the part, and all that it uses, are still as they were when it was read.
[[nodiscard]] bool IsAsRead(const ComponentPart& part);

/// Reads the files that an assembly uses, each one once until it changes on the disk. Copies share what was read.
class ComponentLibrary {
public:
    /// Takes parts only from the files in this folder, such as those of a release: never from the copies that assemblies keep,
    /// which can be older, and never from another place. A part that uses one that does not work cannot be used either, unless
    /// `keepsFaults`, for those who want to see as much as there is.
    [[nodiscard]] static ComponentLibrary OnlyFrom(const std::filesystem::path& folder, bool keepsFaults = false);
    [[nodiscard]] bool TakesCopies() const { return !store_->only; }
    [[nodiscard]] bool RefusesFaults() const { return store_->only && !store_->keepsFaults; }
    /// False for a file outside of the folder of `OnlyFrom`
    [[nodiscard]] bool Takes(const std::filesystem::path& file) const;

    /// Never null. A part that cannot be used has no shape and says why.
    /// `configuration` is as in FeatureNode::componentConfiguration.
    /// With `copy`, that file is read in its place.
    [[nodiscard]] std::shared_ptr<const ComponentPart> Load(const std::string& file, const std::string& configuration = {}, const std::string& copy = {});
    /// The part that a component or a derived feature uses.
    [[nodiscard]] std::shared_ptr<const ComponentPart> Load(const FeatureNode& f) {
        return Load(f.componentFile, f.componentConfiguration, f.componentCopy);
    }

    /// True when the file of the part, or one that it uses, was saved again after `part` was read, or after the document
    /// that uses `part` took it over.
    /// A file that is missing does not count.
    [[nodiscard]] bool HasChanged(const ComponentPart& part) const;

    /// Knows only the name of the part, and reads its file when that is needed.
    [[nodiscard]] std::shared_ptr<const ComponentPart> StandIn(const FeatureNode& f) const;

    /// Parts that are newer in memory than in their files. Load reads them from there.
    [[nodiscard]] PartDrafts& Drafts() { return store_->drafts; }
    [[nodiscard]] const PartDrafts& Drafts() const { return store_->drafts; }
    /// The file has now what the draft had, so whoever uses the part is still up to date.
    void DraftWasSaved(const std::string& file);
    /// Lets the next Load read parts from their files that came from drafts, because only those know their file.
    void ReadSavedDrafts();

private:
    struct Entry {
        std::optional<std::uint64_t> stamp; // See package::StampOf. None for a standard part
        std::shared_ptr<const ComponentPart> part;
    };
    /// The same copy can stand for files in different folders, so both belong to it.
    struct Key {
        std::string file;
        std::string copy;
        std::string configuration;
        auto operator<=>(const Key&) const = default;
        [[nodiscard]] const std::string& ReadFrom() const { return copy.empty() ? file : copy; }
    };
    [[nodiscard]] static Key KeyOf(const ComponentPart& part) { return {part.file, part.copy, part.configuration}; }
    [[nodiscard]] bool IsCurrent(const Key& key) const;

    struct Store {
        std::map<Key, Entry> entries;
        PartDrafts drafts;
        std::vector<std::string> loading; // From the outer assembly to the file being read
        std::optional<std::filesystem::path> only{}; // See OnlyFrom
        bool keepsFaults = false;
    };
    std::shared_ptr<Store> store_ = std::make_shared<Store>();
};

/// Why a feature of an open document does not work, for example because its part is missing. Empty when all of them do.
[[nodiscard]] std::string FirstFault(std::span<const FeatureNode> features);

/// The way a file name is written in FeatureNode::componentFile: absolute, UTF-8, with "/".
[[nodiscard]] std::string ComponentFileName(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path ComponentPath(std::string_view file);
/// The same, but where the file is now when it was renamed to a new ending, see package::PresentFile.
[[nodiscard]] std::filesystem::path PresentPath(std::string_view file);

/// True when `part` is `file` or contains it, so that placing it there would never end.
[[nodiscard]] bool UsesFile(const ComponentPart& part, const std::filesystem::path& file);

/// Where a standard part sits on a body that is there already.
struct Seat {
    kernel::Plane3 place{}; // The normal points away from the body
    double diameter = 0.0;  // Of the hole or shaft. 0 on a flat face
    /// Of the smallest round edge around the same middle on that flat face, such as the hole of a
    /// washer when its outer edge was picked. The same as `diameter` when there is none.
    double innerDiameter = 0.0;
};
/// On the middle of a flat face, on the rim of a hole or shaft, or at the end of a round face. A rim
/// faces the same way as the flat face around it. Empty for anything else.
[[nodiscard]] std::optional<Seat> SeatOnFace(const kernel::Shape& body, int faceIndex);
[[nodiscard]] std::optional<Seat> SeatOnEdge(const kernel::Shape& body, int edgeIndex);

/// What a body of an assembly is, if it was not modeled there.
struct PlacedPart {
    const FeatureNode* component = nullptr; // Null for a modeled body
    const FeatureNode* pattern = nullptr;   // The pattern or mirror that made this copy, if it is one
    bool mirrored = false;
};
/// The pointers are into `features`, so a list that ends with the call is refused.
[[nodiscard]] PlacedPart ComponentOfBody(std::span<const FeatureNode> features, std::string_view bodyId);
PlacedPart ComponentOfBody(std::vector<FeatureNode>&& features, std::string_view bodyId) = delete;
/// The body of a copy that a pattern or mirror makes of a component.
[[nodiscard]] std::string CopyBodyId(const FeatureNode& pattern, std::size_t index);

/// Turns around the fixed X, Y and Z axes, in this order, and then a move to `origin`.
[[nodiscard]] kernel::Plane3 PlaceFromAngles(const kernel::Vec3& origin, const kernel::Vec3& anglesDeg);
/// Where the origin and the axes of the model go when a part moves between these places.
[[nodiscard]] kernel::Plane3 MotionBetween(const kernel::Plane3& from, const kernel::Plane3& to);
/// Where a place or a motion brings a point, which counts from the origin along the axes.
[[nodiscard]] kernel::Vec3 PointIn(const kernel::Plane3& place, const kernel::Vec3& point);
/// The angles that PlaceFromAngles turns into this place.
[[nodiscard]] kernel::Vec3 AnglesOf(const kernel::Plane3& place);

} // namespace spark3d::document
