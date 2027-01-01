#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/step_annotations.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace spark3d {

/// A plate of 80 x 50 x 12 with a hole of 10 mm at (20, 15).
class PlateWithHole : public ::testing::Test {
protected:
    PlateWithHole() {
        document::FeatureNode plate;
        plate.type = document::FeatureType::Box;
        plate.parameters = {{"dx", 80.0}, {"dy", 50.0}, {"dz", 12.0}};
        const auto made = session.AddFeature(plate);
        EXPECT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        document::FeatureNode hole;
        hole.type = document::FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
        hole.origin = {20.0, 15.0, 12.0};
        hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", -20.0}};
        const auto cut = session.AddFeature(hole);
        EXPECT_TRUE(cut.ok) << cut.error;
    }
    ~PlateWithHole() override { std::filesystem::remove(file); }

    [[nodiscard]] mbd::Reference Flat(const kernel::Vec3& normal) const {
        const mbd::PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            const auto* feature = part.Find(face);
            const auto& d = feature->direction;
            if (feature->shape == mbd::Feature::Shape::Plane && d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999) {
                return face;
            }
        }
        ADD_FAILURE() << "No such face";
        return {};
    }
    [[nodiscard]] mbd::Reference HoleFace() const {
        const mbd::PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (part.Find(face)->shape == mbd::Feature::Shape::Cylinder) {
                return face;
            }
        }
        ADD_FAILURE() << "No hole";
        return {};
    }

    [[nodiscard]] io::AssemblyDocument Parts() const {
        io::AssemblyDocument out;
        for (const auto& summary : session.ListBodies()) {
            io::AssemblyNode node;
            node.name = summary.id;
            node.shape = session.GetBodyShape(summary.id).value;
            out.roots.push_back(node);
        }
        return out;
    }
    /// Writes the file and reads it again.
    [[nodiscard]] io::AssemblyDocument Back(const io::AssemblyDocument& out) const {
        const auto written = io::WriteModelFile(out, file);
        EXPECT_TRUE(written) << written.error;
        auto read = io::ReadExactFile(file);
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    [[nodiscard]] io::AssemblyDocument There(const std::vector<io::StepAnnotation>& annotations) const {
        io::AssemblyDocument out = Parts();
        out.annotations = annotations;
        return Back(out);
    }
    [[nodiscard]] std::string FileText() const {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    document::DocumentSession session;
    std::string body;
    std::filesystem::path file = std::filesystem::temp_directory_path() /
                                 (std::string("spark3d_") + ::testing::UnitTest::GetInstance()->current_test_info()->name() + ".step");
};

} // namespace spark3d
