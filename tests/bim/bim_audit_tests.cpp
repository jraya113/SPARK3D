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

} // namespace
} // namespace spark3d::bim
