#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimAuditTest, FlagsMissingLevelBadHostZeroVolumeAndDuplicateId) {
    IfcDocument doc("Audit Defect Model");
    doc.AddLevel({"L1", "Level 1", 0.0});
    doc.AddFamilyType({"WT-1", "Basic Wall", "200mm", IfcElementType::Wall, "CMU", 0.2, 3.0, 200.0, "2HR", 0.0});

    doc.AddElement({"W1", "Valid Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "L1", "", "CMU", "WT-1", BimPhase::NewConstruction, {{0, 0, 0}, {5, 0.2, 3}}, {}});
    // Duplicate ID
    doc.AddElement({"W1", "Dup Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "L1", "", "CMU", "WT-1", BimPhase::NewConstruction, {{0, 2, 0}, {5, 2.2, 3}}, {}});
    // Missing level + zero volume + missing type
    doc.AddElement({"B1", "Bad Beam", IfcElementType::Beam, IfcDiscipline::Structure,
                    "NO_LVL", "", "Steel", "", BimPhase::NewConstruction, {{0, 0, 0}, {0, 0, 0}}, {}});
    // Bad host wall
    doc.AddElement({"D1", "Orphan Door", IfcElementType::Door, IfcDiscipline::Architecture,
                    "L1", "NO_WALL", "Wood", "", BimPhase::NewConstruction, {{1, 0, 0}, {2, 0.2, 2}}, {}});

    const auto report = BimModelAudit::RunAudit(doc);
    EXPECT_FALSE(report.IsClean());
    EXPECT_GE(report.errorCount, 4u);
    EXPECT_GE(report.warningCount, 2u);

    const std::string text = BimModelAudit::FormatReportText(report);
    EXPECT_NE(text.find("AUD-DUP-ID"), std::string::npos);
    EXPECT_NE(text.find("AUD-MISSING-LVL"), std::string::npos);
    EXPECT_NE(text.find("AUD-ZERO-VOL"), std::string::npos);
    EXPECT_NE(text.find("AUD-BAD-HOST"), std::string::npos);
    EXPECT_NE(text.find("AUD-NO-TYPE"), std::string::npos);
}

TEST(BimAuditTest, DemoBuildingRunsCleanWithZeroErrors) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto report = BimModelAudit::RunAudit(doc);
    EXPECT_EQ(report.errorCount, 0u);
    EXPECT_EQ(report.elementCount, doc.Elements().size());
    EXPECT_EQ(report.familyTypeCount, doc.FamilyTypes().size());
}

TEST(BimAuditTest, RealFaultsComeFirstAndNamesAreShown) {
    IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    doc.AddElement({"PART_1_x", "Supply Diffuser 1", IfcElementType::Generic, IfcDiscipline::MEP, "LVL_1", "", "", "", BimPhase::NewConstruction, {{1, 1, 2}, {1.3, 1.3, 2.2}}, {}});
    doc.AddElement({"PART_2_x", "Duct 1", IfcElementType::Duct, IfcDiscipline::MEP, "LVL_1", "", "", "", BimPhase::NewConstruction, {{1, 1, 2.2}, {4, 1.3, 2.4}}, {}});
    doc.AddElement({"WALL_x", "Loose Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Brick", "", BimPhase::NewConstruction, {{50, 0, 0}, {55, 0.2, 3}}, {}});
    doc.AddElement({"WALL_y", "Lost Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "NO_LEVEL", "", "Brick", "", BimPhase::NewConstruction, {{50, 5, 0}, {55, 5.2, 3}}, {}});
    const auto issues = BimModelAudit::RunAudit(doc).issues;
    ASSERT_GE(issues.size(), 3u);
    EXPECT_EQ(issues.front().severity, AuditSeverity::Error);
    EXPECT_NE(issues.front().message.find("Lost Wall"), std::string::npos);
    bool isAboutTypes = false;
    for (const auto& each : issues) {
        if (each.severity == AuditSeverity::Info) {
            continue;
        }
        EXPECT_EQ(each.message.find("_x"), std::string::npos) << each.message;
        EXPECT_EQ(each.message.find("exceeds structural"), std::string::npos) << "Frame Check knows more about beams.";
        if (each.code == "AUD-NO-TYPE") {
            isAboutTypes = true;
            EXPECT_NE(each.message.find("Wall"), std::string::npos) << each.message;
        } else {
            EXPECT_FALSE(isAboutTypes) << each.message << " comes after the types.";
        }
    }
    EXPECT_TRUE(isAboutTypes);
}

} // namespace
} // namespace spark3d::bim
