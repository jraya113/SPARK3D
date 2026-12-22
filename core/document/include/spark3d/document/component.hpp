#pragma once

#include "spark3d/document/document_types.hpp"

#include <filesystem>
#include <map>
#include <memory>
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
        kernel::Plane3 place{};
        std::shared_ptr<const ComponentPart> part;
    };

    std::string file; // As in FeatureNode::componentFile
    std::string name; // The file name without its extension
    kernel::Shape shape; // All bodies, around the origin of the part. Null when the file cannot be used
    std::string error;   // Why `shape` is null
    kernel::BoundingBox bounds{};
    /// IDs that the faces and edges have in the part, in the order of `shape`. A constraint on such
    /// a face still finds it after the part has changed. Empty when the order is not known.
    std::vector<std::string> faceIds;
    std::vector<std::string> edgeIds;
    std::map<std::string, std::string> properties; // As in DocumentState, for example the material
    double ownVolume = 0.0; // Without the children
    std::vector<Child> children;
};

/// Reads the files that an assembly uses, each one once until it changes on the disk.
class ComponentLibrary {
public:
    /// Never null. A part that cannot be used has no shape and says why.
    [[nodiscard]] std::shared_ptr<const ComponentPart> Load(const std::string& file);

private:
    struct Entry {
        std::filesystem::file_time_type changed{};
        std::uintmax_t size = 0;
        std::shared_ptr<const ComponentPart> part;
    };
    [[nodiscard]] bool IsCurrent(const std::string& file) const;

    std::map<std::string, Entry> entries_;
    std::vector<std::string> loading_; // From the outer assembly to the file being read
};

/// The way a file name is written in FeatureNode::componentFile: absolute, UTF-8, with "/".
[[nodiscard]] std::string ComponentFileName(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path ComponentPath(std::string_view file);

/// True when `part` is `file` or contains it, so that placing it there would never end.
[[nodiscard]] bool UsesFile(const ComponentPart& part, const std::filesystem::path& file);

/// Turns around the fixed X, Y and Z axes, in this order, and then a move to `origin`.
[[nodiscard]] kernel::Plane3 PlaceFromAngles(const kernel::Vec3& origin, const kernel::Vec3& anglesDeg);
/// Where the origin and the axes of the model go when a part moves between these places.
[[nodiscard]] kernel::Plane3 MotionBetween(const kernel::Plane3& from, const kernel::Plane3& to);
/// The angles that PlaceFromAngles turns into this place.
[[nodiscard]] kernel::Vec3 AnglesOf(const kernel::Plane3& place);

} // namespace spark3d::document
