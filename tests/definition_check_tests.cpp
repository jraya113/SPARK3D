// What a model without a drawing needs beside its annotations: the list for the inspection, the check whether every face is
// described, the comparison of two revisions, and the annotations that placed parts bring with them.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/mbd/characteristics.hpp"
#include "spark3d/mbd/comparison.hpp"
#include "spark3d/mbd/component_annotations.hpp"
#include "spark3d/mbd/control_check.hpp"
#include "spark3d/mbd/qif_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using drawing::GeometricTolerance;
using drawing::Sign;
using What = drawing::Characteristic;

Size Within(SizeKind kind, double by) {
    Size size;
    size.kind = kind;
    size.tolerance = SizeTolerance::Symmetric;
    size.upper = by;
    return size;
}

/// A plate of 80 x 50 x 12 with a hole of 10 mm.
class DefinitionChecks : public ::testing::Test {
protected:
    DefinitionChecks() {
        document::FeatureNode plate;
        plate.type = document::FeatureType::Box;
        plate.parameters = {{"dx", 80.0}, {"dy", 50.0}, {"dz", 12.0}};
        plateFeature = session.AddFeature(plate).affectedFeatureIds.at(0);
        body = session.ListBodies().at(0).id;
        document::FeatureNode hole;
        hole.type = document::FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Flat({0, 0, 1}).item;
        hole.origin = {20.0, 15.0, 12.0};
        hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", -20.0}};
        EXPECT_TRUE(session.AddFeature(hole).ok);
    }

    [[nodiscard]] static Reference FlatIn(const document::ICommandSession& of, const Vec3& normal) {
        const PartFeatures part(of);
        for (const auto& face : part.Faces()) {
            const auto& d = part.Find(face)->direction;
            if (part.Find(face)->shape == Feature::Shape::Plane && d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999) {
                return face;
            }
        }
        return {};
    }
    [[nodiscard]] Reference Flat(const Vec3& normal) const { return FlatIn(session, normal); }
    [[nodiscard]] Reference Hole() const {
        const PartFeatures part(session);
        return *std::find_if(part.Faces().begin(), part.Faces().end(), [&](const auto& face) { return part.Find(face)->shape == Feature::Shape::Cylinder; });
    }
    int Add(std::vector<Reference> on, decltype(Annotation::content) content) {
        Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        set.items.push_back(std::move(item));
        return set.items.back().id;
    }
    void AddDatums() {
        Add({Flat({0, 0, -1})}, Sign(drawing::Datum{"A"}));
        Add({Flat({-1, 0, 0})}, Sign(drawing::Datum{"B"}));
        Add({Flat({0, -1, 0})}, Sign(drawing::Datum{"C"}));
    }
    [[nodiscard]] FaceControl ControlOf(const Reference& face) const {
        const auto all = CheckControl(set, PartFeatures(session));
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& one) { return one.face == face; });
        EXPECT_NE(found, all.end());
        return found == all.end() ? FaceControl{} : *found;
    }

    document::DocumentSession session;
    std::string body;
    std::string plateFeature;
    AnnotationSet set;
};

TEST_F(DefinitionChecks, NumbersStayWithTheirAnnotations) {
    AddDatums();
    const int height = Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    Size exact = Within(SizeKind::Diameter, 0.1);
    exact.tolerance = SizeTolerance::Exact;
    Add({Hole()}, exact);
    const int place = Add({Hole()}, Sign(GeometricTolerance{What::Position, true, "0.4(M)", {"A", "B", "C"}, {{std::nullopt, true, "0.1", {"A"}}}}));
    EXPECT_EQ(NumberCharacteristics(set), 2) << "Datums and exact sizes are not measured";
    EXPECT_EQ(NumberCharacteristics(set), 0);
    EXPECT_EQ(set.Find(height)->number, 1);
    EXPECT_EQ(set.Find(place)->number, 2);

    std::erase_if(set.items, [&](const auto& item) { return item.id == place; });
    const int flat = Add({Flat({0, 0, 1})}, Sign(GeometricTolerance{What::Flatness, false, "0.05", {}}));
    const auto saved = Parse(Serialize(set));
    ASSERT_TRUE(saved);
    set = saved.value;
    EXPECT_EQ(NumberCharacteristics(set), 1);
    EXPECT_EQ(set.Find(flat)->number, 3) << "The number of one that is gone does not come back";
}

TEST_F(DefinitionChecks, ListSaysWhatMayBeMeasured) {
    AddDatums();
    Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    Add({Hole()}, Sign(GeometricTolerance{What::Position, true, "0.4(M)", {"A", "B", "C"}, {{std::nullopt, true, "0.1", {"A"}}}}));
    Size four = Within(SizeKind::Diameter, 0.2);
    four.prefix = "4X ";
    Add({Hole()}, four);
    NumberCharacteristics(set);
    const auto list = CharacteristicsOf(set, PartFeatures(session));
    ASSERT_EQ(list.size(), 4U);
    EXPECT_EQ(list[0].kind, "Length");
    EXPECT_NEAR(*list[0].lowest, 11.9, 1e-9);
    EXPECT_NEAR(*list[0].highest, 12.1, 1e-9);
    EXPECT_EQ(list[1].number, "2.1");
    EXPECT_EQ(list[1].datums, "A | B | C");
    EXPECT_TRUE(list[1].growsWithSize);
    EXPECT_EQ(list[2].number, "2.2");
    EXPECT_NEAR(*list[2].highest, 0.1, 1e-9);
    EXPECT_FALSE(list[2].growsWithSize);
    EXPECT_EQ(list[3].places, 4);

    const auto rows = InspectionTable(list, {{"Part Number", "0012"}}, 25.4);
    ASSERT_EQ(rows.size(), 7U) << "The part, an empty line, the titles, and four to measure";
    EXPECT_EQ(rows[0][1], "0012");
    EXPECT_EQ(rows[3][5], "0.47244");
    EXPECT_EQ(rows[3][8], "in");
}

TEST_F(DefinitionChecks, QifHasDatumsFeaturesAndCharacteristics) {
    AddDatums();
    Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    const int place = Add({Hole()}, Sign(GeometricTolerance{What::Position, true, "0.4(M)", {"A", "B", "C"}}));
    Add({Flat({0, 0, 1})}, Sign(GeometricTolerance{What::SurfaceProfile, false, "0.2", {"A-B"}, {}, drawing::ToleranceReach::AllOver}));
    Add({Flat({0, 0, 1})}, Sign(drawing::SurfaceTexture{drawing::SurfaceProcess::Machined, "Ra 3.2"}));
    Add({Flat({0, 0, 1})}, Note{"Keep <free> of oil & dust"});
    for (const auto what : {What::Straightness, What::Flatness, What::Roundness, What::Cylindricity, What::LineProfile, What::Angularity, What::Perpendicularity,
                            What::Parallelism, What::Concentricity, What::Symmetry, What::Runout, What::TotalRunout}) {
        Add({Hole()}, Sign(GeometricTolerance{what, false, "0.1", what < What::LineProfile ? std::vector<std::string>{} : std::vector<std::string>{"A"}}));
    }
    Add({Hole()}, Within(SizeKind::Diameter, 0.1));
    Add({Hole()}, Within(SizeKind::Radius, 0.1));
    Add({Flat({0, 0, 1}), Flat({1, 0, 0})}, Within(SizeKind::Angle, 0.5));
    NumberCharacteristics(set);
    const PartFeatures part(session);
    const auto text = QifText(CharacteristicsOf(set, part), set, part, {{"Part Number", "P-1"}, {"Revision", "B"}}, "Plate");
    if (const char* folder = std::getenv("SPARK3D_KEEP_QIF")) { // To check it with the schema, which is not in this repository
        std::ofstream(std::filesystem::path(folder) / "plate.qif") << text;
    }
    const auto count = [&](const std::string& what) {
        int out = 0;
        for (auto at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
            ++out;
        }
        return out;
    };
    EXPECT_EQ(count("<DatumDefinition "), 3);
    EXPECT_EQ(count("<CylinderFeatureNominal "), 1) << "One hole, however often it is named";
    EXPECT_EQ(count("<Diameter>10</Diameter>"), 1);
    EXPECT_EQ(count("<PositionCharacteristicDefinition "), 1);
    EXPECT_EQ(count("<MaterialCondition>MAXIMUM</MaterialCondition>"), 1);
    EXPECT_EQ(count("<Designator>" + std::to_string(set.Find(place)->number) + "</Designator>"), 1);
    EXPECT_EQ(count("<MaxValue>0.1</MaxValue>"), 3);
    EXPECT_EQ(count("<RoughnessAverage>0.0032</RoughnessAverage>"), 1);
    EXPECT_EQ(count("&lt;free&gt; of oil &amp; dust"), 2);
    EXPECT_EQ(count("<ExtentEnum>ALL_OVER</ExtentEnum>"), 1);
    EXPECT_EQ(count("<CompoundDatum n=\"2\">"), 1);
    set.items[1].hidden = true; // B
    const auto later = QifText(CharacteristicsOf(set, part), set, part, {{"Part Number", "P-1"}, {"Revision", "B"}}, "Plate");
    const auto from = [](const std::string& all) { return all.substr(all.find("</QPId>")); }; // Each file has an ID of its own.
    EXPECT_EQ(from(later), from(text)) << "A tolerance that is shown still names it";
    EXPECT_EQ(count("<ModelNumber>P-1</ModelNumber>"), 1);
}

TEST_F(DefinitionChecks, ControlFollowsTheSizesFromTheDatums) {
    EXPECT_EQ(ControlOf(Hole()).control, Control::Open);
    AddDatums();
    EXPECT_EQ(ControlOf(Flat({0, 0, -1})).control, Control::Fully);
    EXPECT_EQ(ControlOf(Flat({0, 0, 1})).control, Control::Open);
    Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    EXPECT_EQ(ControlOf(Flat({0, 0, 1})).control, Control::Fully);

    Add({Hole()}, Within(SizeKind::Diameter, 0.1));
    const auto sized = ControlOf(Hole());
    EXPECT_EQ(sized.control, Control::Partly);
    EXPECT_NE(sized.missing.find("place"), std::string::npos) << sized.missing;
    Add({Flat({-1, 0, 0}), Hole()}, Within(SizeKind::Distance, 0.1));
    EXPECT_EQ(ControlOf(Hole()).control, Control::Partly) << "An axis needs two distances";
    Add({Flat({0, -1, 0}), Hole()}, Within(SizeKind::Distance, 0.1));
    EXPECT_EQ(ControlOf(Hole()).control, Control::Fully);

    Add({Flat({1, 0, 0})}, Sign(GeometricTolerance{What::Perpendicularity, false, "0.1", {"A"}}));
    EXPECT_EQ(ControlOf(Flat({1, 0, 0})).control, Control::Partly) << "Its direction is held, and not its place";
}

TEST_F(DefinitionChecks, PositionAndProfileHoldFaces) {
    AddDatums();
    Add({Hole()}, Within(SizeKind::Diameter, 0.1));
    Add({Hole()}, Sign(GeometricTolerance{What::Position, true, "0.2", {"A", "B", "C"}}));
    EXPECT_EQ(ControlOf(Hole()).control, Control::Fully);
    Add({Flat({1, 0, 0})}, Sign(GeometricTolerance{What::SurfaceProfile, false, "0.5", {"A", "B", "C"}}));
    EXPECT_EQ(ControlOf(Flat({1, 0, 0})).control, Control::Fully);
    EXPECT_EQ(ControlOf(Flat({0, 1, 0})).control, Control::Open);
    Add({Flat({0, 0, 1})}, Sign(GeometricTolerance{What::SurfaceProfile, false, "1", {"A", "B", "C"}, {}, drawing::ToleranceReach::AllOver}));
    const auto all = CheckControl(set, PartFeatures(session));
    EXPECT_TRUE(std::all_of(all.begin(), all.end(), [](const auto& one) { return one.control == Control::Fully; }));
}

TEST_F(DefinitionChecks, AroundHoldsTheWallsOfAFace) {
    AddDatums();
    Add({Flat({0, 0, 1})}, Sign(GeometricTolerance{What::SurfaceProfile, false, "0.5", {"A"}, {}, drawing::ToleranceReach::AllAround}));
    EXPECT_EQ(ControlOf(Flat({1, 0, 0})).control, Control::Fully);
    EXPECT_EQ(ControlOf(Flat({0, 1, 0})).control, Control::Fully);
}

TEST_F(DefinitionChecks, RevisionsDifferInWhatTheySay) {
    using Kind = AnnotationChange::Kind;
    AddDatums();
    const int height = Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    const int note = Add({Flat({0, 0, 1})}, Note{"Deburr"});
    const int flat = Add({Flat({0, 0, 1})}, Sign(GeometricTolerance{What::Flatness, false, "0.05", {}}));
    const auto before = set;
    const PartFeatures part(session);
    EXPECT_TRUE(CompareAnnotations(before, part, set, part).empty());
    set.Find(flat)->offset = {5, 5, 5};
    EXPECT_TRUE(CompareAnnotations(before, part, set, part).empty()) << "Only its place beside the part has changed";

    set.Find(flat)->on = {Flat({1, 0, 0})};
    std::erase_if(set.items, [&](const auto& item) { return item.id == note; });
    std::get<Size>(set.Find(height)->content).upper = 0.2;
    const int fresh = Add({Hole()}, Within(SizeKind::Diameter, 0.1));
    set.notes = "Break sharp edges";
    const auto changes = CompareAnnotations(before, part, set, part);
    ASSERT_EQ(changes.size(), 5U);
    const auto find = [&](Kind kind, int was, int is) {
        return std::any_of(changes.begin(), changes.end(), [&](const auto& c) { return c.kind == kind && c.before == was && c.after == is; });
    };
    EXPECT_TRUE(find(Kind::Added, 0, 0));
    EXPECT_TRUE(find(Kind::Changed, height, height));
    EXPECT_TRUE(find(Kind::Elsewhere, flat, flat));
    EXPECT_TRUE(find(Kind::Added, 0, fresh));
    EXPECT_TRUE(find(Kind::Removed, note, 0));
}

TEST_F(DefinitionChecks, OtherNumbersAreFoundByTheirTexts) {
    AddDatums();
    const auto before = set;
    for (auto& item : set.items) { // As after the way through a STEP file
        item.id += 100;
    }
    const PartFeatures part(session);
    EXPECT_TRUE(CompareAnnotations(before, part, set, part).empty());
}

TEST_F(DefinitionChecks, SizesFollowTheShape) {
    Add({Flat({0, 0, -1}), Flat({0, 0, 1})}, Within(SizeKind::Distance, 0.1));
    document::DocumentSession later;
    ASSERT_TRUE(later.LoadState(session.ExportState()).ok);
    ASSERT_TRUE(later.SetParameter(plateFeature, "dz", 15.0).ok);
    const auto changes = CompareAnnotations(set, PartFeatures(session), set, PartFeatures(later));
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_EQ(changes[0].was, "Size 12 \u00b10.1");
    EXPECT_EQ(changes[0].is, "Size 15 \u00b10.1");
}

TEST_F(DefinitionChecks, PlacedPartsBringTheirAnnotations) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_part_annotations";
    std::filesystem::create_directories(folder);
    const auto path = folder / "plate.spark";
    const auto top = Flat({0, 0, 1});
    Add({top}, Sign(drawing::Datum{"A"}));
    set.items.back().frame = {{1, 0, 0}, {0, 1, 0}};
    set.items.back().offset = {0, 30, 0};
    Add({Hole()}, Within(SizeKind::Diameter, 0.1));
    Add({Flat({1, 0, 0})}, Note{"Not for others"});
    set.items.back().hidden = true;
    ASSERT_TRUE(session.SetRecord(kAnnotationsRecord, Serialize(set)).ok);
    ASSERT_TRUE(document::SaveDocument(session.ExportState(), path).ok);

    document::DocumentSession assembly;
    document::ComponentLibrary library;
    const auto place = [&](const kernel::Plane3& at) {
        document::FeatureNode node;
        node.type = document::FeatureType::Component;
        node.componentFile = document::ComponentFileName(path);
        node.component = library.Load(node.componentFile);
        node.plane = at;
        return assembly.AddFeature(node);
    };
    ASSERT_TRUE(place({{0, 0, 0}, {0, 0, 1}, {1, 0, 0}}).ok);
    ASSERT_TRUE(place({{200, 0, 0}, {1, 0, 0}, {0, 1, 0}}).ok); // Z of the part goes along X, and its X along Y.
    const auto all = ComponentAnnotations(assembly);
    ASSERT_EQ(all.size(), 2U);
    for (const auto& one : all) {
        ASSERT_EQ(one.set.items.size(), 2U) << "Without the hidden one";
        EXPECT_EQ(one.set.items[0].on[0].body, one.body);
    }
    for (const auto& one : ComponentAnnotations(assembly, true)) {
        EXPECT_EQ(one.set.items.size(), 3U) << "Files for others have all";
    }
    const PartFeatures part(assembly);
    const auto near = [](const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < 1e-9; };
    EXPECT_TRUE(near(all[0].set.items[0].offset, {0, 30, 0}));
    EXPECT_TRUE(near(all[1].set.items[0].offset, {0, 0, 30})) << "It turns with the part";
    EXPECT_TRUE(near(all[1].set.items[0].frame.right, {0, 1, 0}));
    EXPECT_TRUE(near(part.Find(all[1].set.items[0].on[0])->direction, {1, 0, 0}));
    const auto shown = ShownOnParts(assembly, part);
    EXPECT_EQ(shown.size(), 4U);
    EXPECT_TRUE(std::all_of(shown.begin(), shown.end(), [](const auto& each) { return each.id == 0; }));

    document::FeatureNode mirror;
    mirror.type = document::FeatureType::Mirror;
    mirror.targetBodyId = all[1].body;
    mirror.parameters = {{document::param::kPlane, static_cast<double>(document::StandardPlane::XZ)}};
    const auto mirrored = assembly.AddFeature(mirror);
    ASSERT_TRUE(mirrored.ok) << mirrored.error;
    const auto hands = ComponentAnnotations(assembly);
    ASSERT_EQ(hands.size(), 3U) << "Also its opposite hand";
    const auto& other = hands[2].set;
    ASSERT_EQ(other.items.size(), 2U);
    const PartFeatures both(assembly);
    const auto& first = all[1].set.items[1]; // The hole
    EXPECT_NEAR(both.Find(other.items[1].on[0])->point.y, -both.Find(first.on[0])->point.y, 1e-6);
    EXPECT_NEAR(both.Find(other.items[1].on[0])->point.z, both.Find(first.on[0])->point.z, 1e-6);
    EXPECT_EQ(Describe(other.items[1], both), "\u00d810 \u00b10.1");
    EXPECT_TRUE(near(other.items[0].offset, {0, 0, 30}));
    const auto toward = drawing::TowardViewer(all[1].set.items[0].frame);
    EXPECT_TRUE(near(drawing::TowardViewer(other.items[0].frame), {toward.x, -toward.y, toward.z})) << "It can be read from the mirrored side";

    std::filesystem::remove_all(folder);
}

} // namespace
