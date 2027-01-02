// Sizes, tolerances and datums on the model, and the check that finds mistakes in them.
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/mbd/advice.hpp"
#include "spark3d/mbd/checks.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using document::FeatureNode;
using document::FeatureType;
using drawing::Characteristic;
using drawing::GeometricTolerance;
using Shape = Feature::Shape;

TEST(Tolerances, FitsHaveTheLimitsOfTheStandard) {
    struct Case {
        const char* fit;
        double size;
        double upper; // Micrometres
        double lower;
    };
    for (const auto& [fit, size, upper, lower] : {
             Case{"H7", 25.0, 21, 0}, Case{"g6", 25.0, -7, -20}, Case{"h6", 25.0, 0, -13}, Case{"p6", 25.0, 35, 22},
             Case{"k6", 25.0, 15, 2}, Case{"f7", 25.0, -20, -41}, Case{"n6", 25.0, 28, 15}, Case{"s6", 25.0, 48, 35},
             Case{"H8", 100.0, 54, 0}, Case{"e8", 50.0, -50, -89}, Case{"d9", 50.0, -80, -142}, Case{"r6", 60.0, 60, 41},
             Case{"r6", 75.0, 62, 43}, Case{"N7", 25.0, -7, -28}, Case{"K7", 25.0, 6, -15}, Case{"P7", 25.0, -14, -35},
             Case{"M7", 25.0, 0, -21}, Case{"H11", 10.0, 90, 0}, Case{"js6", 25.0, 6.5, -6.5}}) {
        const auto limits = FitLimits(fit, size);
        ASSERT_TRUE(limits) << fit << ": " << limits.error;
        EXPECT_NEAR(limits.value.upper * 1000.0, upper, 1.0e-6) << fit << " at " << size;
        EXPECT_NEAR(limits.value.lower * 1000.0, lower, 1.0e-6) << fit << " at " << size;
    }
    for (const char* bad : {"", "7", "H", "H70", "x6", "H7g6", "i6"}) {
        EXPECT_FALSE(FitLimits(bad, 25.0)) << bad;
    }
    EXPECT_FALSE(FitLimits("H7", 600.0));
    EXPECT_FALSE(FitLimits("H7", 0.0));
}

TEST(Tolerances, GeneralOnesDependOnTheSize) {
    EXPECT_DOUBLE_EQ(*GeneralLength(GeneralTolerance::Medium, 5.0), 0.1);
    EXPECT_DOUBLE_EQ(*GeneralLength(GeneralTolerance::Medium, 50.0), 0.3);
    EXPECT_DOUBLE_EQ(*GeneralLength(GeneralTolerance::Fine, 100.0), 0.15);
    EXPECT_DOUBLE_EQ(*GeneralLength(GeneralTolerance::Coarse, 500.0), 2.0);
    EXPECT_FALSE(GeneralLength(GeneralTolerance::None, 50.0));
    EXPECT_FALSE(GeneralLength(GeneralTolerance::Medium, 0.1));
}

/// A plate of 80 x 50 x 12 with a hole of 10 mm at (20, 15).
class Annotations : public ::testing::Test {
protected:
    Annotations() {
        FeatureNode plate;
        plate.type = FeatureType::Box;
        plate.name = "Plate";
        plate.parameters = {{"dx", 80.0}, {"dy", 50.0}, {"dz", 12.0}};
        const auto made = session.AddFeature(plate);
        EXPECT_TRUE(made.ok) << made.error;
        plateFeature = made.affectedFeatureIds.at(0);
        body = made.affectedBodyIds.at(0);
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.name = "Hole";
        hole.targetBodyId = body;
        hole.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
        hole.origin = {20.0, 15.0, 12.0};
        hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", -20.0}};
        const auto cut = session.AddFeature(hole);
        EXPECT_TRUE(cut.ok) << cut.error;
    }

    [[nodiscard]] Reference Flat(const Vec3& normal) const {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            const auto* feature = part.Find(face);
            const auto& d = feature->direction;
            if (feature->shape == Shape::Plane && d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999) {
                return face;
            }
        }
        ADD_FAILURE() << "No such face";
        return {};
    }
    [[nodiscard]] Reference HoleFace() const {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (part.Find(face)->shape == Shape::Cylinder) {
                return face;
            }
        }
        ADD_FAILURE() << "No hole";
        return {};
    }

    Annotation& Add(std::vector<Reference> on, decltype(Annotation::content) content, const Sight& sight = {}) {
        const PartFeatures part(session);
        Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        Place(item, part, sight, set.textHeight, Shown(set, part));
        set.items.push_back(std::move(item));
        return set.items.back();
    }
    Annotation& AddTolerance(const Reference& on, Characteristic what, const char* value, std::vector<std::string> datums = {}, bool diameter = false) {
        return Add({on}, drawing::Sign(GeometricTolerance{what, diameter, value, std::move(datums)}));
    }
    Annotation& AddDatum(const Reference& on, const char* letter) { return Add({on}, drawing::Sign(drawing::Datum{letter})); }

    /// The errors and warnings about an annotation, without those about the faces of the part.
    [[nodiscard]] std::vector<std::string> Problems(int id, Finding::Level upTo = Finding::Level::Warning) const {
        std::vector<std::string> out;
        for (const auto& finding : Check(set, PartFeatures(session))) {
            if (finding.annotation == id && finding.level <= upTo) {
                out.push_back(finding.text);
            }
        }
        return out;
    }
    void ExpectProblem(int id, const char* text) const {
        const auto all = Problems(id);
        EXPECT_TRUE(std::any_of(all.begin(), all.end(), [&](const auto& each) { return each.find(text) != std::string::npos; }))
            << "Missing: " << text << (all.empty() ? "" : "\nFound: " + all.front());
    }

    document::DocumentSession session;
    std::string body;
    std::string plateFeature;
    AnnotationSet set;
};

TEST_F(Annotations, KnowsWhatTheFacesAre) {
    const PartFeatures part(session);
    EXPECT_EQ(part.Faces().size(), 7U);
    const auto* hole = part.Find(HoleFace());
    EXPECT_TRUE(hole->inside);
    EXPECT_DOUBLE_EQ(hole->radius, 5.0);
    EXPECT_NEAR(part.Find(Flat({0.0, 0.0, 1.0}))->middle.z, 12.0, 1.0e-9);
    EXPECT_EQ(part.Find({body, "no such face", false}), nullptr);
    EXPECT_EQ(PossibleSizes({HoleFace()}, part), (std::vector{SizeKind::Diameter, SizeKind::Radius}));
    EXPECT_EQ(PossibleSizes({Flat({0, 0, 1}), Flat({0, 0, -1})}, part), std::vector{SizeKind::Distance});
    EXPECT_EQ(PossibleSizes({Flat({0, 0, 1}), Flat({1, 0, 0})}, part), std::vector{SizeKind::Angle});
    EXPECT_EQ(PossibleSizes({HoleFace(), Flat({1, 0, 0})}, part), std::vector{SizeKind::Distance});
    EXPECT_TRUE(PossibleSizes({HoleFace(), Flat({0, 0, 1})}, part).empty());
    EXPECT_TRUE(PossibleSizes({Flat({0, 0, 1})}, part).empty());
    Annotation flat;
    flat.on = {Flat({0, 0, 1})};
    flat.content = Size{};
    EXPECT_FALSE(Nominal(flat, part)) << "One flat face has no length";
}

TEST_F(Annotations, MeasureTheModelAndAreDrawn) {
    set.general = GeneralTolerance::Medium;
    Size fit;
    fit.kind = SizeKind::Diameter;
    fit.tolerance = SizeTolerance::Fit;
    Add({HoleFace()}, fit, {{0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}});
    Size exact;
    exact.tolerance = SizeTolerance::Exact;
    Add({HoleFace(), Flat({-1, 0, 0})}, exact, {{0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}});
    Add({Flat({0, 0, 1}), Flat({0, 0, -1})}, Size{});
    Size angle;
    angle.kind = SizeKind::Angle;
    Add({Flat({0, 0, 1}), Flat({1, 0, 0})}, angle);
    // Seen from the side, a hole keeps its true diameter.
    Add({HoleFace()}, fit, {{0.0, -1.0, 0.0}, {0.0, 0.0, 1.0}});

    const PartFeatures part(session);
    const double expected[] = {10.0, 20.0, 12.0, 90.0, 10.0};
    const char* texts[] = {"\u00d810 H7 (10.000-10.015)", "[20]", "12", "90\u00b0", "\u00d810 H7 (10.000-10.015)"};
    const auto shown = Shown(set, part);
    ASSERT_EQ(shown.size(), 5U);
    for (std::size_t i = 0; i < shown.size(); ++i) {
        EXPECT_NEAR(Nominal(set.items[i], part).value_or(-1.0), expected[i], 1.0e-9) << i;
        EXPECT_EQ(Describe(set.items[i], part), texts[i]);
        const auto drawn = drawing::DrawAnnotation(shown[i]);
        EXPECT_TRUE(drawn.lost.empty()) << i;
        EXPECT_FALSE(drawn.strokes.empty()) << i;
        EXPECT_FALSE(drawn.labels.empty()) << i;
        EXPECT_NEAR(drawing::ShownValue(shown[i]).value_or(-1.0), expected[i], 1.0e-9) << i;
    }
    EXPECT_EQ(Describe(set.items[0], part, drawing::DimensionStandard::Iso), "\u00d810 H7 +0.015/0");
    // Faces the viewer who placed it, with the text upright.
    EXPECT_GT(drawing::TowardViewer(set.items[0].frame).z, 0.999);
    EXPECT_LT(drawing::TowardViewer(set.items[4].frame).y, -0.999);
    EXPECT_GT(set.items[4].frame.up.z, 0.999);
    // The text is outside of the part.
    EXPECT_GT(std::abs(Shown(set, part)[2].at.x - 40.0), 40.0);
}

TEST_F(Annotations, FollowTheModelAndSurviveSaving) {
    Size size;
    size.tolerance = SizeTolerance::Symmetric;
    size.upper = 0.05;
    Add({Flat({0, 0, 1}), Flat({0, 0, -1})}, size);
    AddDatum(Flat({0, 0, -1}), "A");
    AddTolerance(HoleFace(), Characteristic::Perpendicularity, "0.05", {"A"}, true);
    Add({Flat({0, 0, 1})}, Note{"Break all\nsharp edges"});
    drawing::Weld weld;
    weld.other = drawing::WeldSign{drawing::WeldKind::V, "8", "", "60\u00b0", "2", drawing::WeldContour::Flush, "G"};
    weld.standard = drawing::WeldStandard::Iso;
    Add({Flat({1, 0, 0})}, drawing::Sign(weld));
    set.items.back().hidden = true;
    set.general = GeneralTolerance::WeldedB;
    ASSERT_TRUE(session.SetRecord(kAnnotationsRecord, Serialize(set)).ok);
    ASSERT_TRUE(session.SetParameter(plateFeature, "dz", 15.0).ok);

    // Through a file and back.
    const auto text = document::SerializeDocument(session.ExportState());
    const auto state = document::ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    document::DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    const auto again = Parse(opened.Record(kAnnotationsRecord));
    ASSERT_TRUE(again) << again.error;
    EXPECT_EQ(Serialize(again.value), Serialize(set));
    const PartFeatures part(opened);
    EXPECT_NEAR(*Nominal(again.value.items[0], part), 15.0, 1.0e-9);
    EXPECT_NEAR(TipOf(again.value.items[3], part).z, 15.0, 1.0e-9) << "The arrow stays on the face";
    EXPECT_EQ(Shown(again.value, part).size(), 4U) << "One is hidden";

    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.Record(kAnnotationsRecord).empty());
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.Record(kAnnotationsRecord), Serialize(set));
}

TEST_F(Annotations, RefuseDamagedFiles) {
    EXPECT_TRUE(Parse(""));
    for (const char* bad : {"{", "[]", "{}", R"({"version":99,"nextId":1,"textHeight":3.5,"general":"none","items":[]})",
                            R"({"version":1,"nextId":1,"textHeight":0,"general":"none","items":[]})",
                            R"({"version":1,"nextId":1,"textHeight":3.5,"general":"nonsense","items":[]})",
                            R"({"version":1,"nextId":1,"textHeight":3.5,"general":"none","items":[{"id":5}]})"}) {
        EXPECT_FALSE(Parse(bad)) << bad;
    }
}

TEST_F(Annotations, AreShownInTheViewsThatTheyFace) {
    Size diameter;
    diameter.kind = SizeKind::Diameter;
    Add({HoleFace()}, diameter, {{0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}});
    Add({Flat({0, 0, 1}), Flat({0, 0, -1})}, Size{});
    const drawing::Model model({{body, session.GetBodyShape(body).value, {}}}, Shown(set, PartFeatures(session)));
    auto sheet = drawing::NewDrawing();
    drawing::View top;
    top.frame = drawing::FrameOf(drawing::StandardView::Top);
    top.scale = 0.5;
    top.at = {100.0, 100.0};
    drawing::AddView(sheet, sheet.sheets[0], top);
    const auto labels = [&]() {
        std::vector<std::string> out;
        for (const auto& label : drawing::Compose(sheet, 0, model, {}).labels) {
            if (label.owner != 0) {
                out.push_back(label.text);
            }
        }
        return out;
    };
    EXPECT_TRUE(labels().empty());
    sheet.sheets[0].views[0].annotations = true;
    EXPECT_EQ(labels(), std::vector<std::string>{"\u00d810"});
    sheet.sheets[0].views[0].frame = drawing::FrameOf(drawing::StandardView::Front);
    EXPECT_EQ(labels(), std::vector<std::string>{"12"});
}

TEST_F(Annotations, MeshesHaveNoFeatures) {
    const auto mesh = kernel::MakeMeshShape({{{0, 0, 0}, {9, 0, 0}, {0, 9, 0}, {0, 0, 9}}, {{{0, 2, 1}}, {{0, 1, 3}}, {{1, 2, 3}}, {{0, 3, 2}}}});
    ASSERT_TRUE(mesh.ok) << mesh.error;
    FeatureNode node;
    node.type = FeatureType::ImportedBody;
    node.name = "Mesh";
    node.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(mesh.value).value);
    const auto made = session.AddFeature(node);
    ASSERT_TRUE(made.ok) << made.error;
    const auto id = made.affectedBodyIds.at(0);
    const auto faces = session.ListFaces(id);
    const PartFeatures part(session);
    for (const auto& face : faces) {
        EXPECT_EQ(part.Find({id, face.id, false}), nullptr);
    }
    EXPECT_NE(part.Find(Flat({0.0, 0.0, 1.0})), nullptr) << "The plate beside it still has them";
}

TEST_F(Annotations, CheckAcceptsAGoodPart) {
    set.general = GeneralTolerance::Medium;
    AddDatum(Flat({0, 0, -1}), "A");
    AddDatum(Flat({-1, 0, 0}), "B");
    AddDatum(Flat({0, -1, 0}), "C");
    AddTolerance(Flat({0, 0, -1}), Characteristic::Flatness, "0.02");
    AddTolerance(HoleFace(), Characteristic::Position, "0.1(M)", {"A", "B", "C"}, true);
    AddTolerance(HoleFace(), Characteristic::Perpendicularity, "0.05", {"A"}, true);
    AddTolerance(Flat({0, 0, 1}), Characteristic::Parallelism, "0.05", {"A"});
    Size fit;
    fit.kind = SizeKind::Diameter;
    fit.tolerance = SizeTolerance::Fit;
    Add({HoleFace()}, fit);
    Size exact;
    exact.tolerance = SizeTolerance::Exact;
    Add({HoleFace(), Flat({-1, 0, 0})}, exact);
    Add({Flat({1, 0, 0}), Flat({-1, 0, 0})}, Size{});
    for (const auto& finding : Check(set, PartFeatures(session))) {
        EXPECT_EQ(finding.level, Finding::Level::Hint) << finding.annotation << ": " << finding.text;
    }
}

TEST_F(Annotations, GeneralTolerancesCanFollowTheDecimals) {
    set.general = GeneralTolerance::ByDecimals;
    set.byDecimals = {{0.0, 0.3, 0.1, 0.02}, 0.5};
    Size size;
    EXPECT_FALSE(LimitsOf(size, 12.0, set, 1.0)) << "Nothing is said about whole numbers";
    EXPECT_EQ(LimitsOf(size, 12.5, set, 1.0), (Limits{0.3, -0.3}));
    EXPECT_EQ(LimitsOf(size, 12.25, set, 1.0), (Limits{0.1, -0.1}));
    EXPECT_EQ(LimitsOf(size, 25.4, set, 25.4), (Limits{0.02, -0.02})) << "1.000 has three";
    size.kind = SizeKind::Angle;
    EXPECT_EQ(LimitsOf(size, 45.0, set, 1.0), (Limits{0.5, -0.5}));
    EXPECT_EQ(GeneralNote(set, 1.0), "X.X \u00b10.3; X.XX \u00b10.1; X.XXX \u00b10.02; ANGLES \u00b10.5\u00b0");
    set.byDecimals.lengths = {0.0, 0.0, 0.254, 0.127};
    EXPECT_EQ(GeneralNote(set, 25.4), ".XX \u00b1.01; .XXX \u00b1.005; ANGLES \u00b10.5\u00b0");

    const auto read = Parse(Serialize(set));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.byDecimals, set.byDecimals);
    EXPECT_EQ(read.value.general, set.general);
    EXPECT_EQ(read.value.standard, drawing::DimensionStandard::Asme);
    std::string old = Serialize(set);
    const std::string own = "\"standard\":\"asme\",";
    ASSERT_NE(old.find(own), std::string::npos);
    old.erase(old.find(own), own.size());
    EXPECT_EQ(Parse(old).value.standard, drawing::DimensionStandard::Iso) << "Older annotations keep their look";
    EXPECT_EQ(Parse("").value.standard, drawing::DimensionStandard::Asme);
}

TEST_F(Annotations, CheckKnowsTheRowsOfAFrame) {
    AddDatum(Flat({0, 0, -1}), "A");
    AddDatum(Flat({-1, 0, 0}), "B");
    const auto add = [&](GeometricTolerance frame) { return Add({HoleFace()}, drawing::Sign(std::move(frame))).id; };
    GeometricTolerance good{Characteristic::Position, true, "0.5(M)", {"A", "B"}};
    good.more = {{std::nullopt, true, "0.1(M)", {"A"}}};
    const auto isAboutRows = [](const std::string& text) { return text.find("row") != std::string::npos; };
    const auto fine = Problems(add(good));
    EXPECT_TRUE(std::none_of(fine.begin(), fine.end(), isAboutRows));
    auto bad = good;
    bad.more[0].value = "0.6(M)";
    ExpectProblem(add(bad), "less than the one above");
    bad = good;
    bad.more[0].datums = {"B"};
    ExpectProblem(add(bad), "repeats the datums");
    bad = good;
    bad.reach = drawing::ToleranceReach::AllAround;
    ExpectProblem(add(bad), "Only a profile goes all around");
    const int old = AddTolerance(HoleFace(), Characteristic::Concentricity, "0.1", {"A"}, true).id;
    ExpectProblem(old, "no longer has this tolerance");
}

TEST_F(Annotations, CheckFindsMistakes) {
    const auto bottom = Flat({0, 0, -1});
    const auto top = Flat({0, 0, 1});
    const auto side = Flat({1, 0, 0});
    AddDatum(bottom, "A");
    ExpectProblem(AddDatum(side, "A").id, "already names another face");
    ExpectProblem(AddTolerance(top, Characteristic::Flatness, "0.1", {"A"}).id, "no datum");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "0.1").id, "needs a datum");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "0.1", {"Z"}).id, "No face is named datum Z");
    ExpectProblem(AddTolerance(top, Characteristic::Perpendicularity, "0.1", {"A"}).id, "not square to datum A");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "0", {"A"}).id, "larger than zero");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "abc", {"A"}).id, "needs a number");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "0.1", {"A"}, true).id, "round zone");
    ExpectProblem(AddTolerance(top, Characteristic::Position, "0.1", {"A"}).id, "profile of a surface");
    ExpectProblem(AddTolerance(top, Characteristic::Cylindricity, "0.1").id, "belongs to a cylinder");
    ExpectProblem(AddTolerance(top, Characteristic::Flatness, "0.1(M)").id, "letter in a circle");
    ExpectProblem(AddTolerance(HoleFace(), Characteristic::Runout, "0.1", {"A"}).id, "must be an axis");
    ExpectProblem(AddTolerance(HoleFace(), Characteristic::Perpendicularity, "0.1", {"A(M)"}, true).id, "needs a datum with a size");
    ExpectProblem(AddTolerance(bottom, Characteristic::Parallelism, "0.1", {"A"}).id, "itself");

    Size wrongFit;
    wrongFit.kind = SizeKind::Diameter;
    wrongFit.tolerance = SizeTolerance::Fit;
    wrongFit.fit = "g6";
    ExpectProblem(Add({HoleFace()}, wrongFit).id, "This is a hole");
    wrongFit.fit = "H99";
    ExpectProblem(Add({HoleFace()}, wrongFit).id, "cannot be used");
    ExpectProblem(Add({top, bottom}, Size{}).id, "no general tolerance");
    Size turned;
    turned.tolerance = SizeTolerance::Deviation;
    turned.upper = -0.2;
    ExpectProblem(Add({top, bottom}, turned).id, "above the lower one");
    Size exact;
    exact.tolerance = SizeTolerance::Exact;
    ExpectProblem(Add({side, Flat({-1, 0, 0})}, exact).id, "nothing says how far");
    Annotation& lost = AddDatum(top, "D");
    lost.on[0].item = "gone";
    ExpectProblem(lost.id, "no longer in the model");
    ExpectProblem(0, "there is no general tolerance");
}

TEST_F(Annotations, CheckComparesTolerancesOnOneFace) {
    const auto top = Flat({0, 0, 1});
    AddDatum(Flat({0, 0, -1}), "A");
    AddDatum(Flat({-1, 0, 0}), "B");
    Size thickness;
    thickness.tolerance = SizeTolerance::Symmetric;
    thickness.upper = 0.05;
    Add({top, Flat({0, 0, -1})}, thickness);
    ExpectProblem(AddTolerance(top, Characteristic::Flatness, "0.1").id, "may only be off by 0.1 in all");
    set.items.pop_back();
    const int flat = AddTolerance(top, Characteristic::Flatness, "0.06").id;
    EXPECT_TRUE(Problems(flat).empty());
    AddTolerance(top, Characteristic::Parallelism, "0.05", {"A"});
    ExpectProblem(flat, "already allows only 0.05");
    ExpectProblem(AddTolerance(top, Characteristic::Parallelism, "0.02", {"A"}).id, "already has a tolerance of this kind");
    Size place;
    place.tolerance = SizeTolerance::Symmetric;
    Add({HoleFace(), Flat({-1, 0, 0})}, place);
    ExpectProblem(AddTolerance(HoleFace(), Characteristic::Position, "0.1", {"A", "B"}, true).id, "Make that size exact");
}

TEST_F(Annotations, AdviceForAPlateHasDatumsFormsAndTheHole) {
    const PartFeatures part(session);
    const auto textOf = [](const Advice& advice) {
        const auto& sign = std::get<drawing::Sign>(advice.item.content);
        if (const auto* datum = std::get_if<drawing::Datum>(&sign)) {
            return "datum " + datum->letter;
        }
        const auto& tolerance = std::get<GeometricTolerance>(sign);
        std::string out = std::to_string(static_cast<int>(tolerance.characteristic)) + " " + tolerance.value;
        for (const auto& letter : tolerance.datums) {
            out += " " + letter;
        }
        return out;
    };
    const auto name = [](Characteristic c) { return std::to_string(static_cast<int>(c)); };
    const auto advice = SuggestTolerances(set, part, body, {});
    std::vector<std::string> texts;
    for (const auto& each : advice) {
        texts.push_back(textOf(each));
        EXPECT_FALSE(each.reason.empty());
    }
    // 80 x 50 x 12 with one hole of 10. The tables of ISO 2768-2, class K: flat within 0.2 up to 100 mm, square within 0.4.
    EXPECT_EQ(texts, (std::vector<std::string>{"datum A", "datum B", "datum C", name(Characteristic::Flatness) + " 0.2", name(Characteristic::Perpendicularity) + " 0.4 A",
                                               name(Characteristic::Perpendicularity) + " 0.4 A", name(Characteristic::Parallelism) + " 0.2 A", name(Characteristic::Position) + " 0.2 A B C"}));

    // They agree with each other, and a second time there is nothing left to say.
    for (const auto& each : advice) {
        auto item = each.item;
        item.id = set.nextId++;
        set.items.push_back(item);
    }
    const auto shown = Shown(set, part);
    for (std::size_t i = 0; i < shown.size(); ++i) {
        for (std::size_t k = i + 1; k < shown.size(); ++k) {
            const auto apart = std::hypot(shown[i].at.x - shown[k].at.x, shown[i].at.y - shown[k].at.y, shown[i].at.z - shown[k].at.z);
            EXPECT_GT(apart, 2.0 * set.textHeight) << texts[i] << " lies on " << texts[k];
        }
    }
    for (const auto& finding : Check(set, part)) {
        EXPECT_NE(finding.level, Finding::Level::Error) << finding.text;
    }
    EXPECT_TRUE(SuggestTolerances(set, part, body, {}).empty());
    EXPECT_TRUE(SuggestTolerances({}, part, "no such body", {}).empty());
}

TEST_F(Annotations, AdviceForEqualHolesIsOneTolerance) {
    document::FeatureNode hole;
    hole.type = document::FeatureType::Hole;
    hole.targetBodyId = body;
    hole.targetFaceId = Flat({0, 0, 1}).item;
    hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetV", 20.0}};
    ASSERT_TRUE(session.AddFeature(hole).ok);
    const PartFeatures part(session);
    const auto advice = SuggestTolerances(set, part, body, {});
    ASSERT_FALSE(advice.empty());
    EXPECT_EQ(advice.back().item.also.size(), 1U) << "The reason speaks of both holes";
    EXPECT_NE(advice.back().reason.find("2 holes"), std::string::npos) << advice.back().reason;
    for (const auto& each : advice) {
        set.items.push_back(each.item);
        set.items.back().id = set.nextId++;
    }
    EXPECT_TRUE(SuggestTolerances(set, part, body, {}).empty());
}

} // namespace
