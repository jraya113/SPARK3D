#pragma once

#include "geometry.hpp"
#include "size_rule.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/document_types.hpp"

#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::recognition {

[[nodiscard]] gp_Dir DirectionOf(const kernel::Vec3& v);
[[nodiscard]] gp_Pnt PointOf(const kernel::Vec3& v);

/// Whether a body has the volume that it should. Rounded dimensions move its faces by a little.
/// `slack` is how far they may do so on purpose.
[[nodiscard]] bool HasVolume(const TopoDS_Shape& body, double wanted, double slack = 0.0);

/// Features of one body, tried out one by one in a document of their own.
class FeatureList {
public:
    FeatureList(std::string bodyId, int firstNumber, SizeRule rule = {});

    [[nodiscard]] const std::vector<document::FeatureNode>& Features() const { return features_; }
    /// Null while there is none.
    [[nodiscard]] TopoDS_Shape Body() const;
    [[nodiscard]] double CurrentVolume() const;

protected:
    /// The names of one kind are numbered.
    [[nodiscard]] document::FeatureNode NewFeature(document::FeatureType type, const std::string& name);
    [[nodiscard]] bool HasBody() const;
    /// Lets the feature make the body, or work on the one that is there.
    void SetBody(document::FeatureNode& f) const;

    /// Adds features that belong together. Takes them back when the body gets another volume.
    bool Add(const std::vector<document::FeatureNode>& nodes, std::optional<double> volume);

    /// Why the last call of Add failed, or empty.
    [[nodiscard]] const std::string& AddError() const { return error_; }

    /// Puts a sketch on the face of the body that lies there, so that it moves along with the face.
    /// Without one, it goes on a plane of its own.
    [[nodiscard]] document::FeatureNode SketchAt(const gp_Pnt& at, const gp_Dir& normal, kernel::Plane3& plane);

    [[nodiscard]] document::DocumentSession& Session() const { return *session_; }
    [[nodiscard]] const SizeRule& Rule() const { return rule_; }

    using Names = std::pair<int, std::map<std::string, int>>;
    [[nodiscard]] Names Save() const { return {nextNumber_, names_}; }
    void Restore(const Names& names) { std::tie(nextNumber_, names_) = names; }

    /// Takes back the last call of Add that worked.
    void TakeBack(std::size_t nodes);

private:
    friend class HoleReplay; // Makes the holes of a design history again
    std::string bodyId_;
    std::unique_ptr<document::DocumentSession> session_ = std::make_unique<document::DocumentSession>();
    std::vector<document::FeatureNode> features_;
    std::map<std::string, int> names_; // How often each was used
    int nextNumber_ = 1;
    std::string error_;
    SizeRule rule_;
};

} // namespace spark3d::recognition
