// Notes that measure holes, threads and chamfers.

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec2;

ModelBody Body(const std::string& id, const Shape& shape) {
    ModelBody body{id, shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

Shape Drilled(Shape shape, double x, double y, double radius, double depth) {
    const auto drill = KernelAdapter::MakeCylinder(radius, depth + 10.0, {{x, y, 20.0 - depth}, {0.0, 0.0, 1.0}});
    const auto done = KernelAdapter::Boolean(shape, drill.value, BooleanOp::Cut);
    EXPECT_TRUE(done.ok) << done.error;
    return done.value;
}

/// The index of the first round face with this radius.
int RoundFace(const Shape& shape, double radius) {
    const auto faces = KernelAdapter::EnumerateFaces(shape);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto cylinder = spark3d::kernel::DescribeCylinderFace(shape, static_cast<int>(i));
        if (cylinder && std::abs(cylinder.value.radius - radius) < 1.0e-9) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

Anchor PickedAt(const ViewGeometry& geometry, const Vec2& at) {
    const auto anchor = PickAnchor(geometry, at, 0.5, true);
    EXPECT_TRUE(anchor);
    return anchor.value_or(Anchor{});
}

TEST(DrawingNotes, NameThreads) {
    EXPECT_EQ(ThreadName(6.8, true, {0, 1.25}), "M8x1.25") << "Tap drill";
    EXPECT_EQ(ThreadName(6.647, true, {0, 1.25}), "M8x1.25") << "Core diameter";
    EXPECT_EQ(ThreadName(5.0, true, {0, 1.0}), "M6x1");
    EXPECT_EQ(ThreadName(1.25, true, {0, 0.35}), "M1.6x0.35");
    EXPECT_EQ(ThreadName(10.0, false, {0, 1.5, 0.0, false, true}), "M10x1.5-LH");
    EXPECT_EQ(ThreadName(25.4 / 4.0, false, {0, 25.4 / 20.0, 0.0, true}), "1/4-20 UNC");
    EXPECT_EQ(ThreadName(25.4 / 4.0, false, {0, 25.4 / 28.0, 0.0, true}), "1/4-28 UNF");
    EXPECT_EQ(ThreadName(25.4 * 0.201, true, {0, 25.4 / 20.0, 0.0, true}), "1/4-20 UNC") << "Tap drill no. 7";
    EXPECT_EQ(ThreadName(25.4 / 2.0, false, {0, 25.4 / 16.0, 0.0, true}), "1/2-16 UN");
}

TEST(DrawingNotes, SayTheSizeOfHoles) {
    Shape plate = KernelAdapter::MakeBox(60.0, 40.0, 20.0).value;
    plate = Drilled(plate, 10.0, 10.0, 4.0, 25.0);
    plate = Drilled(plate, 50.0, 10.0, 4.0, 25.0);
    plate = Drilled(plate, 30.0004, 25.0, 3.4, 15.0);
    plate = Drilled(plate, 10.0, 30.0, 3.0, 25.0);
    plate = Drilled(plate, 10.0, 30.0, 6.0, 5.0); // A counterbore
    auto body = Body("body", plate);
    body.threads = {{RoundFace(plate, 3.4), 1.25, 12.0}};
    ASSERT_GE(body.threads[0].face, 0);
    const Model model({body});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    View view;
    view.frame = FrameOf(StandardView::Top);
    view.at = {100.0, 100.0};
    const int top = AddView(drawing, sheet, view);
    const auto lines = model.Geometry(sheet, *FindView(sheet, top));
    ASSERT_EQ(lines->error, "");

    const auto text = [&](const Vec2& at, DimensionStandard standard) { return HoleNoteText(*lines, PickedAt(*lines, at), 1.0, standard).value_or("none"); };
    EXPECT_EQ(text({14.0, 10.0}, DimensionStandard::Asme), "2X Ø8 THRU");
    EXPECT_EQ(text({14.0, 10.0}, DimensionStandard::Iso), "2x Ø8 THRU");
    EXPECT_EQ(text({33.4, 25.0}, DimensionStandard::Asme), "Ø6.8 \u21a7" "15\nM8x1.25 \u21a7" "12");
    EXPECT_EQ(text({33.4, 25.0}, DimensionStandard::Iso), "Ø6.8 x 15 DEEP\nM8x1.25 x 12 DEEP");
    EXPECT_EQ(text({16.0, 30.0}, DimensionStandard::Asme), "Ø6 THRU\n\u2334Ø12 \u21a7" "5") << "From the counterbore";
    EXPECT_EQ(text({30.0, 0.0}, DimensionStandard::Asme), "none") << "A straight edge";

    Note note;
    note.kind = NoteKind::Hole;
    note.view = top;
    note.at = {180.0, 110.0};
    note.text = "<NOTE>\nREAM";
    note.anchors = {PickedAt(*lines, {14.0, 10.0})};
    const int id = AddNote(drawing, sheet, note);
    auto graphics = Compose(drawing, 0, model, {});
    EXPECT_TRUE(graphics.lost.empty());
    const auto shows = [&](const std::string& what) {
        return std::any_of(graphics.labels.begin(), graphics.labels.end(), [&](const Label& label) { return label.owner == id && label.text.find(what) != std::string::npos; });
    };
    EXPECT_TRUE(shows("Ø8"));
    EXPECT_TRUE(shows("REAM"));

    // A crop takes the note away together with its hole, and keeps it as long as the hole is there.
    FindView(sheet, top)->crop = Region{false, {25.0, 5.0}, {55.0, 35.0}};
    graphics = Compose(drawing, 0, model, {});
    EXPECT_FALSE(shows("Ø8"));
    EXPECT_TRUE(graphics.lost.empty());
    FindView(sheet, top)->crop = Region{false, {5.0, 5.0}, {25.0, 20.0}};
    graphics = Compose(drawing, 0, model, {});
    EXPECT_TRUE(shows("2X Ø8")) << "The other one still counts";
    FindView(sheet, top)->crop.reset();

    // The file keeps it, and a part without the hole says so.
    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), Serialize(drawing));
    EXPECT_EQ(FindNote(read.value.sheets[0], id)->kind, NoteKind::Hole);
    graphics = Compose(drawing, 0, Model({Body("body", KernelAdapter::MakeBox(60.0, 40.0, 20.0).value)}), {});
    EXPECT_EQ(graphics.lost, std::vector<int>{id});
    EXPECT_TRUE(shows("?"));
}

TEST(DrawingNotes, NameTheThreadOfAShaft) {
    const Shape shaft = KernelAdapter::MakeCylinder(5.0, 40.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    auto body = Body("body", shaft);
    body.threads = {{RoundFace(shaft, 5.0), 1.5, 20.0}};
    const Model model({body});
    Drawing drawing = NewDrawing();
    View view;
    view.frame = FrameOf(StandardView::Front);
    const int front = AddView(drawing, drawing.sheets[0], view);
    const auto lines = model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], front));
    EXPECT_EQ(HoleNoteText(*lines, PickedAt(*lines, {2.0, 40.0}), 1.0, DimensionStandard::Asme).value_or("none"), "M10x1.5 X 20");
}

TEST(DrawingNotes, MeasureChamfers) {
    const Shape box = KernelAdapter::MakeBox(60.0, 40.0, 20.0).value;
    // The edge along y at the upper right
    int corner = -1;
    const auto edges = KernelAdapter::EnumerateEdges(box);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& at = edges[i].midpoint;
        if (std::abs(at.x - 60.0) < 1.0e-6 && std::abs(at.y - 20.0) < 1.0e-6 && std::abs(at.z - 20.0) < 1.0e-6) {
            corner = static_cast<int>(i);
        }
    }
    ASSERT_GE(corner, 0);
    const auto cut = KernelAdapter::ChamferEdges(box, {corner}, 2.0);
    ASSERT_TRUE(cut.ok) << cut.error;
    const Model model({Body("body", cut.value)});
    Drawing drawing = NewDrawing();
    View view;
    view.frame = FrameOf(StandardView::Front);
    const int front = AddView(drawing, drawing.sheets[0], view);
    const auto lines = model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], front));
    const auto slanted = PickAnchor(*lines, {58.7, 19.3}, 0.1, false);
    const auto upper = PickAnchor(*lines, {20.0, 20.0}, 0.5, false);
    const auto lower = PickAnchor(*lines, {20.0, 0.0}, 0.5, false);
    ASSERT_TRUE(slanted && upper && lower);
    EXPECT_EQ(ChamferNoteText(*lines, *slanted, *upper, 1.0, DimensionStandard::Asme).value_or("none"), "2 X 45°");
    EXPECT_EQ(ChamferNoteText(*lines, *slanted, *upper, 25.4, DimensionStandard::Asme).value_or("none"), ".079 X 45°");
    EXPECT_FALSE(ChamferNoteText(*lines, *upper, *lower, 1.0, DimensionStandard::Asme)) << "Parallel";
}

/// A shaft along x with a chamfer at the left end, and a keyway that is open there and faces `side`.
Shape KeyedShaft(const spark3d::kernel::Vec3& side) {
    Shape shaft = KernelAdapter::MakeCylinder(10.0, 60.0, {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}}).value;
    std::vector<int> end;
    const auto edges = KernelAdapter::EnumerateEdges(shaft);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].radius > 0.0 && std::abs(edges[i].center.x) < 1.0e-6) {
            end.push_back(static_cast<int>(i));
        }
    }
    shaft = KernelAdapter::ChamferEdges(shaft, end, 2.0).value;
    const auto key = KernelAdapter::MakeBox(30.0, side.y != 0.0 ? 10.0 : 6.0, side.y != 0.0 ? 6.0 : 10.0).value;
    const spark3d::kernel::Vec3 corner = side.y < 0.0 ? spark3d::kernel::Vec3{-5.0, -16.0, -3.0} : spark3d::kernel::Vec3{-5.0, -3.0, 6.0};
    const auto cut = KernelAdapter::Boolean(shaft, spark3d::kernel::PlaceOnFrame(key, {corner, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}).value, BooleanOp::Cut);
    EXPECT_TRUE(cut.ok) << cut.error;
    return cut.value;
}

TEST(DrawingNotes, MeasureTheChamferOfATurnedPart) {
    const Model model({Body("shaft", KeyedShaft({0.0, 0.0, 1.0}))});
    Drawing drawing = NewDrawing();
    View view;
    view.frame = FrameOf(StandardView::Front);
    const int front = AddView(drawing, drawing.sheets[0], view);
    const auto lines = model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], front));
    const auto slanted = PickAnchor(*lines, {0.9, -8.9}, 0.3, false);
    const auto level = PickAnchor(*lines, {40.0, -10.0}, 0.3, false);
    ASSERT_TRUE(slanted && level);
    EXPECT_TRUE(slanted->edge.starts_with(kSideOfFace)) << slanted->edge;
    EXPECT_EQ(ChamferNoteText(*lines, *slanted, *level, 1.0, DimensionStandard::Asme).value_or("none"), "2 X 45\u00b0");
    Note note;
    note.kind = NoteKind::Chamfer;
    note.text = kMeasuredText;
    note.anchors = {*slanted, *level};
    EXPECT_EQ(TextOf(note, *lines, 1.0, DimensionStandard::Asme).value_or("lost"), "2 X 45\u00b0");
    const auto tip = TipOf(note, *lines, {-20.0, -30.0});
    ASSERT_TRUE(tip);
    EXPECT_NEAR(tip->u, 1.0, 1.0e-6);
    EXPECT_NEAR(tip->v, -9.0, 1.0e-6);
}

TEST(DrawingNotes, TheEndOfAShaftWithAKeywayCanBeMeasured) {
    for (const spark3d::kernel::Vec3 side : {spark3d::kernel::Vec3{0.0, 0.0, 1.0}, spark3d::kernel::Vec3{0.0, -1.0, 0.0}}) {
        SCOPED_TRACE(side.z > 0.0 ? "keyway at the top" : "keyway towards the viewer");
        const Model model({Body("shaft", KeyedShaft(side))});
        Drawing drawing = NewDrawing();
        View view;
        view.frame = FrameOf(StandardView::Front);
        const int front = AddView(drawing, drawing.sheets[0], view);
        const auto& shown = *FindView(drawing.sheets[0], front);
        const auto lines = model.Geometry(drawing.sheets[0], shown);
        const auto left = PickAnchor(*lines, {0.0, -5.0}, 0.5, false);
        const auto right = PickAnchor(*lines, {60.0, -5.0}, 0.5, false);
        ASSERT_TRUE(left);
        ASSERT_TRUE(right);
        EXPECT_EQ(left->kind, AnchorKind::Whole);
        const auto place = Locate(*lines, *left);
        ASSERT_TRUE(place);
        EXPECT_NEAR(std::min(place->from.v, place->to.v), -8.0, 1.0e-6);
        const auto length = MakeDimension(shown, *lines, {*left, *right}, {30.0, -25.0});
        ASSERT_TRUE(length.ok) << length.error;
        EXPECT_NEAR(Measure(*lines, length.value).value_or(0.0), 60.0, 1.0e-6);
        EXPECT_TRUE(length.value.suffix.empty()) << "a length, no angle";
        EXPECT_TRUE(MakeDimension(shown, *lines, {*left}, {-10.0, 0.0}).ok);
    }
}

TEST(DrawingNotes, CountEqualChamfersAndRadii) {
    const Shape box = KernelAdapter::MakeBox(60.0, 40.0, 20.0).value;
    std::vector<int> upper;
    std::vector<int> upright;
    const auto edges = KernelAdapter::EnumerateEdges(box);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& at = edges[i].midpoint;
        if (std::abs(at.y - 20.0) < 1.0e-6 && std::abs(at.z - 20.0) < 1.0e-6) {
            upper.push_back(static_cast<int>(i));
        } else if (std::abs(at.z - 10.0) < 1.0e-6) {
            upright.push_back(static_cast<int>(i));
        }
    }
    ASSERT_EQ(upper.size(), 2U);
    ASSERT_EQ(upright.size(), 4U);
    const Model chamfered({Body("body", KernelAdapter::ChamferEdges(box, upper, 2.0).value)});
    Drawing drawing = NewDrawing();
    auto& sheet = drawing.sheets[0];
    View view;
    view.frame = FrameOf(StandardView::Front);
    const int front = AddView(drawing, sheet, view);
    view.frame = FrameOf(StandardView::Top);
    const int top = AddView(drawing, sheet, view);
    const auto lines = chamfered.Geometry(sheet, *FindView(sheet, front));
    const auto slanted = PickAnchor(*lines, {58.7, 19.3}, 0.1, false);
    const auto flat = PickAnchor(*lines, {20.0, 20.0}, 0.5, false);
    ASSERT_TRUE(slanted && flat);
    EXPECT_EQ(ChamferNoteText(*lines, *slanted, *flat, 1.0, DimensionStandard::Asme).value_or("none"), "2X 2 X 45\u00b0");

    // Words before the size may have said already how many there are.
    Note note;
    note.kind = NoteKind::Chamfer;
    note.view = front;
    note.anchors = {*slanted, *flat};
    note.text = std::string("4X ") + kMeasuredText;
    EXPECT_EQ(TextOf(note, *lines, 1.0, DimensionStandard::Asme).value_or("none"), "4X 2 X 45\u00b0");

    const Model rounded({Body("body", KernelAdapter::FilletEdges(box, upright, 5.0).value)});
    const auto seen = rounded.Geometry(sheet, *FindView(sheet, top));
    const auto arc = std::find_if(seen->edges.begin(), seen->edges.end(), [](const SourceEdge& edge) { return edge.visible && edge.kind == SourceEdge::Kind::Circle; });
    ASSERT_NE(arc, seen->edges.end());
    const auto size = MakeDimension(*FindView(sheet, top), *seen, {{arc->body, arc->edge, AnchorKind::Whole, arc->middle}}, {0.0, 0.0});
    ASSERT_TRUE(size.ok) << size.error;
    EXPECT_EQ(size.value.prefix, "4x R");
}

TEST(DrawingNotes, BendsAndPunchesOfAFlatPattern) {
    const auto line = [](Vec2 a, Vec2 b) {
        Curve curve;
        curve.points = {a, b};
        return curve;
    };
    const auto circle = [](Vec2 center, double radius) {
        Curve curve;
        curve.kind = Curve::Kind::Arc;
        curve.center = center;
        curve.radius = radius;
        curve.sweep = 2.0 * 3.14159265358979323846;
        curve.points = {{center.u + radius, center.v}, {center.u + radius, center.v}};
        return curve;
    };
    FlatSheet sheet;
    sheet.body = "sheet";
    sheet.outline = {line({0, 0}, {80, 0}), line({80, 0}, {80, 40}), line({80, 40}, {0, 40}), line({0, 40}, {0, 0}), circle({15, 10}, 4), circle({15, 30}, 4)};
    sheet.bends = {{"Flange 1", 90.0, 2.0, true, 0.44, 5.0, {{{40, 0}, {40, 18}}, {{40, 24}, {40, 40}}}}, {"Flange 2", 45.0, 3.0, false, 0.44, 5.0, {{{60, 0}, {60, 40}}}}};
    sheet.punches = {{"Punch 1", FlatPunch::Kind::Round, 8.0, 5.0, 2.0, true, 4.0, {{15, 10}, {15, 30}}}};
    const Model model({}, {}, {}, {sheet});
    Drawing drawing = NewDrawing();
    View view;
    view.flat = "sheet";
    view.at = {200, 150};
    const int id = AddView(drawing, drawing.sheets[0], view);
    const auto flat = model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], id));
    ASSERT_TRUE(flat->error.empty()) << flat->error;
    const auto whole = [&](const char* edge) { return Anchor{"sheet", edge, AnchorKind::Whole, {}}; };
    constexpr auto kAsme = DimensionStandard::Asme;
    EXPECT_EQ(BendNoteText(*flat, whole("Flange 1 2/2"), 1.0, kAsme).value_or("none"), "UP 90° R2");
    EXPECT_EQ(BendNoteText(*flat, whole("Flange 2 1/1"), 25.4, kAsme).value_or("none"), "DOWN 45° R.118");
    EXPECT_FALSE(BendNoteText(*flat, whole("flat 1/6"), 1.0, kAsme)) << "An outer edge";
    EXPECT_EQ(PunchNoteText(*flat, whole("flat 5/6"), 1.0, kAsme).value_or("none"), "2X Ø8");
    EXPECT_FALSE(PunchNoteText(*flat, whole("flat 1/6"), 1.0, kAsme));
    EXPECT_FALSE(PunchNoteText(*flat, whole("Flange 1 1/2"), 1.0, kAsme));

    Note note;
    note.view = id;
    note.text = kMeasuredText;
    note.at = {250, 200};
    note.kind = NoteKind::Punch;
    note.anchors = {whole("flat 6/6")};
    AddNote(drawing, drawing.sheets[0], note);
    note.kind = NoteKind::Bend;
    note.anchors = {whole("Flange 2 1/1")};
    AddNote(drawing, drawing.sheets[0], note);
    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.sheets[0].notes.size(), 2U);
    EXPECT_EQ(read.value.sheets[0].notes[0].kind, NoteKind::Punch);
    EXPECT_EQ(read.value.sheets[0].notes[1].kind, NoteKind::Bend);
    EXPECT_EQ(read.value.sheets[0].notes[1].anchors[0].edge, "Flange 2 1/1");
    // A sheet that lost its bend says so.
    sheet.bends.pop_back();
    EXPECT_FALSE(Compose(drawing, 0, Model({}, {}, {}, {sheet}), {}).lost.empty());
}

} // namespace
