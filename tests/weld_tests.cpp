// Welds that weld symbols stand for: where they are, how long and how heavy.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/welds.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using document::FeatureNode;
using document::FeatureType;
using drawing::Weld;
using drawing::WeldKind;
using drawing::WeldSign;
using Shape = Feature::Shape;

constexpr double kPi = 3.14159265358979323846;

class Welds : public ::testing::Test {
protected:
    std::string Add(FeatureType type, const Vec3& origin, const std::map<std::string, double>& parameters) {
        FeatureNode node;
        node.type = type;
        node.name = "Part";
        node.origin = origin;
        node.parameters = parameters;
        const auto made = session.AddFeature(node);
        EXPECT_TRUE(made.ok) << made.error;
        return made.ok ? made.affectedBodyIds.at(0) : std::string();
    }
    std::string Box(const Vec3& origin, const Vec3& size) {
        return Add(FeatureType::Box, origin, {{"dx", size.x}, {"dy", size.y}, {"dz", size.z}});
    }
    /// The flat face of a body that looks this way, or its round face for a zero vector.
    Reference Face(const std::string& body, const Vec3& normal) const {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            const auto* feature = part.Find(face);
            const auto& d = feature->direction;
            const bool wantsRound = normal.x == 0.0 && normal.y == 0.0 && normal.z == 0.0;
            if (face.body == body && (wantsRound ? feature->shape == Shape::Cylinder
                                                 : feature->shape == Shape::Plane && d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999)) {
                return face;
            }
        }
        ADD_FAILURE() << "No such face";
        return {};
    }
    static Weld Fillet(const std::string& size, const std::string& length = {}) {
        Weld weld;
        weld.arrow = WeldSign{};
        weld.arrow->size = size;
        weld.arrow->length = length;
        return weld;
    }
    drawing::ModelWeld Make(const Weld& weld, const std::vector<Reference>& on) const {
        return WeldOf(weld, on, PartFeatures(session));
    }
    void ExpectWeld(const drawing::ModelWeld& weld, double length, double volume) const {
        EXPECT_EQ(weld.problem, "");
        EXPECT_NEAR(weld.length, length, 1.0e-3);
        EXPECT_NEAR(weld.volume, volume, 1.0e-3 * volume);
    }

    document::DocumentSession session;
};

/// A plate with a wall across it.
class WeldedWall : public Welds {
protected:
    WeldedWall()
        : plate(Box({0, 0, 0}, {100, 60, 10}))
        , wall(Box({10, 26, 10}, {80, 8, 40}))
        , faces{Face(plate, {0, 0, 1}), Face(wall, {0, -1, 0})} {}

    std::string plate;
    std::string wall;
    std::vector<Reference> faces;
};

TEST(WeldTexts, SizesAndLengthsAreRead) {
    EXPECT_EQ(PiecesOf(""), WeldPieces{});
    EXPECT_EQ(PiecesOf("30"), (WeldPieces{30, 0, 0}));
    EXPECT_EQ(PiecesOf("30-60"), (WeldPieces{30, 60, 0}));
    EXPECT_EQ(PiecesOf("3x30 (60)"), (WeldPieces{30, 90, 3}));
    EXPECT_EQ(PiecesOf("3\u00d730(60)"), (WeldPieces{30, 90, 3}));
    for (const char* wrong : {"long", "60-30", "-5", "3x30", "2.5x30(60)", "30-", "1e999"}) {
        EXPECT_FALSE(PiecesOf(wrong)) << wrong;
    }
    EXPECT_DOUBLE_EQ(LegsOf("6,5", 0.5 * kPi)->second, 6.5);
    EXPECT_DOUBLE_EQ(LegsOf("z6 x z8", 0.5 * kPi)->second, 8.0);
    EXPECT_NEAR(LegsOf("a4", 0.5 * kPi)->first, 4.0 * std::sqrt(2.0), 1.0e-9);
    for (const char* wrong : {"", "a", "0", "6x", "6 mm", "big"}) {
        EXPECT_FALSE(LegsOf(wrong, 0.5 * kPi)) << wrong;
    }
}

TEST(WeldTexts, TheTailSaysHowManyPlaces) {
    struct Case {
        const char* tail;
        const char* text;
        int places;
    };
    for (const auto& [tail, text, places] : std::initializer_list<Case>{{"TYP 4 PLACES", "", 4},
                                                                        {"INNER SIDES TYP 4 PLACES", "INNER SIDES", 4},
                                                                        {"135, typ. 12 plcs", "135", 12},
                                                                        {"4 PL", "", 4},
                                                                        {"135", "135", 1},
                                                                        {"TYP", "TYP", 1},
                                                                        {"4 PLATES", "4 PLATES", 1},
                                                                        {"0 PLACES", "0 PLACES", 1},
                                                                        {"", "", 1}}) {
        const auto split = drawing::SplitTail(tail);
        EXPECT_EQ(split.text, text) << tail;
        EXPECT_EQ(split.places, places) << tail;
    }
    EXPECT_EQ(drawing::JoinTail({"INNER SIDES", 4}), "INNER SIDES TYP 4 PLACES");
    EXPECT_EQ(drawing::JoinTail({"", 4}), "TYP 4 PLACES");
    EXPECT_EQ(drawing::JoinTail({"135", 1}), "135");
}

TEST(WeldTexts, GroovesHaveAnArea) {
    WeldSign sign{WeldKind::V, "10 (12)", "", "60\u00b0", "2", {}, {}};
    EXPECT_NEAR(*GrooveArea(sign), 100.0 * std::tan(kPi / 6.0) + 20.0, 1.0e-9);
    sign.kind = WeldKind::Bevel;
    sign.angle = "45";
    EXPECT_NEAR(*GrooveArea(sign), 70.0, 1.0e-9);
    sign.kind = WeldKind::Square;
    EXPECT_NEAR(*GrooveArea(sign), 20.0, 1.0e-9);
    sign.kind = WeldKind::U;
    EXPECT_FALSE(GrooveArea(sign)) << "The symbol does not give the radius";
}

TEST_F(WeldedWall, FilletRunsAlongTheJoint) {
    const auto weld = Make(Fillet("6"), faces);
    ExpectWeld(weld, 80.0, 0.5 * 36.0 * 80.0);
    ASSERT_EQ(weld.beads.size(), 1U);
    ASSERT_TRUE(weld.middle);
    EXPECT_NEAR(weld.middle->x, 50.0, 1.0e-6);
    EXPECT_NEAR(weld.middle->y, 26.0, 1.0e-6);
    EXPECT_NEAR(weld.middle->z, 10.0, 1.0e-6);
    // The bead lies against both parts and in neither.
    for (const auto& body : {plate, wall}) {
        const auto common = kernel::KernelAdapter::Boolean(session.GetBodyShape(body).value, weld.beads[0], kernel::BooleanOp::Common);
        EXPECT_TRUE(!common || common.value.IsNull() || kernel::KernelAdapter::ComputeVolume(common.value).value < 1.0e-6);
    }
    ExpectWeld(Make(Fillet("a4"), faces), 80.0, 16.0 * 80.0);
    // The first leg is on the first face.
    const auto uneven = Make(Fillet("8x5"), faces);
    ExpectWeld(uneven, 80.0, 20.0 * 80.0);
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(uneven.beads.at(0)).value;
    EXPECT_NEAR(box.min.y, 18.0, 0.01);
    EXPECT_NEAR(box.max.z, 15.0, 0.01);
}

TEST_F(WeldedWall, BothSidesPiecesAndAllAround) {
    auto both = Fillet("6");
    both.other = both.arrow;
    ExpectWeld(Make(both, faces), 160.0, 18.0 * 160.0);
    ExpectWeld(Make(both, {faces[1], faces[0]}), 160.0, 18.0 * 160.0);

    const auto pieces = Make(Fillet("6", "20-30"), faces);
    ExpectWeld(pieces, 60.0, 18.0 * 60.0);
    EXPECT_EQ(pieces.beads.size(), 3U);
    ExpectWeld(Make(Fillet("6", "2x20 (10)"), faces), 40.0, 18.0 * 40.0);
    ExpectWeld(Make(Fillet("6", "30"), faces), 30.0, 18.0 * 30.0);
    ExpectWeld(Make(Fillet("6", "500"), faces), 80.0, 18.0 * 80.0);

    auto around = Fillet("6");
    around.allAround = true;
    const auto weld = Make(around, faces);
    ExpectWeld(weld, 176.0, 18.0 * 176.0);
    EXPECT_EQ(weld.beads.size(), 4U);
}

TEST_F(WeldedWall, SaysWhyThereIsNoWeld) {
    EXPECT_NE(Make(Fillet("6"), {Face(plate, {0, 0, 1}), Face(plate, {1, 0, 0})}).problem, "") << "An outside corner";
    EXPECT_NE(Make(Fillet("6"), {Face(plate, {0, 0, -1}), faces[1]}).problem, "") << "They do not meet";
    EXPECT_NE(Make(Fillet("big"), faces).problem, "");
    EXPECT_NE(Make(Fillet("6", "long"), faces).problem, "");
    EXPECT_NE(Make(Fillet("6"), {faces[0]}).problem, "");
    EXPECT_NE(Make(Fillet("6"), {faces[0], {wall, "gone", false}}).problem, "");

    AnnotationSet set;
    Annotation item;
    item.id = 1;
    item.on = {Face(plate, {0, 0, -1}), faces[1]};
    item.content = drawing::Sign{Fillet("6")};
    set.items = {item};
    const auto findings = Check(set, PartFeatures(session));
    EXPECT_TRUE(std::any_of(findings.begin(), findings.end(), [](const auto& each) { return each.text.find("cannot be shown on the model") != std::string::npos; }));
}

TEST_F(Welds, RoundBarOnAPlate) {
    const auto plate = Box({0, 0, 0}, {100, 100, 10});
    const auto bar = Add(FeatureType::Cylinder, {50, 50, 10}, {{"radius", 15}, {"height", 40}});
    const auto weld = Make(Fillet("5"), {Face(plate, {0, 0, 1}), Face(bar, {})});
    // By the way of the middle of the cross-section around the axis.
    ExpectWeld(weld, 30.0 * kPi, 12.5 * 2.0 * kPi * (15.0 + 5.0 / 3.0));
}

// The side of a long post is larger than its foot plate. The weld all around then covered one side.
TEST_F(Welds, AllAroundAPostThatIsLargerThanItsPlate) {
    const auto plate = Box({10, 0, 0}, {50, 50, 10});
    const auto post = Box({20, 10, 10}, {30, 30, 400});
    auto around = Fillet("4");
    around.allAround = true;
    ExpectWeld(Make(around, {Face(post, {0, -1, 0}), Face(plate, {0, 0, 1})}), 120.0, 8.0 * 120.0);
    ExpectWeld(Make(around, {Face(plate, {0, 0, 1}), Face(post, {1, 0, 0})}), 120.0, 8.0 * 120.0);

    // Copies stay in the same bodies, and each of them has a weld of its own.
    for (const auto& body : {plate, post}) {
        FeatureNode mirror;
        mirror.type = FeatureType::Mirror;
        mirror.targetBodyId = body;
        mirror.parameters = {{document::param::kPlane, static_cast<double>(document::StandardPlane::YZ)}};
        ASSERT_TRUE(session.AddFeature(mirror).ok);
    }
    ASSERT_EQ(session.ListBodies().size(), 2U);
    ExpectWeld(Make(around, {Face(post, {0, -1, 0}), Face(plate, {0, 0, 1})}), 120.0, 8.0 * 120.0);
}

TEST_F(Welds, AllAroundATubeLeavesOutItsInside) {
    const auto plate = Box({0, 0, 0}, {50, 50, 10});
    const auto post = Box({10, 10, 10}, {30, 30, 400});
    const auto bore = Box({14, 14, 10}, {22, 22, 400});
    FeatureNode cut;
    cut.type = FeatureType::Boolean;
    cut.booleanOp = kernel::BooleanOp::Cut;
    cut.targetBodyId = post;
    cut.toolBodyId = bore;
    cut.outputBodyId = post;
    const auto made = session.AddFeature(cut);
    ASSERT_TRUE(made.ok) << made.error;
    const PartFeatures part(session);
    const Reference* outside = nullptr;
    for (const auto& face : part.Faces()) {
        const auto* feature = part.Find(face);
        if (face.body == post && feature->shape == Shape::Plane && feature->direction.y < -0.999 && std::abs(feature->point.y - 10.0) < 1.0e-6) {
            outside = &face;
        }
    }
    ASSERT_NE(outside, nullptr);
    auto around = Fillet("4");
    around.allAround = true;
    ExpectWeld(Make(around, {*outside, Face(plate, {0, 0, 1})}), 120.0, 8.0 * 120.0);
    around.other = around.arrow;
    ExpectWeld(Make(around, {*outside, Face(plate, {0, 0, 1})}), 208.0, 8.0 * 208.0);
}

TEST_F(Welds, ButtJointWithAGap) {
    const auto left = Box({0, 0, 0}, {50, 80, 10});
    const auto right = Box({52, 0, 0}, {50, 80, 10});
    Weld weld;
    weld.arrow = WeldSign{WeldKind::V, "10", "", "60", "2", {}, {}};
    const auto made = Make(weld, {Face(left, {0, 0, 1}), Face(right, {0, 0, 1})});
    ExpectWeld(made, 80.0, 80.0 * (100.0 * std::tan(kPi / 6.0) + 20.0));
    EXPECT_TRUE(made.beads.empty());
    weld.arrow->root = "1";
    EXPECT_NE(Make(weld, {Face(left, {0, 0, 1}), Face(right, {0, 0, 1})}).problem, "") << "The gap is wider";
}

TEST_F(WeldedWall, SymbolStandsAtTheJointInAPlaneThatADrawingShows) {
    Annotation item;
    item.id = 1;
    item.on = faces;
    item.content = drawing::Sign{Fillet("")}; // The size is typed after the faces are picked.
    const PartFeatures part(session);
    const double third = 1.0 / std::sqrt(3.0);
    Place(item, part, {{third, -third, third}, {0.0, 0.0, 1.0}}, 3.5);
    EXPECT_NEAR(item.tip.y, 26.0, 1.0e-6);
    EXPECT_NEAR(item.tip.z, 10.0, 1.0e-6);
    const auto toward = drawing::TowardViewer(item.frame);
    EXPECT_NEAR(std::max({std::abs(toward.x), std::abs(toward.y), std::abs(toward.z)}), 1.0, 1.0e-9);
}

TEST_F(WeldedWall, DrawingsShowTheBeadAndListTheWeld) {
    AnnotationSet set;
    Annotation item;
    item.id = 1;
    item.on = faces;
    auto both = Fillet("6");
    both.other = both.arrow;
    both.tail = "135";
    item.content = drawing::Sign{both};
    const PartFeatures part(session);
    Place(item, part, {}, 3.5);
    EXPECT_NEAR(item.tip.y, 26.0, 1.0e-6);
    EXPECT_NEAR(item.tip.z, 10.0, 1.0e-6);
    set.items = {item};

    const auto lines = [&](const std::vector<drawing::ModelAnnotation>& annotations, bool withTable) {
        const drawing::Model model({{plate, session.GetBodyShape(plate).value, {}}, {wall, session.GetBodyShape(wall).value, {}}}, annotations);
        auto sheet = drawing::NewDrawing();
        drawing::View side;
        side.frame = drawing::FrameOf(drawing::StandardView::Right);
        side.at = {100.0, 100.0};
        drawing::AddView(sheet, sheet.sheets[0], side);
        if (withTable) {
            drawing::AddTable(sheet, sheet.sheets[0], {0, drawing::TableKind::Welds, {20.0, 200.0}, 0, {}, {}});
        }
        drawing::DocumentInfo info;
        info.density = 7850.0;
        return drawing::Compose(sheet, 0, model, info);
    };
    EXPECT_GT(lines(Shown(set, part), false).strokes.size(), lines({}, false).strokes.size());
    std::vector<std::string> texts;
    for (const auto& label : lines(Shown(set, part), true).labels) {
        texts.push_back(label.text);
    }
    for (const char* wanted : {"W1", "FILLET, BOTH SIDES", "160", "135", "22.6 g"}) {
        EXPECT_NE(std::find(texts.begin(), texts.end(), wanted), texts.end()) << wanted;
    }

    // Two symbols, one of them for four places: 5 welds of 160 mm.
    both.tail = "135 TYP 4 PLACES";
    item.id = 2;
    item.content = drawing::Sign{both};
    set.items.push_back(item);
    texts.clear();
    for (const auto& label : lines(Shown(set, part), true).labels) {
        texts.push_back(label.text);
    }
    for (const char* wanted : {"QTY", "4", "90.4 g", "TOTAL", "5", "800", "113 g"}) {
        EXPECT_NE(std::find(texts.begin(), texts.end(), wanted), texts.end()) << wanted;
    }
}

} // namespace
