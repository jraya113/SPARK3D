// The symbols of solid welds, the weld table, and symbols that become solid welds.
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "weld_document_fixture.hpp"

#include <algorithm>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using mbd::PartFeatures;

class WeldSymbolTest : public tests::WeldDocumentTest {
protected:
    mbd::AnnotationSet Set() const {
        const PartFeatures part(session);
        auto set = mbd::AnnotationsOf(session, part);
        EXPECT_TRUE(set) << set.error;
        return set.value;
    }
    static const drawing::Weld& SignIn(const mbd::Annotation& item) { return std::get<drawing::Weld>(std::get<drawing::Sign>(item.content)); }
};

TEST_F(WeldSymbolTest, FollowsItsWeldAndKeepsItsPlace) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto post = Box({0, 0, 0}, {50, 50, 80});
    auto weld = Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 6}, {param::kAllAround, 1}});
    weld.text = "135";
    const auto body = Add(weld);
    auto set = Set();
    ASSERT_EQ(set.items.size(), 1u);
    EXPECT_EQ(SignIn(set.items[0]).arrow->size, "6");
    EXPECT_TRUE(SignIn(set.items[0]).allAround);
    EXPECT_EQ(SignIn(set.items[0]).tail, "135");
    ASSERT_TRUE(set.items[0].solid);
    EXPECT_NEAR(set.items[0].solid->length, 200.0, 1.0e-6);
    EXPECT_EQ(set.items[0].solid->body, body);

    set.items[0].offset = {1, 2, 3};
    ASSERT_TRUE(session.SetRecord(mbd::kAnnotationsRecord, mbd::Serialize(set)).ok);
    const auto step = session.ListFeatures().back().id;
    ASSERT_TRUE(session.SetParameter(step, param::kLeg, 8.0).ok);
    set = Set();
    ASSERT_EQ(set.items.size(), 1u);
    EXPECT_EQ(SignIn(set.items[0]).arrow->size, "8");
    EXPECT_EQ(set.items[0].offset.y, 2.0);

    ASSERT_TRUE(session.RemoveFeature(step).ok);
    EXPECT_TRUE(Set().items.empty()) << "It goes with its weld";
}

TEST_F(WeldSymbolTest, TheArrowOfAGrooveEndsAtItsBead) {
    const auto left = Box({0, 0, 0}, {150, 200, 10});
    const auto right = Box({150, 0, 0}, {150, 200, 10});
    const auto bead = Add(Weld(WeldKind::V, left, {0, 0, 1}, right, {0, 0, 1}, {{param::kAngleDeg, 60}, {param::kRootGap, 2}}));
    const auto shown = mbd::Shown(Set(), PartFeatures(session));
    ASSERT_EQ(shown.size(), 1u);
    const auto box = session.GetBodyBoundingBox(bead).value;
    const auto& tip = shown[0].tip;
    EXPECT_GT(tip.x, box.min.x - 0.1);
    EXPECT_LT(tip.x, box.max.x + 0.1);
    EXPECT_NEAR(tip.y, 100.0, 1.0);
    EXPECT_GT(tip.z, box.min.z - 0.1);
    EXPECT_LT(tip.z, box.max.z + 0.1);
}

TEST_F(WeldSymbolTest, AHiddenOneIsStillInTheWeldTable) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto post = Box({0, 0, 0}, {50, 50, 80});
    const auto body = Add(Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 6}, {param::kAllAround, 1}, {param::kSymbol, 0}}));
    const PartFeatures part(session);
    const auto shown = mbd::Shown(Set(), part);
    ASSERT_EQ(shown.size(), 1u);
    EXPECT_TRUE(shown[0].isListedOnly);
    drawing::DocumentInfo info;
    info.density = 7850.0;
    info.weldDensities[body] = 2700.0;
    auto sheet = drawing::NewDrawing();
    drawing::AddTable(sheet, sheet.sheets[0], {0, drawing::TableKind::Welds, {20.0, 200.0}, 0, {}, {}});
    std::vector<std::string> texts;
    for (const auto& label : drawing::Compose(sheet, 0, drawing::Model({}, shown), info).labels) {
        texts.push_back(label.text);
    }
    for (const char* wanted : {"FILLET", "200", "10.5 g"}) { // 3888 mm3 of aluminum
        EXPECT_NE(std::find(texts.begin(), texts.end(), wanted), texts.end()) << wanted;
    }
}

TEST_F(WeldSymbolTest, BecomesSolidWeldsAtAllOfItsPlaces) {
    const auto plate = Box({-200, -200, -10}, {400, 400, 10});
    std::vector<std::string> bodies{plate};
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{-150, -150}, {100, -150}, {-150, 100}, {100, 100}}) {
        bodies.push_back(Box({x, y, 0}, {50, 50, 80}));
    }
    mbd::AnnotationSet set;
    mbd::Annotation item;
    item.id = set.nextId++;
    item.on = {{bodies[1], Face(bodies[1], {1, 0, 0})}, {plate, Face(plate, {0, 0, 1})}};
    drawing::Weld sign;
    sign.arrow->size = "a4";
    sign.allAround = true;
    sign.tail = drawing::JoinTail({"135", 4});
    item.content = drawing::Sign(sign);
    set.items = {item};
    ASSERT_TRUE(session.SetRecord(mbd::kAnnotationsRecord, mbd::Serialize(set)).ok);

    const auto welds = mbd::ProposeSolidWelds(session, bodies, {});
    ASSERT_TRUE(welds) << welds.error;
    ASSERT_EQ(welds.value.size(), 4u);
    for (const auto& [weld, symbol] : welds.value) {
        EXPECT_EQ(symbol, item.id);
        EXPECT_EQ(weld.text, "135");
        EXPECT_EQ(weld.parameters.at(param::kThroat), 1.0);
        EXPECT_EQ(weld.parameters.at(param::kLeg), 4.0);
        Add(weld);
    }
    EXPECT_TRUE(mbd::WithoutSymbols(set, {item.id}).items.empty());
}

} // namespace
