// Works on a part like a user who tries everything: random steps, changed values, suppressed and moved steps, undo
// and redo. After each command, the document has to keep its promises, whatever the command was.
//
// The normal run is short. For a long one, set SPARK3D_RANDOM_RUNS (how many parts) and SPARK3D_RANDOM_STEPS (how
// many commands for each), and SPARK3D_RANDOM_FIRST for the number of the first part. The same number always gives
// the same part, so a fault can be repeated.

#include "sketch_model_fixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <random>
#include <sstream>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

int Setting(const char* name, int fallback) {
    const char* text = std::getenv(name);
    return text ? std::atoi(text) : fallback;
}

/// What a user can see of a document.
struct Seen {
    std::string steps; // The saved text of all features, parameters and records
    std::string names; // The IDs of all bodies, faces and edges
    std::map<std::string, BodySummary> bodies;
};

Seen Look(const ICommandSession& session) {
    Seen seen;
    DocumentState state = session.ExportState();
    state.bodyVolumes.clear(); // Compared with a tolerance
    const auto text = SerializeDocument(state);
    EXPECT_TRUE(text.ok) << text.error;
    std::ostringstream names;
    for (const auto& f : session.ListFeatures()) {
        names << f.id << '|' << f.error << '\n';
    }
    for (const auto& body : session.ListBodies()) {
        seen.bodies[body.id] = body;
        names << body.id << '|' << body.name << '\n';
        for (const auto& face : session.ListFaces(body.id)) {
            names << face.id << '|' << face.parentId << '\n';
        }
        for (const auto& edge : session.ListEdges(body.id)) {
            names << edge.id << '|' << edge.parentId << '\n';
        }
    }
    seen.steps = text.value;
    seen.names = names.str();
    return seen;
}

/// What differs, or nothing.
std::string Difference(const Seen& a, const Seen& b) {
    if (a.steps != b.steps) {
        const auto at = static_cast<std::size_t>(std::mismatch(a.steps.begin(), a.steps.end(), b.steps.begin(), b.steps.end()).first -
                                                 a.steps.begin());
        const auto from = at - std::min<std::size_t>(at, 300);
        return "the steps differ: " + a.steps.substr(from, 400) + "\n--- and ---\n" + b.steps.substr(std::min(from, b.steps.size()), 400);
    }
    if (a.names != b.names) {
        return "the names of bodies, faces or edges differ:\n" + a.names + "--- and ---\n" + b.names;
    }
    for (const auto& [id, body] : a.bodies) {
        const auto& other = b.bodies.at(id);
        const auto& p = body.bounds;
        const auto& q = other.bounds;
        double off = std::abs(body.volume - other.volume) / std::max(1.0, std::abs(body.volume));
        for (const double d : {p.min.x - q.min.x, p.min.y - q.min.y, p.min.z - q.min.z, p.max.x - q.max.x,
                               p.max.y - q.max.y, p.max.z - q.max.z}) {
            off = std::max(off, std::abs(d));
        }
        if (off > 1e-5) {
            std::ostringstream text;
            text << id << " differs: volume " << body.volume << " and " << other.volume << ", by at most " << off;
            return text.str();
        }
    }
    return {};
}

/// Makes up commands. Many of them cannot work, as when a user tries something.
class RandomUser {
public:
    RandomUser(DocumentSession& session, unsigned seed) : session_(session), random_(seed) {}

    /// Does one command and says which.
    CommandResult Act(std::string& what) {
        const auto features = session_.ListFeatures();
        if (session_.ListBodies().empty() || (features.size() < 4)) {
            return Add(NewBody(), what);
        }
        const int kind = Below(100);
        const bool crowded = features.size() > 22;
        if (kind < (crowded ? 10 : 50)) {
            return Add(Below(5) == 0 ? NewBody() : NewChange(), what);
        }
        const auto& f = features[static_cast<std::size_t>(Below(static_cast<int>(features.size())))];
        if (kind < 65) {
            return Change(f, what);
        }
        if (kind < 75) {
            what = "remove " + f.id;
            return session_.RemoveFeature(f.id, Below(2) == 0);
        }
        if (kind < 83) {
            what = (f.suppressed ? "unsuppress " : "suppress ") + f.id;
            return session_.SetSuppressed(f.id, !f.suppressed);
        }
        const auto& other = features[static_cast<std::size_t>(Below(static_cast<int>(features.size())))];
        if (kind < 90) {
            what = "move " + f.id + " before " + other.id;
            return session_.MoveFeature(f.id, other.id);
        }
        if (kind < 95) {
            const std::string to = Below(3) == 0 ? other.id : "";
            what = "end of part before " + to;
            return session_.MoveEndOfPart(to);
        }
        const std::string size = std::to_string(1 + Below(12));
        what = "parameter size = " + size;
        return session_.SetGlobalParameter("size", size);
    }

    int Below(int limit) { return static_cast<int>(random_() % static_cast<unsigned>(limit)); }

private:
    double Size(int low, int high) { return low + 0.5 * Below(2 * (high - low)); }

    CommandResult Add(FeatureNode f, std::string& what) {
        what = "add " + FeatureTypeName(f.type) + " on " + f.targetBodyId;
        for (const auto& [name, value] : f.parameters) {
            what += " " + name + "=" + std::to_string(value);
        }
        return session_.AddFeature(f);
    }

    CommandResult Change(FeatureNode f, std::string& what) {
        if (f.parameters.empty()) {
            what = "rebuild";
            return session_.Rebuild();
        }
        auto it = f.parameters.begin();
        std::advance(it, Below(static_cast<int>(f.parameters.size())));
        if (Below(5) == 0) {
            what = f.id + "." + it->first + " by a formula";
            f.formulas[it->first] = "size + 1";
            return session_.UpdateFeature(f, Below(2) == 0 ? LaterFailures::Keep : LaterFailures::Refuse);
        }
        const double value = it->second <= 3 ? Below(4) : it->second * (0.5 + 0.25 * Below(5));
        what = f.id + "." + it->first + " = " + std::to_string(value);
        if (Below(2) == 0) {
            return session_.SetParameter(f.id, it->first, value);
        }
        it->second = value;
        what += ", keeping what fails later";
        return session_.UpdateFeature(f, LaterFailures::Keep);
    }

    FeatureNode NewBody() {
        FeatureNode f;
        f.origin = {Size(-20, 20), Size(-20, 20), Size(-10, 10)};
        switch (Below(4)) {
        case 0:
            f.type = FeatureType::Cylinder;
            f.parameters = {{param::kRadius, Size(3, 12)}, {param::kHeight, Size(5, 30)}};
            break;
        case 1:
            f.type = FeatureType::Sketch;
            f.sketch = std::make_shared<const SketchData>(NewDrawing().Data());
            f.parameters = {{param::kPlane, Below(3)}, {param::kOffset, Size(-5, 15)}};
            break;
        default:
            f.type = FeatureType::Box;
            f.parameters = {{param::kDx, Size(10, 40)}, {param::kDy, Size(10, 40)}, {param::kDz, Size(5, 20)}};
        }
        return f;
    }

    Drawing NewDrawing() {
        Drawing d;
        const Vec2 a{Size(-15, 5), Size(-15, 5)};
        if (Below(2) == 0) {
            return d.Circle(a, Size(2, 9));
        }
        d.Rect(a, {a.u + Size(4, 25), a.v + Size(4, 25)});
        return Below(2) == 0 ? d.Circle({a.u + 2, a.v + 2}, 1) : d;
    }

    std::string AnyBody() {
        const auto bodies = session_.ListBodies();
        return bodies[static_cast<std::size_t>(Below(static_cast<int>(bodies.size())))].id;
    }
    std::string AnyFace(const std::string& body) {
        const auto faces = session_.ListFaces(body);
        return faces.empty() ? "" : faces[static_cast<std::size_t>(Below(static_cast<int>(faces.size())))].id;
    }
    std::string AnyEdge(const std::string& body) {
        const auto edges = session_.ListEdges(body);
        return edges.empty() ? "" : edges[static_cast<std::size_t>(Below(static_cast<int>(edges.size())))].id;
    }
    std::string AnySketch() {
        std::vector<std::string> ids;
        for (const auto& f : session_.ListFeatures()) {
            if (f.type == FeatureType::Sketch) {
                ids.push_back(f.id);
            }
        }
        return ids.empty() ? "" : ids[static_cast<std::size_t>(Below(static_cast<int>(ids.size())))];
    }

    FeatureNode NewChange() {
        FeatureNode f;
        f.targetBodyId = AnyBody();
        switch (Below(20)) {
        case 0:
        case 1:
            f.type = FeatureType::Hole;
            f.targetFaceId = AnyFace(f.targetBodyId);
            f.parameters = {{param::kDiameter, Size(2, 8)}, {param::kDepth, Size(2, 10)}, {param::kThroughAll, Below(2)}, {param::kOffsetU, Size(-5, 5)}, {param::kOffsetV, Size(-5, 5)}};
            break;
        case 2:
        case 3:
            f.type = Below(2) == 0 ? FeatureType::Fillet : FeatureType::Chamfer;
            f.targetEdgeIds = {AnyEdge(f.targetBodyId)};
            f.parameters = {{f.type == FeatureType::Fillet ? param::kRadius : param::kDistance, Size(1, 4)}};
            break;
        case 4:
            f.type = FeatureType::Shell;
            f.targetFaceIds = {AnyFace(f.targetBodyId)};
            f.parameters = {{param::kThickness, Size(1, 3)}};
            break;
        case 5:
            f.type = FeatureType::CombineBodies;
            f.toolBodyIds = {AnyBody()};
            f.booleanOp = AnyOperation();
            f.parameters = {{param::kKeepTools, Below(2)}};
            break;
        case 6:
        case 7:
            f.type = FeatureType::ExtrudeSketch;
            f.referenceFeatureId = AnySketch();
            f.booleanOp = AnyOperation();
            f.parameters = {{param::kDistance, Size(3, 25)}, {param::kSide, Below(3)}, {param::kExtent, Below(2)}};
            if (Below(3) == 0) {
                f.targetBodyId.clear();
            }
            break;
        case 8:
            f.type = FeatureType::MoveBody;
            f.parameters = {{param::kDx, Size(-10, 10)}, {param::kDy, Size(-10, 10)}, {param::kDz, Size(-10, 10)}, {param::kAxis, Below(3)}, {param::kAngleDeg, 15.0 * Below(6)}};
            break;
        case 9:
            f.type = FeatureType::PatternRectangular;
            f.referenceFeatureIds = {session_.ListFeatures().back().id};
            f.parameters = {{param::kCountX, 2 + Below(2)}, {param::kSpacingX, Size(3, 15)}, {param::kCountY, 1 + Below(2)}, {param::kSpacingY, Size(3, 15)}, {param::kAxis, 0}, {param::kAxis2, 1}};
            break;
        case 10:
            f.type = FeatureType::SplitBody;
            f.parameters = {{param::kPlane, Below(3)}, {param::kOffset, Size(-5, 15)}, {param::kKeep, Below(3)}};
            break;
        case 11:
            f.type = FeatureType::Draft;
            f.targetFaceIds = {AnyFace(f.targetBodyId)};
            f.parameters = {{param::kAngleDeg, Size(1, 8)}, {param::kAxis, Below(3)}, {param::kKind, 0}};
            break;
        case 12:
            f.type = FeatureType::Mirror;
            f.referenceFeatureIds = {session_.ListFeatures().back().id};
            f.parameters = {{param::kPlane, Below(3)}};
            break;
        case 13:
            f.type = FeatureType::PatternCircular;
            f.referenceFeatureIds = {session_.ListFeatures().back().id};
            f.parameters = {{param::kCount, 2 + Below(3)}, {param::kAngleDeg, 30.0 * (1 + Below(12))}, {param::kAxis, Below(3)}};
            break;
        case 14:
            f.type = FeatureType::ScaleBody;
            f.parameters = {{param::kFactor, 0.5 + 0.25 * Below(5)}};
            break;
        case 15:
            f.type = FeatureType::RevolveSketch;
            f.referenceFeatureId = AnySketch();
            f.booleanOp = AnyOperation();
            f.parameters = {{param::kAngleDeg, 45.0 * (1 + Below(8))}, {param::kAxisLine, -Below(2)}};
            break;
        case 16:
            f.type = FeatureType::DeleteFaces;
            f.targetFaceIds = {AnyFace(f.targetBodyId)};
            break;
        case 17:
            f.type = FeatureType::CopyObject;
            break;
        case 18:
            f.type = FeatureType::MoveFace;
            f.targetFaceId = AnyFace(f.targetBodyId);
            f.targetFaceIds = {f.targetFaceId};
            f.parameters = {{param::kDx, Size(-3, 3)}, {param::kDy, Size(-3, 3)}, {param::kDz, Size(-3, 3)}};
            break;
        default:
            f.type = FeatureType::OffsetFace;
            f.targetFaceId = AnyFace(f.targetBodyId);
            f.targetFaceIds = {f.targetFaceId};
            f.parameters = {{param::kDistance, Size(-3, 5)}};
        }
        return f;
    }

    BooleanOp AnyOperation() {
        constexpr std::array kAll{BooleanOp::Fuse, BooleanOp::Cut, BooleanOp::Common};
        return kAll[static_cast<std::size_t>(Below(3))];
    }

    DocumentSession& session_;
    std::mt19937 random_; // Gives the same numbers on every computer
};

class RandomEditingTest : public ::testing::TestWithParam<int> {
protected:
    void SetUp() override {
        folder_ = std::filesystem::temp_directory_path() / ("spark3d_random_" + std::to_string(GetParam()));
        std::filesystem::remove_all(folder_);
        std::filesystem::create_directories(folder_);
    }
    void TearDown() override { std::filesystem::remove_all(folder_); }

    /// Goes back some steps and forward again. Each step has to look as it did before.
    void UndoAndRedo(int steps) {
        steps = std::min(steps, static_cast<int>(history_.size()) - 1);
        const std::size_t last = history_.size() - 1;
        for (int i = 1; i <= steps; ++i) {
            ASSERT_TRUE(session_.Undo().ok);
            ASSERT_EQ(Difference(history_[last - static_cast<std::size_t>(i)], Look(session_)), "") << "after undo " << i;
        }
        for (int i = steps - 1; i >= 0; --i) {
            ASSERT_TRUE(session_.Redo().ok);
            ASSERT_EQ(Difference(history_[last - static_cast<std::size_t>(i)], Look(session_)), "") << "after redo to " << i;
        }
    }

    /// A rebuild from the beginning, and a file, with and without its finished bodies, give the same document.
    void RebuildAndReopen() {
        const Seen now = Look(session_);
        const auto copy = session_.Copy();
        ASSERT_EQ(Difference(now, Look(*copy)), "") << "in a copy";
        const auto rebuilt = copy->Rebuild();
        ASSERT_TRUE(rebuilt.ok) << rebuilt.error;
        ASSERT_EQ(Difference(now, Look(*copy)), "") << "after a whole rebuild";

        const auto path = folder_ / "part.spark";
        const auto saved = SaveDocument(session_.ExportState(), path);
        ASSERT_TRUE(saved.ok) << saved.error;
        auto read = LoadDocument(path);
        ASSERT_TRUE(read.ok) << read.error;
        DocumentSession opened;
        const auto loaded = opened.LoadState(read.value);
        ASSERT_TRUE(loaded.ok) << loaded.error;
        ASSERT_EQ(Difference(now, Look(opened)), "") << "after saving and opening";
        read.value.finished.reset();
        DocumentSession made;
        const auto again = made.LoadState(read.value);
        ASSERT_TRUE(again.ok) << again.error;
        ASSERT_EQ(Difference(now, Look(made)), "") << "after opening without the finished bodies";
    }

    DocumentSession session_;
    std::vector<Seen> history_; // What each undo step has to bring back
    std::filesystem::path folder_;
};

TEST_P(RandomEditingTest, TheDocumentKeepsItsPromises) {
    RandomUser user(session_, static_cast<unsigned>(GetParam()));
    const int steps = Setting("SPARK3D_RANDOM_STEPS", 30);
    ASSERT_TRUE(session_.SetGlobalParameter("size", "5").ok);
    history_.push_back(Look(session_));
    std::string log;
    int worked = 0;
    for (int i = 0; i < steps; ++i) {
        const auto contentId = session_.ContentId();
        std::string what;
        const auto result = user.Act(what);
        log += std::to_string(i) + ": " + what + (result.ok ? "\n" : "   refused: " + result.error + "\n");
        SCOPED_TRACE(log);
        const Seen now = Look(session_);
        if (!result.ok) {
            ASSERT_FALSE(result.error.empty()) << "a refused command says why";
            ASSERT_EQ(Difference(history_.back(), now), "") << "a refused command changes nothing";
            ASSERT_EQ(session_.ContentId(), contentId);
            continue;
        }
        ++worked;
        std::string error;
        ASSERT_TRUE(session_.ValidateAll(&error)) << error;
        for (const auto& [id, body] : now.bodies) {
            ASSERT_TRUE(std::isfinite(body.volume)) << id;
        }
        if (session_.ContentId() != contentId) {
            history_.push_back(now);
        }
        if (user.Below(4) == 0) {
            UndoAndRedo(1 + user.Below(6));
        }
        if (user.Below(6) == 0 || i + 1 == steps) {
            RebuildAndReopen();
        }
        if (HasFatalFailure()) {
            return;
        }
    }
    RecordProperty("commands that worked", worked);
    EXPECT_GT(worked, steps / 4) << log;
}

INSTANTIATE_TEST_SUITE_P(Parts, RandomEditingTest,
                         ::testing::Range(Setting("SPARK3D_RANDOM_FIRST", 1),
                                          Setting("SPARK3D_RANDOM_FIRST", 1) + Setting("SPARK3D_RANDOM_RUNS", 6)));

} // namespace
