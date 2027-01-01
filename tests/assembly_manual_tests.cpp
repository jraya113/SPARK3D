#include "spark3d/presentation/assembly_manual.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using presentation::ManualBody;
using presentation::ManualModel;
using presentation::ManualStep;

kernel::Shape BoxAt(double x, double y, double z, double dx, double dy, double dz) {
    const auto made = kernel::KernelAdapter::MakeBox(dx, dy, dz, {x, y, z});
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

ManualBody Body(const std::string& id, kernel::Shape shape, kernel::Vec3 apart = {}, std::vector<std::string> after = {}) {
    ManualBody body;
    body.id = id;
    body.shape = std::move(shape);
    body.apart = apart;
    body.after = std::move(after);
    return body;
}

/// An open box with a board on its floor, a lid on top and two screws in the lid.
ManualModel Case() {
    const auto body = kernel::KernelAdapter::Boolean(BoxAt(0, 0, 0, 100, 60, 40), BoxAt(2, 2, 2, 96, 56, 40), kernel::BooleanOp::Cut);
    EXPECT_TRUE(body) << body.error;
    ManualModel model;
    model.title = "Case";
    model.parts = {{"Housing", {"housing"}, false}, {"Lid", {"lid"}, false}, {"Board", {"board"}, false}, {"Screw", {"screw 1", "screw 2"}, true}};
    // The lid is the nearest, but it closes the way of the board.
    model.bodies = {Body("housing", body.value), Body("lid", BoxAt(0, 0, 40, 100, 60, 3), {0, 0, 60}), Body("board", BoxAt(10, 10, 4, 80, 40, 2), {0, 0, 90}),
                    Body("screw 1", BoxAt(5, 5, 43, 4, 4, 2), {0, 0, 30}, {"lid"}), Body("screw 2", BoxAt(91, 51, 43, 4, 4, 2), {0, 0, 30}, {"lid"})};
    return model;
}

std::vector<std::vector<std::string>> BodiesOf(const std::vector<ManualStep>& steps) {
    std::vector<std::vector<std::string>> out;
    for (const auto& step : steps) {
        out.push_back(step.bodies);
    }
    return out;
}

using Bodies = std::vector<std::vector<std::string>>;

TEST(AssemblyManual, NothingGoesOnThroughAPartThatIsThere) {
    const auto steps = presentation::PlanSteps(Case());
    EXPECT_EQ(BodiesOf(steps), (Bodies{{"housing", "board"}, {"lid"}, {"screw 1", "screw 2"}}));
}

TEST(AssemblyManual, PartsThatWaitForEachOtherStillGetSteps) {
    ManualModel model;
    model.parts = {{"A", {"a"}, false}, {"B", {"b"}, false}, {"Base", {"base"}, false}};
    model.bodies = {Body("a", BoxAt(0, 0, 0, 10, 10, 10), {0, 0, 20}, {"b"}), Body("b", BoxAt(20, 0, 0, 10, 10, 10), {0, 0, 10}, {"a"}),
                    Body("base", BoxAt(0, 0, -10, 30, 10, 10))};
    EXPECT_EQ(BodiesOf(presentation::PlanSteps(model)), (Bodies{{"base", "b"}, {"a"}}));
}

TEST(AssemblyManual, AWeldIsMadeInItsPlaceAfterItsParts) {
    auto model = Case();
    model.bodies.insert(model.bodies.begin(), Body("weld", BoxAt(100, 0, 40, 2, 60, 2), {}, {"housing", "lid"}));
    const auto steps = BodiesOf(presentation::PlanSteps(model));
    const auto stepOf = [&](const std::string& body) {
        return std::find_if(steps.begin(), steps.end(), [&](const auto& step) { return std::find(step.begin(), step.end(), body) != step.end(); }) - steps.begin();
    };
    EXPECT_GT(stepOf("weld"), stepOf("lid"));
    EXPECT_LT(stepOf("weld"), static_cast<std::ptrdiff_t>(steps.size()));
}

TEST(AssemblyManual, TheFirstPartIsThereEvenWhenTheViewMovesAll) {
    ManualModel model;
    model.parts = {{"A", {"a"}, false}, {"B", {"b"}, false}, {"C", {"c"}, false}};
    model.bodies = {Body("a", BoxAt(0, 0, 0, 10, 10, 10), {0, 0, -5}), Body("b", BoxAt(0, 0, 10, 10, 10, 10), {0, 0, 10}),
                    Body("c", BoxAt(0, 0, 20, 10, 10, 10), {0, 0, 30})};
    const auto steps = presentation::PlanSteps(model);
    EXPECT_EQ(BodiesOf(steps), (Bodies{{"a", "b"}, {"c"}}));
    presentation::ManualLayout layout;
    layout.partsPage = false;
    const auto pages = presentation::DrawManual(model, steps, layout);
    ASSERT_TRUE(pages) << pages.error;
    EXPECT_EQ(pages.value.front().fills.size(), 2U) << "One arrow in each step, for the part that comes";
}

TEST(AssemblyManual, OnePartAloneIsOneStep) {
    ManualModel model;
    model.parts = {{"A", {"a"}, false}};
    model.bodies = {Body("a", BoxAt(0, 0, 0, 10, 10, 10))};
    EXPECT_EQ(BodiesOf(presentation::PlanSteps(model)), (Bodies{{"a"}}));
    EXPECT_TRUE(presentation::PlanSteps({}).empty());
}

TEST(AssemblyManual, StepsFollowTheModel) {
    const std::vector<ManualStep> planned{{"", {"a", "b"}}, {"", {"c"}}};
    const std::vector<ManualStep> saved{{"Second first", {"b", "gone", "b"}}, {"Empty", {"gone"}}};
    const auto steps = presentation::UpdatedSteps(saved, planned);
    EXPECT_EQ(BodiesOf(steps), (Bodies{{"b"}, {"a"}, {"c"}}));
    EXPECT_EQ(steps.front().title, "Second first");
}

TEST(AssemblyManual, PagesShowPartsStepsAndTheEnd) {
    const auto model = Case();
    auto steps = presentation::PlanSteps(model);
    ASSERT_EQ(steps.size(), 3U);
    steps[1].title = "Close the case";
    presentation::ManualLayout layout;
    layout.partsTitle = "All parts";
    layout.finishedTitle = "Done";
    const auto pages = presentation::DrawManual(model, steps, layout);
    ASSERT_TRUE(pages) << pages.error;
    ASSERT_EQ(pages.value.size(), 3U); // The parts, and four pictures on two pages
    const auto has = [&](std::size_t page, const std::string& text) {
        const auto& labels = pages.value[page].labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& label) { return label.text == text; });
    };
    EXPECT_TRUE(has(0, "Case"));
    EXPECT_TRUE(has(0, "All parts"));
    EXPECT_TRUE(has(0, "2x"));
    EXPECT_TRUE(has(0, "Housing"));
    EXPECT_TRUE(has(1, "1"));
    EXPECT_TRUE(has(1, "Close the case"));
    EXPECT_TRUE(has(2, "3"));
    EXPECT_TRUE(has(2, "Done"));
    EXPECT_TRUE(has(2, "3 / 3"));
    EXPECT_FALSE(pages.value[1].fills.empty()); // Arrows
    EXPECT_FALSE(pages.value[1].pictures.empty());
    for (const auto& page : pages.value) {
        EXPECT_FALSE(page.strokes.empty());
        for (const auto& stroke : page.strokes) {
            for (const auto& p : stroke.curve.points) {
                EXPECT_TRUE(p.u > 11.9 && p.u < page.width - 11.9 && p.v > 11.9 && p.v < page.height - 11.9) << p.u << ' ' << p.v;
            }
        }
    }
}

TEST(AssemblyManual, LayoutDecidesWhatIsOnAPage) {
    const auto model = Case();
    const auto steps = presentation::PlanSteps(model);
    presentation::ManualLayout layout;
    layout.partsPage = false;
    layout.finished = false;
    layout.shaded = false;
    layout.stepsOnPage = 1;
    const auto single = presentation::DrawManual(model, steps, layout);
    ASSERT_TRUE(single) << single.error;
    EXPECT_EQ(single.value.size(), 3U);
    EXPECT_TRUE(single.value.front().pictures.empty());
    layout.stepsOnPage = 6;
    std::swap(layout.width, layout.height);
    EXPECT_EQ(presentation::DrawManual(model, steps, layout).value.size(), 1U);
}

TEST(AssemblyManual, ManyPartsInOneStepStayInTheirFrame) {
    ManualModel model;
    ManualStep step;
    for (int i = 0; i < 24; ++i) {
        const auto id = std::to_string(i);
        model.parts.push_back({"A part with quite a long name " + id, {id}, false});
        model.bodies.push_back(Body(id, BoxAt(20.0 * i, 0, 0, 10, 10, 5.0 + i), {0, 0, i > 0 ? 30.0 : 0.0}));
        step.bodies.push_back(id);
    }
    for (const int onPage : {1, 2, 4, 6}) {
        presentation::ManualLayout layout;
        layout.stepsOnPage = onPage;
        layout.partsPage = false;
        const auto pages = presentation::DrawManual(model, {step}, layout);
        ASSERT_TRUE(pages) << pages.error;
        for (const auto& page : pages.value) {
            for (const auto& picture : page.pictures) {
                EXPECT_TRUE(picture.low.u < picture.high.u && picture.low.v < picture.high.v) << onPage;
                EXPECT_TRUE(picture.low.u > 11.9 && picture.high.u < page.width - 11.9 && picture.low.v > 11.9 && picture.high.v < page.height - 11.9) << onPage;
            }
        }
    }
}

TEST(AssemblyManual, CanBeStopped) {
    const auto model = Case();
    EXPECT_TRUE(presentation::PlanSteps(model, [](double) { return false; }).empty());
    const auto stopped = presentation::DrawManual(model, presentation::PlanSteps(model), {}, [](double done) { return done < 0.3; });
    EXPECT_FALSE(stopped);
    EXPECT_FALSE(presentation::DrawManual(model, {}, {}));
}

} // namespace
