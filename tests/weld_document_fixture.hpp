#pragma once

// A document with plates and welds.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/welds.hpp"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

namespace spark3d::tests {

using namespace spark3d::document;
using kernel::Vec3;

class WeldDocumentTest : public ::testing::Test {
protected:
    CommandResult Try(const FeatureNode& f) { return session.AddFeature(f); }
    std::string Add(const FeatureNode& f) {
        const auto made = Try(f);
        EXPECT_TRUE(made.ok) << made.error;
        return made.ok ? made.affectedBodyIds.front() : std::string();
    }
    std::string Box(const Vec3& origin, const Vec3& size) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Plate";
        f.origin = origin;
        f.parameters = {{param::kDx, size.x}, {param::kDy, size.y}, {param::kDz, size.z}};
        return Add(f);
    }
    /// The flat face of a body that looks this way and lies furthest there.
    std::string Face(const std::string& body, const Vec3& way) const {
        std::string out;
        double most = -1.0e9;
        for (const auto& face : session.ListFaces(body)) {
            const auto along = [&](const Vec3& v) { return v.x * way.x + v.y * way.y + v.z * way.z; };
            if (along(face.info.normal) > 0.999 && along(face.info.centroid) > most) {
                most = along(face.info.centroid);
                out = face.id;
            }
        }
        EXPECT_FALSE(out.empty());
        return out;
    }
    FeatureNode Weld(WeldKind kind, const std::string& one, const Vec3& oneWay, const std::string& two, const Vec3& twoWay,
                     std::map<std::string, double> parameters = {}) const {
        FeatureNode f;
        f.type = FeatureType::Weld;
        f.name = "Weld";
        f.targetBodyId = one;
        f.targetFaceIds = {Face(one, oneWay)};
        f.toolBodyId = two;
        f.toolFaceId = Face(two, twoWay);
        f.parameters = std::move(parameters);
        f.parameters[param::kKind] = static_cast<double>(kind);
        return f;
    }
    double Volume(const std::string& body) const {
        const auto volume = session.GetBodyVolume(body);
        return volume ? volume.value : 0.0;
    }
    std::vector<std::string> Bodies() const {
        std::vector<std::string> out;
        for (const auto& body : session.ListBodies()) {
            out.push_back(body.id);
        }
        return out;
    }

    DocumentSession session;
};

} // namespace spark3d::tests
