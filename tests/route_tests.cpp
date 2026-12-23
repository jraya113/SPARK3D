#include "sketch_model_fixture.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/generators/routes.hpp"

#include <algorithm>
#include <cmath>

namespace {

using namespace spark3d;
using namespace spark3d::generators;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
constexpr double kPi = spark3d::tests::kPi;

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
double Ring(double outer, double wall) {
    const double inner = outer - 2.0 * wall;
    return 0.25 * kPi * (outer * outer - inner * inner);
}
void ExpectSolid(const Shape& shape) {
    const auto report = KernelAdapter::Validate(shape);
    EXPECT_TRUE(report.isValid);
    EXPECT_EQ(report.solidCount, 1);
}

TEST(PipeTest, BentTubeHasTheLengthOfItsMiddle) {
    const std::vector<FrameLine> lines{{{0, 0, 0}, {200, 0, 0}}, {{200, 0, 0}, {200, 150, 0}}, {{200, 150, 0}, {200, 150, 100}}};
    const auto route = MakePipe(lines, {});
    ASSERT_TRUE(route) << route.error;
    ASSERT_EQ(route.value.parts.size(), 1U);
    const auto& tube = route.value.parts[0];
    ExpectSolid(tube.shape);
    const double length = 450.0 - 4.0 * 40.0 + 2.0 * 40.0 * 0.5 * kPi;
    EXPECT_NEAR(tube.length, length, 1.0e-9);
    EXPECT_NEAR(VolumeOf(tube.shape), length * Ring(20, 2), 0.1);

    const auto& bends = route.value.tubes[0].bends;
    ASSERT_EQ(bends.size(), 2U);
    EXPECT_NEAR(bends[0].feed, 160.0, 1.0e-9);
    EXPECT_NEAR(bends[0].angle, 90.0, 1.0e-9);
    EXPECT_NEAR(bends[1].feed, 70.0, 1.0e-9);
    EXPECT_NEAR(std::abs(bends[1].rotation), 90.0, 1.0e-9);
    EXPECT_NEAR(route.value.tubes[0].last, 60.0, 1.0e-9);
}

TEST(PipeTest, WeldedPipeHasElbowsAndFlanges) {
    const auto& size = PipeSizes(PipeStandard::En10220)[5]; // DN 50
    PipeSpec spec{size.outer, size.wall, size.elbow, true, size.flange};
    const auto route = MakePipe({{{0, 0, 0}, {500, 0, 0}}, {{500, 0, 0}, {500, 400, 0}}}, spec);
    ASSERT_TRUE(route) << route.error;
    int pipes = 0;
    int elbows = 0;
    int flanges = 0;
    for (const auto& part : route.value.parts) {
        ExpectSolid(part.shape);
        pipes += part.kind == PipePart::Kind::Pipe ? 1 : 0;
        elbows += part.kind == PipePart::Kind::Elbow ? 1 : 0;
        flanges += part.kind == PipePart::Kind::Flange ? 1 : 0;
    }
    EXPECT_EQ(pipes, 2);
    EXPECT_EQ(elbows, 1);
    ASSERT_EQ(flanges, 2);
    const double plate = 0.25 * kPi * (165.0 * 165.0 - 60.3 * 60.3 - 4.0 * 18.0 * 18.0) * 20.0;
    EXPECT_NEAR(VolumeOf(route.value.parts.back().shape), plate, 1.0);
    const auto box = KernelAdapter::ComputeBoundingBox(route.value.parts[3].shape).value;
    EXPECT_NEAR(box.min.x, 0.0, 1.0e-3); // Its front is where the line starts.
    EXPECT_NEAR(box.max.x, 20.0, 1.0e-3);
}

TEST(PipeTest, BranchesFitTheRunAndOpenIntoIt) {
    for (const bool pieces : {false, true}) {
        PipeSpec spec{60.3, 2.9, 76.0, pieces, {}};
        const auto route = MakePipe({{{0, 0, 0}, {600, 0, 0}}, {{250, 0, 0}, {250, 300, 0}}}, spec);
        ASSERT_TRUE(route) << route.error;
        ASSERT_EQ(route.value.parts.size(), 2U);
        const auto& run = route.value.parts[0].shape;
        const auto& branch = route.value.parts[1].shape;
        ExpectSolid(run);
        ExpectSolid(branch);
        const auto shared = KernelAdapter::Boolean(run, branch, BooleanOp::Common);
        EXPECT_LT(shared ? VolumeOf(shared.value) : 0.0, 1.0e-2);
        EXPECT_LT(VolumeOf(run), 600.0 * Ring(60.3, 2.9) - 5000.0); // The hole
    }
}

TEST(PipeTest, ClosedAndArcRoutesWork) {
    const auto ring = MakePipe(
        {{{0, 0, 0}, {300, 0, 0}}, {{300, 0, 0}, {300, 200, 0}}, {{300, 200, 0}, {0, 200, 0}}, {{0, 200, 0}, {0, 0, 0}}}, {});
    ASSERT_TRUE(ring) << ring.error;
    ExpectSolid(ring.value.parts[0].shape);
    EXPECT_NEAR(ring.value.parts[0].length, 1000.0 - 320.0 + 80.0 * kPi, 1.0e-6);

    FrameLine arc{{200, 0, 0}, {260, 60, 0}};
    arc.arc = true;
    arc.center = {200, 60, 0};
    arc.axis = {0, 0, 1};
    const auto bent = MakePipe({{{0, 0, 0}, {200, 0, 0}}, arc}, {});
    ASSERT_TRUE(bent) << bent.error;
    EXPECT_NEAR(bent.value.parts[0].length, 200.0 + 30.0 * kPi, 1.0e-6);
}

TEST(PipeTest, ImpossibleRoutesSayWhy) {
    const std::vector<FrameLine> tight{{{0, 0, 0}, {50, 0, 0}}, {{50, 0, 0}, {50, 30, 0}}};
    EXPECT_NE(MakePipe(tight, {}).error.find("too large"), std::string::npos);
    EXPECT_FALSE(MakePipe({{{0, 0, 0}, {100, 0, 0}}}, {20.0, 10.0, 40.0, false, {}}));
    EXPECT_FALSE(MakePipe({}, {}));
    // Three lines at right angles have no run that goes straight through.
    EXPECT_FALSE(MakePipe({{{0, 0, 0}, {300, 0, 0}}, {{0, 0, 0}, {0, 300, 0}}, {{0, 0, 0}, {0, 0, 300}}}, {}));
}

TEST(PipeTest, EverySizeMakesAnElbow) {
    for (const auto standard : {PipeStandard::En10220, PipeStandard::AsmeSch40}) {
        for (const auto& size : PipeSizes(standard)) {
            const double leg = 3.0 * size.elbow;
            const auto route = MakePipe({{{0, 0, 0}, {leg, 0, 0}}, {{leg, 0, 0}, {leg, leg, 0}}},
                                        {size.outer, size.wall, size.elbow, true, size.flange});
            EXPECT_TRUE(route) << size.name << ": " << route.error;
            EXPECT_EQ(route.value.parts.size(), size.flange.bolts > 0 ? 5U : 3U) << size.name;
        }
    }
}

TEST(HarnessTest, WiresTakeTheirWayAndSetTheDiameter) {
    // A trunk with two branches at its end
    const std::vector<FrameLine> lines{{{0, 0, 0}, {300, 0, 0}}, {{300, 0, 0}, {500, 0, 0}}, {{300, 0, 0}, {300, 100, 0}}};
    const auto ends = HarnessEnds(lines);
    ASSERT_EQ(ends.size(), 3U);
    EXPECT_NEAR(ends[1].x, 500.0, 1.0e-9);
    HarnessSpec spec;
    spec.wires = {{0, 1, 0.5}, {0, 1, 0.5}, {0, 2, 2.5}, {1, 2, 0.75}};
    spec.slack = 20.0;
    const auto harness = MakeHarness(lines, spec);
    ASSERT_TRUE(harness) << harness.error;
    ExpectSolid(harness.value.shape);
    ASSERT_EQ(harness.value.wireLengths.size(), 4U);
    EXPECT_NEAR(harness.value.wireLengths[0], 520.0, 1.0e-6);
    EXPECT_NEAR(harness.value.wireLengths[2], 420.0, 1.0e-6);
    EXPECT_NEAR(harness.value.wireLengths[3], 320.0, 1.0e-6);
    EXPECT_NEAR(harness.value.thickest, 1.2 * std::sqrt(2 * 1.6 * 1.6 + 3.0 * 3.0) + 1.0, 1.0e-6);

    spec.wires = {{0, 0, 0.5}};
    EXPECT_FALSE(MakeHarness(lines, spec));
    spec.wires = {{0, 7, 0.5}};
    EXPECT_FALSE(MakeHarness(lines, spec));
    spec.wires = {};
    EXPECT_FALSE(MakeHarness(lines, spec));
}

TEST(HarnessTest, CableBendsAtCorners) {
    HarnessSpec spec;
    spec.wires = {{0, 1, 1.5}, {0, 1, 1.5}, {0, 1, 1.5}};
    const auto cable = MakeHarness({{{0, 0, 0}, {200, 0, 0}}, {{200, 0, 0}, {200, 200, 0}}}, spec);
    ASSERT_TRUE(cable) << cable.error;
    ExpectSolid(cable.value.shape);
    EXPECT_LT(cable.value.wireLengths[0], 400.0);
    EXPECT_GT(cable.value.wireLengths[0], 380.0);
}

TEST(HarnessTest, ConnectorsHoldTheEndsOfTheWires) {
    for (const auto kind : {ConnectorKind::OneRow, ConnectorKind::TwoRows, ConnectorKind::Round}) {
        for (const int wires : {1, 3, 8}) {
            HarnessSpec spec;
            spec.wires.assign(static_cast<std::size_t>(wires), {0, 1, 0.5});
            const std::vector<FrameLine> lines{{{0, 0, 0}, {200, 0, 0}}, {{200, 0, 0}, {200, 200, 0}}};
            const auto plain = MakeHarness(lines, spec);
            spec.connectors = {kind, ConnectorKind::None};
            const auto cable = MakeHarness(lines, spec);
            ASSERT_TRUE(plain && cable) << cable.error;
            EXPECT_DOUBLE_EQ(cable.value.wireLengths[0], plain.value.wireLengths[0]);
            ASSERT_EQ(cable.value.connectors.size(), 1U);
            const auto& plug = cable.value.connectors[0];
            EXPECT_EQ(plug.end, 0);
            EXPECT_EQ(plug.spec.wires, wires);
            ExpectSolid(plug.shape);
            ExpectSolid(cable.value.shape);
            const auto box = KernelAdapter::ComputeBoundingBox(plug.shape);
            ASSERT_TRUE(box) << box.error;
            EXPECT_NEAR(box.value.min.x, 0.0, 1.0e-3); // The front is where the cable was to end.
            EXPECT_NEAR(box.value.max.x, ConnectorLength(2.54), 1.0e-3);
            const auto both = KernelAdapter::Boolean(plug.shape, cable.value.shape, kernel::BooleanOp::Common);
            EXPECT_TRUE(!both || KernelAdapter::Validate(both.value).solidCount == 0);
        }
    }
    EXPECT_EQ(ConnectorName({ConnectorKind::TwoRows, 5, 2.54, 3.0}), "Connector 2 x 3, 2.54 mm");
}

TEST(HarnessTest, AConnectorNeedsAStraightEnd) {
    HarnessSpec spec;
    spec.wires = {{0, 1, 0.5}};
    spec.connectors = {ConnectorKind::OneRow, ConnectorKind::OneRow};
    EXPECT_FALSE(MakeHarness({{{0, 0, 0}, {20, 0, 0}}}, spec));
    const auto cable = MakeHarness({{{0, 0, 0}, {60, 0, 0}}}, spec);
    ASSERT_TRUE(cable) << cable.error;
    EXPECT_EQ(cable.value.connectors.size(), 2U);
    // A way between two places leaves room for it.
    PortRouteSpec way;
    way.bendRadius = 10.0;
    way.least = ConnectorLength(spec.pitch);
    const auto lines = ConnectPorts({{{0, 0, 0}, {1, 0, 0}}, {{0, 60, 0}, {1, 0, 0}}}, {}, way);
    ASSERT_TRUE(lines) << lines.error;
    EXPECT_TRUE(MakeHarness(lines.value, spec));
}

const RoutePort kRight{{0, 0, 0}, {1, 0, 0}};

TEST(PortRouteTest, PlacesThatFaceEachOtherGetOneLine) {
    const auto lines = ConnectPorts({kRight, {{300, 0, 0}, {-1, 0, 0}}}, {}, {});
    ASSERT_TRUE(lines) << lines.error;
    ASSERT_EQ(lines.value.size(), 1U);
}

TEST(PortRouteTest, RunsAlongTheAxesWithFewBends) {
    struct Case {
        RoutePort to;
        std::size_t bends;
    };
    for (const auto& [to, bends] : {Case{{{300, 200, 0}, {0, -1, 0}}, 1}, Case{{{300, 200, 0}, {-1, 0, 0}}, 2},
                                    Case{{{0, 200, 0}, {1, 0, 0}}, 2}, Case{{{300, 200, 100}, {0, -1, 0}}, 2},
                                    Case{{{-300, 200, 0}, {1, 0, 0}}, 2}}) {
        const auto lines = ConnectPorts({kRight, to}, {}, {});
        ASSERT_TRUE(lines) << lines.error;
        const auto& all = lines.value;
        EXPECT_NEAR(all.front().from.x, 0.0, 1.0e-9);
        EXPECT_GT(all.front().to.x, 0.0); // Straight out of the first part
        EXPECT_NEAR(all.back().to.x, to.at.x, 1.0e-9);
        EXPECT_NEAR(all.back().to.y, to.at.y, 1.0e-9);
        EXPECT_NEAR(all.back().to.z, to.at.z, 1.0e-9);
        for (const auto& line : all) {
            const int axes = (std::abs(line.to.x - line.from.x) > 1.0e-6 ? 1 : 0) +
                             (std::abs(line.to.y - line.from.y) > 1.0e-6 ? 1 : 0) +
                             (std::abs(line.to.z - line.from.z) > 1.0e-6 ? 1 : 0);
            EXPECT_EQ(axes, 1);
        }
        const auto runs = DescribePipe(all, 40.0);
        ASSERT_TRUE(runs) << runs.error;
        EXPECT_EQ(runs.value[0].bends.size(), bends);
        const auto pipe = MakePipe(all, {});
        ASSERT_TRUE(pipe) << pipe.error;
        ExpectSolid(pipe.value.parts[0].shape);
    }
}

TEST(PortRouteTest, ASmallOffsetIsCrossedAtAnAngle) {
    const auto lines = ConnectPorts({kRight, {{400, 30, 0}, {-1, 0, 0}}}, {}, {});
    ASSERT_TRUE(lines) << lines.error;
    const auto runs = DescribePipe(lines.value, 40.0);
    ASSERT_TRUE(runs) << runs.error;
    ASSERT_EQ(runs.value[0].bends.size(), 2U);
    EXPECT_LT(runs.value[0].bends[0].angle, 45.0);
}

TEST(PortRouteTest, StraightEndsAreKept) {
    PortRouteSpec spec;
    spec.straight = 100.0;
    const auto lines = ConnectPorts({kRight, {{0, 200, 0}, {1, 0, 0}}}, {}, spec);
    ASSERT_TRUE(lines) << lines.error;
    EXPECT_NEAR(lines.value.front().to.x, 100.0, 1.0e-9);
    spec.straight = 5.0;
    EXPECT_FALSE(ConnectPorts({kRight, {{0, 200, 0}, {1, 0, 0}}}, {}, spec));
}

TEST(PortRouteTest, PlacesJoinTheOpenEndsOfASketch) {
    const std::vector<FrameLine> middle{{{200, 200, 0}, {600, 200, 0}}, {{400, 200, 0}, {400, 500, 0}}};
    const std::vector<RoutePort> ports{{{800, 0, 0}, {-1, 0, 0}}, {{0, 0, 0}, {1, 0, 0}}, {{400, 500, 0}, {0, -1, 0}}};
    const auto lines = ConnectPorts(ports, middle, {});
    ASSERT_TRUE(lines) << lines.error;
    const auto ends = HarnessEnds(lines.value); // In the order of the places
    ASSERT_EQ(ends.size(), 3U);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(ends[i].x, ports[i].at.x, 1.0e-9) << i;
        EXPECT_NEAR(ends[i].y, ports[i].at.y, 1.0e-9) << i;
    }
    EXPECT_FALSE(ConnectPorts({ports[0], ports[1], ports[2], kRight}, middle, {}));
}

TEST(PortRouteTest, SaysWhatIsMissing) {
    EXPECT_FALSE(ConnectPorts({kRight}, {}, {}));
    EXPECT_FALSE(ConnectPorts({kRight, kRight}, {}, {}));
    EXPECT_FALSE(ConnectPorts({kRight, {{300, 0, 0}, {-1, 0, 0}}, {{0, 300, 0}, {-1, 0, 0}}}, {}, {}));
    EXPECT_FALSE(ConnectPorts({kRight, {{10, 0, 0}, {1, 0, 0}}}, {}, {}));
}

class RouteFeatureTest : public spark3d::tests::SketchModelTest {
protected:
    using Drawing = spark3d::tests::Drawing;
    using FeatureNode = document::FeatureNode;

    static FeatureNode Along(document::FeatureType type, const std::vector<std::string>& sketches,
                             std::unordered_map<std::string, double> values) {
        FeatureNode f;
        f.type = type;
        f.name = type == document::FeatureType::Pipe ? "Pipe" : "Harness";
        f.referenceFeatureIds = sketches;
        for (const auto& [name, value] : values) {
            f.parameters[name] = value;
        }
        return f;
    }
};

TEST_F(RouteFeatureTest, TubeIsOneBodyAndTheCutListHasItsBends) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {300, 0}, {300, 200}}, false));
    Add(Along(document::FeatureType::Pipe, {sketch},
              {{"kind", 0}, {"outerDiameter", 20}, {"thickness", 2}, {"radius", 40}}));
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_EQ(session.ListBodies()[0].name, "Tube 20x2");
    const auto rows = document::CutListOf(session);
    ASSERT_EQ(rows.size(), 1U);
    const double length = 260.0 + 160.0 + 0.5 * kPi * 40.0;
    EXPECT_NEAR(rows[0].length, length, 0.06);
    EXPECT_NEAR(rows[0].volume, length * Ring(20, 2), 1.0e-3 * rows[0].volume);
    EXPECT_TRUE(rows[0].bends.starts_with("260.0 / 0.0° / 90.0°; 160.0")) << rows[0].bends;
    const auto csv = document::CutListCsv(rows, 7850.0);
    EXPECT_NE(csv.find("\"Tube 20x2 (bent)\",482.8"), std::string::npos) << csv;
}

TEST_F(RouteFeatureTest, WeldedPipeHasABodyForEveryPiece) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {600, 0}, {600, 600}}, false));
    const auto id = Add(Along(document::FeatureType::Pipe, {sketch}, {{"kind", 1}, {"size", 5}, {"flanges", 1}}));
    ASSERT_EQ(session.ListBodies().size(), 5U);
    int pipes = 0;
    int elbows = 0;
    int flanges = 0;
    for (const auto& row : document::CutListOf(session)) {
        EXPECT_TRUE(row.bends.empty());
        const bool pipe = row.name.starts_with("Pipe ");
        EXPECT_EQ(row.length > 0.0, pipe) << row.name;
        pipes += pipe ? row.quantity : 0;
        elbows += row.name.starts_with("Elbow 90 deg ") ? row.quantity : 0;
        flanges += row.name.starts_with("Flange ") ? row.quantity : 0;
    }
    EXPECT_EQ(pipes, 2);
    EXPECT_EQ(elbows, 1);
    EXPECT_EQ(flanges, 2);

    auto f = *session.GetFeature(id);
    f.parameters["size"] = 99;
    EXPECT_FALSE(session.UpdateFeature(f).ok);
    f.parameters["size"] = 0;
    f.parameters["kind"] = 7;
    EXPECT_FALSE(session.UpdateFeature(f).ok);
}

TEST_F(RouteFeatureTest, FittingsAreInTheCutListAndSaved) {
    const auto main = Sketch(Drawing().Chain({{0, 0}, {900, 0}, {900, 600}}, false));
    const auto side = Sketch(Drawing().Chain({{300, 0}, {300, 500}}, false));
    const auto id = Add(Along(document::FeatureType::Pipe, {main, side},
                              {{"kind", 1}, {"size", 7}, {"branchSize", 6}, {"tees", 1}, {"pipeEnd", 1}, {"shortElbows", 1}, {"slope", 1}}));
    std::vector<std::string> names;
    for (const auto& row : document::CutListOf(session)) {
        names.insert(names.end(), static_cast<std::size_t>(row.quantity), row.name);
    }
    EXPECT_EQ(names.size(), 9U);
    for (const auto* name : {"Cap DN 80", "Cap DN 50", "Tee DN 80 x DN 50", "Pipe DN 80", "Pipe DN 50"}) {
        EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
    }
    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = document::ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    EXPECT_EQ(other.ListBodies().size(), session.ListBodies().size());

    auto f = *session.GetFeature(id);
    f.parameters["pipeEnd"] = 2;
    f.parameters["endSize"] = 4;
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_TRUE(std::ranges::any_of(session.ListBodies(), [](const auto& body) { return body.name == "Reducer DN 50 x DN 40"; }));
    f.parameters["endSize"] = 7;
    EXPECT_NE(session.UpdateFeature(f).error.find("smaller"), std::string::npos);
    f.parameters["size"] = 1;
    f.parameters["pipeEnd"] = 0;
    f.parameters["branchSize"] = 0;
    EXPECT_NE(session.UpdateFeature(f).error.find("short elbows"), std::string::npos);
}

TEST_F(RouteFeatureTest, HoseConnectsTwoBodies) {
    const auto first = Box(50, 50, 50);
    document::FeatureNode box;
    box.type = document::FeatureType::Box;
    box.origin = {500, 200, 100};
    box.parameters = {{"dx", 50}, {"dy", 50}, {"dz", 50}};
    const auto second = session.GetFeature(Add(box))->outputBodyId;
    auto f = Along(document::FeatureType::Pipe, {}, {{"kind", 3}, {"outerDiameter", 16}, {"thickness", 3}, {"radius", 80}, {"sleeves", 1}});
    const auto face = [&](const std::string& body, double x) {
        for (const auto& candidate : session.ListFaces(body)) {
            if (candidate.info.normal.x * x > 0.9) {
                return candidate.id;
            }
        }
        return std::string();
    };
    f.targetFaceIds = {face(first, 1.0), face(second, -1.0)};
    const auto id = Add(f);
    ASSERT_EQ(session.ListBodies().size(), 5U);
    EXPECT_EQ(session.ListBodies()[2].name, "Hose 16x3");
    const auto facts = document::DescribePipe(*session.GetFeature(id), session);
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_GE(facts.value.tightest, 80.0);
    const auto rows = document::CutListOf(session);
    ASSERT_FALSE(rows.empty());
    EXPECT_NEAR(rows[0].length, facts.value.runs[0].length, 0.06);
    auto longer = *session.GetFeature(id);
    longer.parameters["length"] = 580.0;
    const auto updated = session.UpdateFeature(longer);
    ASSERT_TRUE(updated.ok) << updated.error;
    EXPECT_NEAR(document::DescribePipe(*session.GetFeature(id), session).value.runs[0].length, 580.0, 0.1);
}

TEST_F(RouteFeatureTest, PipeFollowsTheEdgesOfABody) {
    const auto box = Box(500, 400, 300);
    auto f = Along(document::FeatureType::Pipe, {}, {{"kind", 0}});
    f.toolBodyId = box;
    f.targetEdgeIds = {session.ListEdges(box)[0].id};
    Add(f);
    ASSERT_EQ(session.ListBodies().size(), 2U);
    ASSERT_EQ(document::CutListOf(session).size(), 1U);
    EXPECT_GE(document::CutListOf(session)[0].length, 300.0);
    f.targetEdgeIds = {"no such edge"};
    EXPECT_FALSE(session.AddFeature(f).ok);
}

TEST_F(RouteFeatureTest, HarnessListsItsWiresAndIsSaved) {
    Drawing lines;
    lines.Chain({{0, 0}, {300, 0}, {300, 200}}, false);
    const auto sketch = Sketch(lines);
    auto f = Along(document::FeatureType::Harness, {sketch},
                   {{"count", 3}, {"wireFrom1", 0}, {"wireTo1", 1}, {"wireArea1", 0.5}, {"wireFrom2", 1},
                    {"wireTo2", 0}, {"wireArea2", 0.5}, {"wireFrom3", 0}, {"wireTo3", 1}, {"wireArea3", 1.5},
                    {"slack", 50}});
    Add(f);
    ASSERT_EQ(session.ListBodies().size(), 1U);
    const auto rows = document::CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0].name, "Wire 0.5 mm²");
    EXPECT_EQ(rows[0].quantity, 2);
    EXPECT_GT(rows[0].length, 500.0);
    EXPECT_LT(rows[0].length, 550.0);
    EXPECT_EQ(rows[1].quantity, 1);

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = document::ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    EXPECT_EQ(document::CutListOf(other).size(), 2U);
    EXPECT_NEAR(other.ListBodies()[0].volume, session.ListBodies()[0].volume, 1.0);
}

TEST_F(RouteFeatureTest, ConnectorsAreBodiesAndInTheCutList) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {300, 0}, {300, 200}}, false));
    const auto id = Add(Along(document::FeatureType::Harness, {sketch},
                              {{"count", 2}, {"wireFrom1", 0}, {"wireTo1", 1}, {"wireFrom2", 0}, {"wireTo2", 1},
                               {"connector1", 1}, {"connector2", 3}}));
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_EQ(session.ListBodies()[1].name, "Connector 2, 2.54 mm");
    EXPECT_EQ(session.ListBodies()[2].name, "Round connector 2, 2.54 mm");
    const auto rows = document::CutListOf(session);
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[1].name, "Connector 2, 2.54 mm");
    EXPECT_GT(rows[1].volume, 0.0);
    // Without the first one, the second keeps its ID.
    const auto second = session.ListBodies()[2].id;
    ASSERT_TRUE(session.SetParameter(id, "connector1", 0.0).ok);
    ASSERT_EQ(session.ListBodies().size(), 2U);
    EXPECT_EQ(session.ListBodies()[1].id, second);
}

} // namespace
