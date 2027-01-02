// What the undo steps of a document share, and that a change never reaches an earlier step.
#include "shared_value.hpp"

#include "spark3d/document/document_session.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;

using Names = Shared<std::vector<std::string>>;

TEST(SharedValueTest, CopiesShareUntilOneOfThemChanges) {
    Names first(std::vector<std::string>{"a", "b"});
    Names second = first;
    EXPECT_EQ(&first.Get(), &second.Get());

    second.Edit([](auto& names) { names.front() = "c"; });
    EXPECT_EQ(first[0], "a");
    EXPECT_EQ(second[0], "c");
    EXPECT_EQ(second.size(), 2u);
}

TEST(SharedValueTest, AnEmptyOneCanBeReadAndChanged) {
    Names names;
    EXPECT_TRUE(names.empty());
    EXPECT_EQ(names.begin(), names.end());
    names.Edit([](auto& own) { own.emplace_back("a"); });
    EXPECT_EQ(names.size(), 1u);
}

TEST(SharedValueTest, AChangeThatFailsLeavesAllAsItWas) {
    Names first(std::vector<std::string>{"a"});
    Names second(std::vector<std::string>{"b"});
    const auto change = [](auto& one, auto& two) {
        one.clear();
        two.clear();
        throw std::runtime_error("stopped");
    };
    EXPECT_THROW(EditBoth(first, second, change), std::runtime_error);
    EXPECT_EQ(first[0], "a");
    EXPECT_EQ(second[0], "b");
}

/// The names of all faces and edges, with what the names say about them
std::vector<std::string> NamesIn(const DocumentSession& session) {
    std::vector<std::string> out;
    for (const auto& body : session.ListBodies()) {
        for (const auto& face : session.ListFaces(body.id)) {
            out.push_back(face.id + " " + face.sourceFeatureId + " " + std::to_string(face.info.area));
        }
        for (const auto& edge : session.ListEdges(body.id)) {
            out.push_back(edge.id + " " + edge.sourceFeatureId + " " + std::to_string(edge.info.length));
        }
    }
    return out;
}

TEST(UndoStepsTest, EachStepKeepsItsOwnNames) {
    DocumentSession session;
    std::vector<std::vector<std::string>> steps{NamesIn(session)};
    const auto did = [&](const CommandResult& result) {
        ASSERT_TRUE(result.ok) << result.error;
        steps.push_back(NamesIn(session));
        EXPECT_EQ(session.OcafUndoCount(), static_cast<int>(steps.size()) - 1);
    };
    const auto box = [](double x) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin.x = x;
        f.parameters = {{"dx", 10}, {"dy", 10}, {"dz", 10}};
        return f;
    };
    did(session.AddFeature(box(0)));
    did(session.AddFeature(box(20)));
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2u);

    const auto edges = session.ListEdges(bodies[0].id);
    FeatureNode round;
    round.type = FeatureType::Fillet;
    round.targetBodyId = bodies[0].id;
    round.targetEdgeIds = {edges.front().id};
    round.parameters = {{"radius", 2}};
    did(session.AddFeature(round));

    const auto faces = session.ListFaces(bodies[1].id);
    const auto top = std::find_if(faces.begin(), faces.end(), [](const auto& face) { return face.info.normal.z > 0.9; });
    ASSERT_NE(top, faces.end());
    did(session.PushPullFace(bodies[1].id, top->id, 5));
    EXPECT_NE(steps[2], steps[3]);
    EXPECT_NE(steps[3], steps[4]);

    for (std::size_t step = steps.size() - 1; step-- > 0;) {
        ASSERT_TRUE(session.Undo().ok);
        EXPECT_EQ(NamesIn(session), steps[step]) << "step " << step;
    }
    EXPECT_EQ(session.OcafUndoCount(), 0);
    for (std::size_t step = 1; step < steps.size(); ++step) {
        ASSERT_TRUE(session.Redo().ok);
        EXPECT_EQ(NamesIn(session), steps[step]) << "step " << step;
    }
    EXPECT_EQ(session.OcafRedoCount(), 0);
}

} // namespace
