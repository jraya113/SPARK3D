// Sizes, tolerances and datums in STEP files.
#include "spark3d/document/document_session.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/step_annotations.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::io;
using document::FeatureNode;
using document::FeatureType;
using kernel::Vec3;

/// A plate of 80 x 50 x 12 with a hole of 10 mm at (20, 15).
class StepAnnotations : public ::testing::Test {
protected:
    StepAnnotations() {
        FeatureNode plate;
        plate.type = FeatureType::Box;
        plate.parameters = {{"dx", 80.0}, {"dy", 50.0}, {"dz", 12.0}};
        const auto made = session.AddFeature(plate);
        EXPECT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
        hole.origin = {20.0, 15.0, 12.0};
        hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", -20.0}};
        const auto cut = session.AddFeature(hole);
        EXPECT_TRUE(cut.ok) << cut.error;
    }
    ~StepAnnotations() override { std::filesystem::remove(file); }

    [[nodiscard]] mbd::Reference Flat(const Vec3& normal) const {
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

    /// Writes the file and reads it again.
    [[nodiscard]] AssemblyDocument There(const std::vector<StepAnnotation>& annotations) const {
        AssemblyDocument out;
        for (const auto& summary : session.ListBodies()) {
            AssemblyNode node;
            node.name = summary.id;
            node.shape = session.GetBodyShape(summary.id).value;
            out.roots.push_back(node);
        }
        out.annotations = annotations;
        const auto written = WriteModelFile(out, file);
        EXPECT_TRUE(written) << written.error;
        auto read = ReadExactFile(file);
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    [[nodiscard]] std::string FileText() const {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    static StepAnnotation Start(StepAnnotation::Kind kind, const char* text, std::vector<kernel::Shape> on) {
        StepAnnotation out;
        out.kind = kind;
        out.text = text;
        out.on = std::move(on);
        out.hasPlane = true;
        out.at = {30.0, -5.0, 25.0};
        out.lines = {{{20.0, -5.0, 12.0}, {30.0, -5.0, 25.0}, {40.0, -5.0, 25.0}}};
        return out;
    }

    document::DocumentSession session;
    std::string body;
    std::filesystem::path file = std::filesystem::temp_directory_path() /
                                 (std::string("spark3d_") + ::testing::UnitTest::GetInstance()->current_test_info()->name() + ".step");
};

TEST_F(StepAnnotations, SizesKeepTheirToleranceAndFaces) {
    const mbd::PartFeatures part(session);
    const auto hole = part.ShapeOf(HoleFace());
    const auto left = part.ShapeOf(Flat({-1.0, 0.0, 0.0}));
    const auto right = part.ShapeOf(Flat({1.0, 0.0, 0.0}));
    auto diameter = Start(StepAnnotation::Kind::Size, "\u00d810 H7", {hole});
    diameter.size.kind = StepSize::Kind::Diameter;
    diameter.size.value = 10.0;
    diameter.size.fit = "H7";
    diameter.size.notes = {"4x"};
    auto length = Start(StepAnnotation::Kind::Size, "80 +0.2 -0.1", {left});
    length.to = {right};
    length.size.value = 80.0;
    length.size.upper = 0.2;
    length.size.lower = -0.1;
    length.size.decimals = 1;
    auto limits = length;
    limits.size.asLimits = true;
    auto exact = Start(StepAnnotation::Kind::Size, "20", {left});
    exact.to = {hole};
    exact.size.value = 20.0;
    exact.size.exact = true;
    auto reference = exact;
    reference.size.exact = false;
    reference.size.reference = true;

    const auto back = There({diameter, length, limits, exact, reference});
    ASSERT_EQ(back.annotations.size(), 5u) << FileText();
    const auto& fit = back.annotations[0];
    EXPECT_EQ(fit.kind, StepAnnotation::Kind::Size);
    EXPECT_EQ(fit.text, "\u00d810 H7");
    EXPECT_EQ(fit.size.kind, StepSize::Kind::Diameter);
    EXPECT_NEAR(fit.size.value, 10.0, 1.0e-9);
    EXPECT_EQ(fit.size.fit, "H7");
    EXPECT_FALSE(fit.size.upper);
    EXPECT_EQ(fit.size.notes, std::vector<std::string>{"4x"});
    ASSERT_EQ(fit.on.size(), 1u);
    EXPECT_TRUE(fit.hasPlane);
    EXPECT_NEAR(fit.at.z, 25.0, 1.0e-9);
    EXPECT_NEAR(fit.right.x, 1.0, 1.0e-9);
    EXPECT_NEAR(fit.up.z, 1.0, 1.0e-9);

    for (const std::size_t i : {1u, 2u}) {
        const auto& size = back.annotations[i].size;
        EXPECT_EQ(size.kind, StepSize::Kind::Distance);
        ASSERT_TRUE(size.upper && size.lower);
        EXPECT_NEAR(size.value + *size.upper, 80.2, 1.0e-9);
        EXPECT_NEAR(size.value + *size.lower, 79.9, 1.0e-9);
        EXPECT_EQ(size.asLimits, i == 2);
        EXPECT_EQ(back.annotations[i].on.size(), 1u);
        EXPECT_EQ(back.annotations[i].to.size(), 1u);
    }
    EXPECT_TRUE(back.annotations[3].size.exact);
    EXPECT_FALSE(back.annotations[3].size.reference);
    EXPECT_TRUE(back.annotations[4].size.reference);
    EXPECT_FALSE(back.annotations[4].size.exact);

    // Other programs need these exactly as the standard has them.
    const auto text = FileText();
    EXPECT_NE(text.find("AP242"), std::string::npos);
    EXPECT_NE(text.find("LIMITS_AND_FITS('H','hole','7','')"), std::string::npos);
    EXPECT_NE(text.find("LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(-0.1)"), std::string::npos);
    EXPECT_NE(text.find("\\X2\\00D8\\X0\\10 H7"), std::string::npos);
}

TEST_F(StepAnnotations, AnglesAreInDegrees) {
    const mbd::PartFeatures part(session);
    auto angle = Start(StepAnnotation::Kind::Size, "90", {part.ShapeOf(Flat({-1.0, 0.0, 0.0}))});
    angle.to = {part.ShapeOf(Flat({0.0, 0.0, 1.0}))};
    angle.size.kind = StepSize::Kind::Angle;
    angle.size.value = 90.0;
    angle.size.upper = 0.5;
    angle.size.lower = -0.5;
    const auto back = There({angle});
    ASSERT_EQ(back.annotations.size(), 1u);
    EXPECT_NEAR(back.annotations[0].size.value, 90.0, 1.0e-6) << FileText();
    EXPECT_NEAR(back.annotations[0].size.upper.value_or(0.0), 0.5, 1.0e-6);
}

TEST_F(StepAnnotations, TolerancesKeepTheirDatums) {
    const mbd::PartFeatures part(session);
    const auto hole = part.ShapeOf(HoleFace());
    const auto a = Start(StepAnnotation::Kind::Datum, "A", {part.ShapeOf(Flat({0.0, 0.0, -1.0}))});
    const auto b = Start(StepAnnotation::Kind::Datum, "B", {part.ShapeOf(Flat({-1.0, 0.0, 0.0}))});
    const auto c = Start(StepAnnotation::Kind::Datum, "C", {part.ShapeOf(Flat({1.0, 0.0, 0.0}))});
    auto position = Start(StepAnnotation::Kind::Tolerance, "position", {hole});
    position.tolerance = {ToleranceKind::Position, true, 0.2, MaterialCondition::Maximum, {{{"A", {}}}, {{"B", MaterialCondition::Least}, {"C", {}}}}};
    auto flat = Start(StepAnnotation::Kind::Tolerance, "flatness", {part.ShapeOf(Flat({0.0, 0.0, 1.0}))});
    flat.tolerance = {ToleranceKind::Flatness, false, 0.05, MaterialCondition::None, {}};

    const auto back = There({position, a, flat, b, c});
    // The last one says that Open CASCADE gives C the sign of B.
    ASSERT_EQ(back.annotations.size(), 6u) << FileText();
    EXPECT_TRUE(back.annotations[5].kind == StepAnnotation::Kind::Text && back.annotations[5].text.empty());
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& datum = back.annotations[i];
        EXPECT_EQ(datum.kind, StepAnnotation::Kind::Datum);
        EXPECT_EQ(datum.text, std::string(1, static_cast<char>('A' + i)));
        EXPECT_EQ(datum.on.size(), 1u);
        EXPECT_TRUE(datum.hasPlane) << datum.text;
    }
    const auto& hold = back.annotations[3].tolerance;
    EXPECT_EQ(hold.kind, ToleranceKind::Position);
    EXPECT_TRUE(hold.diameter);
    EXPECT_NEAR(hold.value, 0.2, 1.0e-9);
    EXPECT_EQ(hold.condition, MaterialCondition::Maximum);
    ASSERT_EQ(hold.datums.size(), 2u);
    ASSERT_EQ(hold.datums[0].size(), 1u);
    EXPECT_EQ(hold.datums[0][0].letter, "A");
    ASSERT_EQ(hold.datums[1].size(), 2u);
    EXPECT_EQ(hold.datums[1][0].letter, "B");
    EXPECT_EQ(hold.datums[1][0].condition, MaterialCondition::Least);
    EXPECT_EQ(hold.datums[1][1].letter, "C");
    EXPECT_EQ(back.annotations[4].tolerance.kind, ToleranceKind::Flatness);
    EXPECT_FALSE(back.annotations[4].tolerance.diameter);
    EXPECT_TRUE(back.annotations[4].tolerance.datums.empty());
}

/// Other programs link a picture to its data apart from the face that it points at.
TEST_F(StepAnnotations, PicturesFindTheirData) {
    const mbd::PartFeatures part(session);
    const auto top = part.ShapeOf(Flat({0.0, 0.0, 1.0}));
    auto datum = Start(StepAnnotation::Kind::Datum, "A", {top});
    datum.hasPlane = false;
    datum.lines.clear();
    auto parallel = Start(StepAnnotation::Kind::Tolerance, "parallel", {part.ShapeOf(Flat({0.0, 0.0, -1.0}))});
    parallel.tolerance = {ToleranceKind::Parallelism, false, 0.05, MaterialCondition::None, {{{"A", {}}}}};
    const auto first = There({datum, parallel, Start(StepAnnotation::Kind::Text, "Simple Datum.1", {top}), Start(StepAnnotation::Kind::Text, "Text.1", {top})});
    ASSERT_EQ(first.annotations.size(), 4u) << FileText();

    std::string text = FileText();
    const auto numberOf = [&text](const std::string& entity) {
        std::smatch found;
        EXPECT_TRUE(std::regex_search(text, found, std::regex("#(\\d+)\\s*=\\s*" + entity))) << entity;
        return found.empty() ? std::string("0") : found[1].str();
    };
    const auto link = [&](const std::string& number, const std::string& data, const std::string& picture) {
        return "#" + number + "=DRAUGHTING_MODEL_ITEM_ASSOCIATION_WITH_PLACEHOLDER('','',#" + data + ",#" + numberOf("(?:\\(\\s*)?DRAUGHTING_MODEL\\(") + ",#" +
               numberOf("DRAUGHTING_CALLOUT\\('" + picture + "'") + ",$);\n";
    };
    const std::string added = link("90001", numberOf("DATUM_FEATURE\\("), "Simple Datum.1") +
                              "#90002=PROPERTY_DEFINITION('semantic text','',#" + numberOf("PRODUCT_DEFINITION_SHAPE\\(") + ");\n" +
                              "#90003=DESCRIPTIVE_REPRESENTATION_ITEM('','2X #{diameter}8');\n" +
                              "#90004=DESCRIPTIVE_REPRESENTATION_ITEM('','DEBURR');\n" +
                              "#90005=REPRESENTATION('',(#90003,#90004),#" + numberOf("\\(\\s*GEOMETRIC_REPRESENTATION_CONTEXT\\(") + ");\n" +
                              "#90006=PROPERTY_DEFINITION_REPRESENTATION(#90002,#90005);\n" + link("90007", "90002", "Text.1") +
                              "#90008=PLANE('',#" + numberOf("AXIS2_PLACEMENT_3D\\(") + ");\n" +
                              "#90009=ANNOTATION_PLANE('',(#" + numberOf("PRESENTATION_STYLE_ASSIGNMENT\\(") + "),#90008,(#" +
                              numberOf("DRAUGHTING_CALLOUT\\('Simple Datum.1'") + "));\n";
    text.insert(text.rfind("ENDSEC;"), added);
    std::ofstream(file, std::ios::binary) << text;

    const auto read = ReadExactFile(file);
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.annotations.size(), 3u);
    const auto& letter = read.value.annotations[0];
    EXPECT_EQ(letter.kind, StepAnnotation::Kind::Datum);
    EXPECT_EQ(letter.text, "A");
    EXPECT_TRUE(letter.hasPlane);
    EXPECT_EQ(letter.on.size(), 1u);
    EXPECT_EQ(read.value.annotations[1].kind, StepAnnotation::Kind::Tolerance);
    EXPECT_EQ(read.value.annotations[2].text, "Note: 2X \u23008\nDEBURR");
}

/// Some files name both sides of a width, all pieces of a hole, or a size without its number.
TEST_F(StepAnnotations, SizesFindTheFacesThatFit) {
    const mbd::PartFeatures part(session);
    const auto left = part.ShapeOf(Flat({-1.0, 0.0, 0.0}));
    const auto right = part.ShapeOf(Flat({1.0, 0.0, 0.0}));
    const auto top = part.ShapeOf(Flat({0.0, 0.0, 1.0}));
    const auto bottom = part.ShapeOf(Flat({0.0, 0.0, -1.0}));
    AssemblyDocument out;
    out.roots.push_back({body, session.GetBodyShape(body).value, {}, false, {}, {}});
    const auto size = [&](std::vector<kernel::Shape> on, std::vector<kernel::Shape> to, double value) {
        StepAnnotation one;
        one.kind = StepAnnotation::Kind::Size;
        one.on = std::move(on);
        one.to = std::move(to);
        one.size.value = value;
        out.annotations.push_back(std::move(one));
    };
    size({left, right}, {}, 80.0);
    size({left}, {top, right}, 80.0);
    size({bottom}, {top}, 0.0);
    size({left, right, top, bottom}, {}, 0.0); // Could be either
    size({left, right}, {}, 70.0);             // Wrong
    StepAnnotation note;
    note.text = std::string(kNoteText) + "DO NOT SCALE";
    note.hasPlane = true;
    note.at = {0.0, 0.0, 60.0};
    out.annotations.push_back(note);

    const auto taken = mbd::ReadFromFile(out, {body}, session, {});
    EXPECT_EQ(taken.leftOut, 2);
    ASSERT_EQ(taken.set.items.size(), 4u);
    EXPECT_NEAR(mbd::Nominal(taken.set.items[0], part).value_or(0.0), 80.0, 1.0e-6);
    EXPECT_NEAR(mbd::Nominal(taken.set.items[1], part).value_or(0.0), 80.0, 1.0e-6);
    EXPECT_NEAR(mbd::Nominal(taken.set.items[2], part).value_or(0.0), 12.0, 1.0e-6);
    const auto& general = taken.set.items[3];
    EXPECT_TRUE(general.on.empty());
    EXPECT_EQ(std::get<mbd::Note>(general.content).text, "DO NOT SCALE");
    const auto tip = mbd::TipOf(general, part);
    EXPECT_NEAR(tip.z + general.offset.z, 60.0, 1.0e-6);
    const auto again = mbd::Parse(mbd::Serialize(taken.set));
    ASSERT_TRUE(again) << again.error;
    EXPECT_EQ(again.value.items.size(), 4u);
}

/// Signs beside the number and the letters, each way.
TEST_F(StepAnnotations, TolerancesKeepTheirSigns) {
    const mbd::PartFeatures part(session);
    const auto hole = part.ShapeOf(HoleFace());
    const auto top = part.ShapeOf(Flat({0.0, 0.0, 1.0}));
    const auto a = Start(StepAnnotation::Kind::Datum, "A", {part.ShapeOf(Flat({0.0, 0.0, -1.0}))});
    const auto start = [&](const char* name, const kernel::Shape& on, ToleranceKind kind) {
        auto out = Start(StepAnnotation::Kind::Tolerance, name, {on});
        out.tolerance.kind = kind;
        out.tolerance.value = 0.1;
        out.tolerance.datums = {{{"A", {}}}};
        return out;
    };
    auto position = start("position", hole, ToleranceKind::Position);
    position.tolerance.diameter = true;
    position.tolerance.condition = MaterialCondition::Maximum;
    position.tolerance.signs = {"(F)", "(ST)", "SEP REQT"};
    position.tolerance.datums = {{{"A", MaterialCondition::Least, {"(F)", "[z]"}}}};
    auto profile = start("profile", top, ToleranceKind::SurfaceProfile);
    profile.tolerance.signs = {"CZ"};
    auto ball = start("ball", hole, ToleranceKind::Position);
    ball.tolerance.diameter = true;
    ball.tolerance.sphere = true;
    const auto back = There({a, position, profile, ball});
    ASSERT_EQ(back.annotations.size(), 4u) << FileText();
    const auto& hold = back.annotations[1].tolerance;
    EXPECT_EQ(hold.condition, MaterialCondition::Maximum);
    EXPECT_EQ(hold.signs, position.tolerance.signs);
    EXPECT_FALSE(hold.allAround || hold.allOver || hold.sphere || hold.projected || hold.largest || hold.runoutAngle);
    ASSERT_EQ(hold.datums.size(), 1u);
    const auto& datum = hold.datums[0].at(0);
    EXPECT_EQ(datum.condition, MaterialCondition::Least);
    EXPECT_EQ(datum.signs, (std::vector<std::string>{"(F)", "[z]"}));
    EXPECT_EQ(back.annotations[2].tolerance.signs, (std::vector<std::string>{"CZ"}));
    EXPECT_TRUE(back.annotations[3].tolerance.sphere);
}

/// What Open CASCADE does not read may not disappear without a word.
TEST_F(StepAnnotations, UnreadTolerancesAreCounted) {
    const mbd::PartFeatures part(session);
    const auto top = part.ShapeOf(Flat({0.0, 0.0, 1.0}));
    const auto datum = Start(StepAnnotation::Kind::Datum, "A", {part.ShapeOf(Flat({0.0, 0.0, -1.0}))});
    auto parallel = Start(StepAnnotation::Kind::Tolerance, "parallel", {top});
    parallel.tolerance = {ToleranceKind::Parallelism, false, 0.05, MaterialCondition::None, {{{"A", {}}}}};
    const auto leftOut = [&](const AssemblyDocument& read) { return mbd::ReadFromFile(read, {}, session, {}).leftOut - static_cast<int>(read.annotations.size()); };
    const auto before = There({datum, parallel});
    ASSERT_EQ(before.annotations.size(), 2u);
    EXPECT_EQ(leftOut(before), 0);

    std::string text = FileText();
    const auto numberOf = [&text](const std::string& entity) {
        std::smatch found;
        EXPECT_TRUE(std::regex_search(text, found, std::regex("#(\\d+)\\s*=\\s*" + entity))) << entity;
        return found.empty() ? std::string("0") : found[1].str();
    };
    std::smatch magnitude;
    ASSERT_TRUE(std::regex_search(text, magnitude, std::regex("GEOMETRIC_TOLERANCE\\(\\s*'[^']*',\\s*'[^']*',\\s*(#\\d+),\\s*(#\\d+)\\)"))) << text;
    // A flatness for each 25 mm, and a datum target with a free outline
    const std::string added = "#90001=(FLATNESS_TOLERANCE()GEOMETRIC_TOLERANCE('Flatness.1',''," + magnitude[1].str() + "," + magnitude[2].str() +
                              ")GEOMETRIC_TOLERANCE_WITH_DEFINED_UNIT(" + magnitude[1].str() + "));\n" +
                              "#90002=DATUM_TARGET('','area',#" + numberOf("PRODUCT_DEFINITION_SHAPE\\(") + ",.T.,'1');\n";
    text.insert(text.rfind("ENDSEC;"), added);
    std::ofstream(file, std::ios::binary) << text;
    const auto read = ReadExactFile(file);
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.annotations.size(), 4u);
    for (const std::size_t i : {2u, 3u}) {
        EXPECT_EQ(read.value.annotations[i].kind, StepAnnotation::Kind::Text);
        EXPECT_TRUE(read.value.annotations[i].text.empty());
    }
}

/// Open CASCADE cannot write such a zone, but other programs do.
TEST_F(StepAnnotations, ProjectedZonesAreRead) {
    const mbd::PartFeatures part(session);
    auto position = Start(StepAnnotation::Kind::Tolerance, "position", {part.ShapeOf(HoleFace())});
    position.tolerance = {ToleranceKind::Position, true, 0.2, MaterialCondition::Maximum, {}};
    static_cast<void>(There({position}));
    std::string text = FileText();
    std::smatch length;
    ASSERT_TRUE(std::regex_search(text, length, std::regex("GEOMETRIC_TOLERANCE\\(\\s*'[^']*',\\s*'[^']*',\\s*(#\\d+),\\s*(#\\d+)\\)")));
    const std::string projected = "PROJECTED_ZONE_DEFINITION($1,()," + length[2].str() + "," + length[1].str() + ")";
    text = std::regex_replace(text, std::regex("RUNOUT_ZONE_DEFINITION\\(\\s*(#\\d+)[^;]*\\)"), projected);
    std::ofstream(file, std::ios::binary) << text;

    const auto read = ReadExactFile(file);
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.annotations.size(), 1u);
    EXPECT_NEAR(read.value.annotations[0].tolerance.projected.value_or(0.0), 0.2, 1.0e-9) << text;

    AssemblyDocument out;
    out.roots.push_back({body, session.GetBodyShape(body).value, {}, false, {}, {}});
    position.tolerance.projected = 20.0;
    position.tolerance.largest = 0.5;
    position.tolerance.signs = {"(F)", "CZ"};
    position.tolerance.datums = {{{"A", MaterialCondition::Least, {"[z]"}, StepSignValue{"(P)", 15.0}}, {"B", {}}}};
    out.annotations = {position};
    const auto taken = mbd::ReadFromFile(out, {body}, session, {});
    ASSERT_EQ(taken.set.items.size(), 1u);
    EXPECT_EQ(mbd::Describe(taken.set.items[0], part), "\u00d80.2(M)(F)(P)20 CZ 0.5 MAX | A(L)[z](P)15-B");
}

/// A target keeps its number and size, and its arrow points at it.
TEST_F(StepAnnotations, DatumTargetsBecomeNotes) {
    const mbd::PartFeatures part(session);
    AssemblyDocument out;
    out.roots.push_back({body, session.GetBodyShape(body).value, {}, false, {}, {}});
    const auto target = [&](StepTarget::Kind kind, int number, const Vec3& at, double length, double width) {
        StepAnnotation one;
        one.kind = StepAnnotation::Kind::Target;
        one.target = {kind, "A", number, length, width, at};
        out.annotations.push_back(std::move(one));
    };
    target(StepTarget::Kind::Circle, 1, {60.0, 10.0, 0.0}, 8.0, 0.0);
    target(StepTarget::Kind::Line, 2, {60.0, 40.0, 0.0}, 12.5, 0.0);
    target(StepTarget::Kind::Rectangle, 3, {5.0, 40.0, 0.0}, 4.0, 6.0);
    target(StepTarget::Kind::Point, 4, {5.0, 40.0, 90.0}, 0.0, 0.0); // Not on the part
    StepAnnotation flat;
    flat.kind = StepAnnotation::Kind::Tolerance;
    flat.on = {part.ShapeOf(Flat({0.0, 0.0, 1.0}))};
    flat.tolerance = {ToleranceKind::Parallelism, false, 0.05, MaterialCondition::None, {{{"A", {}}}}};
    out.annotations.push_back(flat);

    const auto taken = mbd::ReadFromFile(out, {body}, session, {});
    EXPECT_EQ(taken.leftOut, 1);
    ASSERT_EQ(taken.set.items.size(), 4u);
    const std::vector<std::string> texts{"DATUM TARGET A1, \u00d88", "DATUM TARGET A2, 12.5 LONG", "DATUM TARGET A3, 4 X 6"};
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const auto& item = taken.set.items[i];
        EXPECT_EQ(std::get<mbd::Note>(item.content).text, texts[i]);
        ASSERT_EQ(item.on.size(), 1u);
        EXPECT_EQ(item.on[0], Flat({0.0, 0.0, -1.0}));
        const auto tip = mbd::TipOf(item, part);
        const auto& at = *out.annotations[i].target.middle;
        EXPECT_NEAR(std::hypot(tip.x - at.x, tip.y - at.y, tip.z - at.z), 0.0, 1.0e-6);
    }
    for (const auto& finding : mbd::Check(taken.set, part)) {
        EXPECT_EQ(finding.text.find("No face is named"), std::string::npos) << finding.text;
    }
}

/// Everything that can be written on a model, there and back.
TEST_F(StepAnnotations, ADocumentReadsItsOwnFile) {
    using drawing::Characteristic;
    using drawing::Sign;
    using mbd::SizeKind;
    using mbd::SizeTolerance;
    // A second body away from the origin, so that its place counts too.
    FeatureNode block;
    block.type = FeatureType::Box;
    block.origin = {100.0, 20.0, 5.0};
    block.parameters = {{"dx", 30.0}, {"dy", 20.0}, {"dz", 10.0}};
    const auto second = session.AddFeature(block).affectedBodyIds.at(0);

    mbd::AnnotationSet set;
    set.general = mbd::GeneralTolerance::Medium;
    const auto add = [&](std::vector<mbd::Reference> on, decltype(mbd::Annotation::content) content) {
        const mbd::PartFeatures part(session);
        mbd::Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        mbd::Place(item, part, {}, set.textHeight, mbd::Shown(set, part));
        set.items.push_back(std::move(item));
    };
    const auto size = [](SizeKind kind, SizeTolerance tolerance, double upper = 0.0, double lower = 0.0) {
        mbd::Size out;
        out.kind = kind;
        out.tolerance = tolerance;
        out.upper = upper;
        out.lower = lower;
        return out;
    };
    const auto top = Flat({0.0, 0.0, 1.0});
    const auto bottom = Flat({0.0, 0.0, -1.0});
    const auto left = Flat({-1.0, 0.0, 0.0});
    const auto right = Flat({1.0, 0.0, 0.0});
    ASSERT_EQ(left.body, body);
    add({bottom}, Sign(drawing::Datum{"A"}));
    add({left}, Sign(drawing::Datum{"B"}));
    auto fit = size(SizeKind::Diameter, SizeTolerance::Fit);
    fit.prefix = "4x ";
    add({HoleFace()}, fit);
    add({left, HoleFace()}, size(SizeKind::Distance, SizeTolerance::Exact));
    add({left, right}, size(SizeKind::Distance, SizeTolerance::Limits, 0.2, -0.1));
    add({bottom, top}, size(SizeKind::Distance, SizeTolerance::Deviation, 0.0, -0.05));
    add({HoleFace()}, Sign(drawing::GeometricTolerance{Characteristic::Position, true, "0.2(M)", {"A", "B"}}));
    add({top}, Sign(drawing::GeometricTolerance{Characteristic::Parallelism, false, "0.05", {"A"}}));
    add({HoleFace()}, Sign(drawing::GeometricTolerance{Characteristic::Position, true, "0.1(M)(F)", {"A(M)[z]", "B(L)"}}));
    add({top}, Sign(drawing::GeometricTolerance{Characteristic::SurfaceProfile, false, "0.3 CZ", {"A"}}));
    add({top}, mbd::Note{"Break all edges\n0.5 mm"});
    add({top}, Sign(drawing::SurfaceTexture{drawing::SurfaceProcess::Machined, "Ra 1.6"}));
    {
        const mbd::PartFeatures part(session);
        const auto end = std::find_if(part.Faces().begin(), part.Faces().end(), [&](const auto& face) {
            return face.body == second && part.Find(face)->direction.x > 0.999;
        });
        ASSERT_NE(end, part.Faces().end());
        add({*end}, Sign(drawing::GeometricTolerance{Characteristic::Flatness, false, "0.02", {}}));
    }

    AssemblyDocument out;
    for (const auto& summary : session.ListBodies()) {
        AssemblyNode node;
        node.name = summary.id;
        node.shape = session.GetBodyShape(summary.id).value;
        out.roots.push_back(node);
    }
    mbd::AddToFile(set, mbd::PartFeatures(session), {}, out);
    ASSERT_EQ(out.annotations.size(), set.items.size());
    ASSERT_TRUE(WriteModelFile(out, file));
    const auto read = ReadExactFile(file);
    ASSERT_TRUE(read) << read.error;

    document::DocumentSession other;
    std::vector<std::string> bodies;
    for (const auto& part : read.value.roots) {
        FeatureNode imported;
        imported.type = FeatureType::ImportedBody;
        imported.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(part.shape).value);
        bodies.push_back(other.AddFeature(imported).affectedBodyIds.at(0));
    }
    const auto taken = mbd::ReadFromFile(read.value, bodies, other, {});
    EXPECT_EQ(taken.leftOut, 0);
    EXPECT_EQ(taken.set.general, mbd::GeneralTolerance::Medium);
    ASSERT_EQ(taken.set.items.size(), set.items.size());

    const mbd::PartFeatures before(session);
    const mbd::PartFeatures after(other);
    std::vector<std::string> wanted;
    for (const auto& item : set.items) {
        const auto* note = std::get_if<mbd::Note>(&item.content);
        const auto* sign = std::get_if<Sign>(&item.content);
        wanted.push_back(note                                                              ? "Break all edges / 0.5 mm"
                         : sign && std::holds_alternative<drawing::SurfaceTexture>(*sign) ? "Surface texture: Ra 1.6"
                                                                                          : mbd::Describe(item, before));
    }
    std::vector<std::string> got;
    for (const auto& item : taken.set.items) {
        got.push_back(mbd::Describe(item, after));
        // Each stays where it was, on the same face.
        const auto same = std::find_if(set.items.begin(), set.items.end(), [&](const auto& old) {
            const auto a = mbd::TipOf(old, before);
            const auto b = mbd::TipOf(item, after);
            const Vec3 from{a.x + old.offset.x, a.y + old.offset.y, a.z + old.offset.z};
            const Vec3 to{b.x + item.offset.x, b.y + item.offset.y, b.z + item.offset.z};
            const auto& m = before.Find(old.on.front())->middle;
            const auto& n = after.Find(item.on.front())->middle;
            return std::hypot(from.x - to.x, from.y - to.y, from.z - to.z) < 1.0e-6 && std::hypot(m.x - n.x, m.y - n.y, m.z - n.z) < 1.0e-6;
        });
        EXPECT_NE(same, set.items.end()) << got.back();
    }
    std::sort(wanted.begin(), wanted.end());
    std::sort(got.begin(), got.end());
    EXPECT_EQ(got, wanted);

    // A second time, the letters A and B are taken.
    const auto twice = mbd::ReadFromFile(read.value, bodies, other, taken.set);
    std::vector<std::string> texts;
    for (const auto& item : twice.set.items) {
        texts.push_back(mbd::Describe(item, after));
    }
    EXPECT_EQ(std::count(texts.begin(), texts.end(), "C"), 1);
    EXPECT_EQ(std::count(texts.begin(), texts.end(), "D"), 1);
    EXPECT_EQ(std::count(texts.begin(), texts.end(), "0.05 | C"), 1);
}

} // namespace
