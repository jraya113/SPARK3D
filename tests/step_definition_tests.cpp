// What a STEP file says besides shapes, sizes, and plain tolerances: views, data about the part, and rarer tolerances.
#include "plate_with_hole.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/product_data.hpp"
#include "spark3d/mbd/step_product.hpp"
#include "spark3d/mbd/step_views.hpp"
#include "step_completion.hpp"
#include "step_text.hpp"

#include <algorithm>
#include <memory>

namespace {

using namespace spark3d;
using drawing::Characteristic;
using drawing::GeometricTolerance;
using drawing::Sign;

class StepDefinition : public PlateWithHole {
protected:
    int Write(std::vector<mbd::Reference> on, decltype(mbd::Annotation::content) content) {
        const mbd::PartFeatures part(session);
        mbd::Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        mbd::Place(item, part, {}, set.textHeight, mbd::Shown(set, part));
        set.items.push_back(std::move(item));
        return set.items.back().id;
    }
    /// Another document with the parts of the file
    std::vector<std::string> Import(const io::AssemblyDocument& read) {
        std::vector<std::string> bodies;
        for (const auto& part : read.roots) {
            document::FeatureNode imported;
            imported.type = document::FeatureType::ImportedBody;
            imported.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(part.shape).value);
            bodies.push_back(other->AddFeature(imported).affectedBodyIds.at(0));
        }
        return bodies;
    }
    /// Writes one tolerance and the datums A, B, and gives the texts of all that is read again.
    std::vector<std::string> ThereAndBack(const std::vector<mbd::Reference>& on, const GeometricTolerance& tolerance) {
        set = {};
        other = std::make_unique<document::DocumentSession>();
        Write({Flat({0.0, 0.0, -1.0})}, Sign(drawing::Datum{"A"}));
        Write({Flat({-1.0, 0.0, 0.0})}, Sign(drawing::Datum{"B"}));
        Write(on, Sign(tolerance));
        auto out = Parts();
        mbd::AddToFile(set, mbd::PartFeatures(session), {}, out);
        const auto read = Back(out);
        const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});
        EXPECT_EQ(taken.leftOut, 0);
        return Texts(taken.set, *other);
    }
    static std::vector<std::string> Texts(const mbd::AnnotationSet& from, const document::ICommandSession& of) {
        const mbd::PartFeatures part(of);
        std::vector<std::string> out;
        for (const auto& item : from.items) {
            out.push_back(mbd::Describe(item, part));
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    mbd::AnnotationSet set;
    std::unique_ptr<document::DocumentSession> other = std::make_unique<document::DocumentSession>();
};

TEST_F(StepDefinition, RareTolerancesComeBackAsTheyWere) {
    const auto top = Flat({0.0, 0.0, 1.0});
    const auto hole = HoleFace();
    struct Case {
        mbd::Reference on;
        GeometricTolerance tolerance;
    };
    const std::vector<Case> cases{
        {hole, {Characteristic::Position, true, "0.4(M)", {"A", "B"}, {{std::nullopt, true, "0.1(M)", {"A"}}}}},
        {hole, {Characteristic::Position, true, "0.4", {"A", "B"}, {{Characteristic::Perpendicularity, true, "0.05", {"A"}}}}},
        {top, {Characteristic::SurfaceProfile, false, "0.3", {"A"}, {}, drawing::ToleranceReach::AllAround}},
        {top, {Characteristic::SurfaceProfile, false, "0.5", {"A", "B"}, {}, drawing::ToleranceReach::AllOver}},
        {top, {Characteristic::SurfaceProfile, false, "0.5(U)0.2", {"A"}}},
        {top, {Characteristic::Flatness, false, "0.1/25 X 25", {}}},
        {hole, {Characteristic::Position, true, "0.2(M)(P)20", {"A", "B"}}},
    };
    for (const auto& one : cases) {
        const auto got = ThereAndBack({one.on}, one.tolerance);
        EXPECT_EQ(got, Texts(set, session)) << one.tolerance.value;
    }
}

TEST_F(StepDefinition, SignsOfACommonDatumHaveTheirNames) {
    const GeometricTolerance tolerance{Characteristic::Position, true, "0.3", {"A(M)-B(M)"}};
    const auto texts = ThereAndBack({HoleFace()}, tolerance);
    EXPECT_NE(std::find(texts.begin(), texts.end(), "\u00d80.3 | A(M)-B(M)"), texts.end());
    const auto text = FileText();
    std::size_t count = 0;
    for (auto at = text.find("(SIMPLE_DATUM_REFERENCE_MODIFIER(.MAXIMUM_MATERIAL_REQUIREMENT.))"); at != std::string::npos;
         at = text.find("(SIMPLE_DATUM_REFERENCE_MODIFIER(.MAXIMUM", at + 1)) {
        ++count;
    }
    EXPECT_EQ(count, 2u);
}

TEST_F(StepDefinition, TargetsTexturesAndNotesStayWhatTheyAre) {
    const auto bottom = Flat({0.0, 0.0, -1.0});
    Write({bottom}, Sign(drawing::Datum{"A"}));
    Write({bottom}, mbd::Note{"DATUM TARGET A1, \u00d810"});
    Write({Flat({0.0, 0.0, 1.0})}, Sign(drawing::SurfaceTexture{drawing::SurfaceProcess::Machined, "Ra 1.6"}));
    Write({HoleFace()}, mbd::Note{"DEBURR\n0.2 MAX"});
    auto out = Parts();
    mbd::AddToFile(set, mbd::PartFeatures(session), {}, out);
    const auto read = Back(out);
    EXPECT_NE(FileText().find("PLACED_DATUM_TARGET_FEATURE"), std::string::npos);
    const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});
    EXPECT_EQ(Texts(taken.set, *other), Texts(set, session));
}

TEST_F(StepDefinition, EqualHolesKeepTheirOthers) {
    document::FeatureNode second;
    second.type = document::FeatureType::Hole;
    second.targetBodyId = body;
    second.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
    second.origin = {60.0, 15.0, 12.0};
    second.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", 20.0}};
    ASSERT_TRUE(session.AddFeature(second).ok);
    std::vector<mbd::Reference> holes;
    const mbd::PartFeatures part(session);
    for (const auto& face : part.Faces()) {
        if (part.Find(face)->shape == mbd::Feature::Shape::Cylinder) {
            holes.push_back(face);
        }
    }
    ASSERT_EQ(holes.size(), 2u);
    Write({Flat({0.0, 0.0, -1.0})}, Sign(drawing::Datum{"A"}));
    Write({holes[0]}, Sign(GeometricTolerance{Characteristic::Position, true, "0.1", {"A"}}));
    set.items.back().also = {holes[1]};
    auto out = Parts();
    mbd::AddToFile(set, part, {}, out);
    const auto read = Back(out);
    const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});
    ASSERT_EQ(taken.set.items.size(), 2u);
    EXPECT_EQ(taken.set.items.back().also.size(), 1u);
}

TEST_F(StepDefinition, AHoleCalloutIsOneSizeAgain) {
    document::FeatureNode second;
    second.type = document::FeatureType::Hole;
    second.targetBodyId = body;
    second.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
    second.origin = {60.0, 25.0, 12.0};
    second.parameters = {{"kind", static_cast<double>(kernel::HoleType::Countersink)}, {"diameter", 6.0}, {"throughAll", 1.0}, {"headDiameter", 11.0}, {"headAngleDeg", 90.0}};
    ASSERT_TRUE(session.AddFeature(second).ok);
    const mbd::PartFeatures part(session);
    mbd::Reference wall;
    for (const auto& face : part.Faces()) {
        if (part.Find(face)->shape == mbd::Feature::Shape::Cylinder && part.Find(face)->radius < 4.0) {
            wall = face;
        }
    }
    mbd::Size whole;
    whole.kind = mbd::SizeKind::Diameter;
    whole.tolerance = mbd::SizeTolerance::Symmetric;
    whole.wholeHole = true;
    Write({wall}, whole);
    const auto cone = mbd::StepOfHole(wall, mbd::Feature::Shape::Cone, part);
    ASSERT_TRUE(cone);
    mbd::Size angle;
    angle.kind = mbd::SizeKind::Angle;
    angle.tolerance = mbd::SizeTolerance::Symmetric;
    angle.upper = 1.0;
    Write({*cone}, angle);
    auto out = Parts();
    mbd::AddToFile(set, part, {}, out);
    const auto read = Back(out);
    EXPECT_NE(FileText().find("ANGULAR_SIZE("), std::string::npos);
    EXPECT_GT(read.annotations.size(), 2u) << "The countersink has its diameter as data for other programs";
    const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});
    EXPECT_EQ(Texts(taken.set, *other), Texts(set, session));
    ASSERT_EQ(taken.set.items.size(), 2u);
    EXPECT_TRUE(std::get<mbd::Size>(taken.set.items[0].content).wholeHole || std::get<mbd::Size>(taken.set.items[1].content).wholeHole);
}

TEST_F(StepDefinition, ViewsKeepCameraAnnotationsAndSection) {
    Write({Flat({0.0, 0.0, -1.0})}, Sign(drawing::Datum{"A"}));
    const int noteId = Write({Flat({0.0, 0.0, 1.0})}, mbd::Note{"TOP"});
    document::Representations views;
    auto& front = *views.FindView(document::AddView(views, "Front"));
    front.camera = document::PresentationCamera{{40.0, -200.0, 6.0}, {40.0, 25.0, 6.0}, {0.0, 0.0, 1.0}, 45.0, 30.0, true, {}};
    front.annotations = std::set<int>{noteId};
    document::ViewSection section;
    section.first = {{40.0, 15.0, 6.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
    front.section = section;
    auto& above = *views.FindView(document::AddView(views, "\u00dcber 'A'"));
    above.annotations.reset();
    above.section.reset();
    above.camera = document::PresentationCamera{{40.0, 25.0, 300.0}, {40.0, 25.0, 12.0}, {0.0, 1.0, 0.0}, 100.0, 30.0, false, {}};
    views.FindView(document::AddView(views, "Without a camera"))->camera.reset();

    auto out = Parts();
    const auto places = mbd::AddToFile(set, mbd::PartFeatures(session), {}, out);
    mbd::AddViewsToFile(views, places, {}, out);
    ASSERT_EQ(out.views.size(), 2u);
    const auto read = Back(out);
    ASSERT_EQ(read.views.size(), 2u);
    const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});

    document::Representations got;
    EXPECT_EQ(mbd::TakeViewsFromFile(read, taken.ids, got), 2);
    EXPECT_EQ(got.activeView, 0);
    const auto near = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        for (std::size_t i = 0; i < 3; ++i) {
            EXPECT_NEAR(a[i], b[i], 1.0e-6);
        }
    };
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& was = views.views[i];
        const auto& is = got.views[i];
        EXPECT_EQ(is.name, was.name);
        ASSERT_TRUE(is.camera);
        near(is.camera->position, was.camera->position);
        near(is.camera->focalPoint, was.camera->focalPoint);
        near(is.camera->viewUp, was.camera->viewUp);
        EXPECT_EQ(is.camera->parallelProjection, was.camera->parallelProjection);
    }
    EXPECT_NEAR(got.views[0].camera->parallelScale, 45.0, 1.0e-6);
    EXPECT_NEAR(got.views[1].camera->viewAngle, 30.0, 1.0e-6);
    ASSERT_TRUE(got.views[0].annotations);
    ASSERT_EQ(got.views[0].annotations->size(), 1u);
    EXPECT_EQ(mbd::Describe(*taken.set.Find(*got.views[0].annotations->begin()), mbd::PartFeatures(*other)),
              mbd::Describe(*set.Find(noteId), mbd::PartFeatures(session)));
    EXPECT_EQ(got.views[1].annotations->size(), 2u);
    ASSERT_TRUE(got.views[0].section); // The side that is cut off is the same.
    EXPECT_NEAR(got.views[0].section->first.normal.y, -1.0, 1.0e-9);
    EXPECT_NEAR(got.views[0].section->first.origin.y, 15.0, 1.0e-9);
    EXPECT_FALSE(got.views[1].section);
}

TEST_F(StepDefinition, TheFileSaysWhatThePartIs) {
    document::ProjectProperties own;
    own.partNumber = "AB-1204";
    own.revision = "C";
    own.title = "Plate";
    own.designer = "Someone";
    own.cost = "12";
    ASSERT_TRUE(document::StoreProjectProperties(session, own).ok);
    set.notes = "BREAK ALL EDGES 0.2 \u00b10.1\nALL SIZES IN mm";
    auto out = Parts();
    out.roots.front().name = "Tr\u00e4ger";
    mbd::AddProductToFile(session, set, {body}, out);
    EXPECT_TRUE(mbd::HasDefinition(out));
    const auto read = Back(out);
    EXPECT_EQ(read.roots.front().name, "Tr\u00e4ger");
    EXPECT_EQ(read.product.number, "AB-1204");
    EXPECT_EQ(read.product.revision, "C");
    EXPECT_EQ(FileText().find("Someone"), std::string::npos);

    Import(read);
    mbd::AnnotationSet taken;
    EXPECT_TRUE(mbd::TakeProductFromFile(read, *other, taken));
    const auto got = document::ParseProjectProperties(other->Record(document::kProjectRecord));
    EXPECT_EQ(got.partNumber, "AB-1204");
    EXPECT_EQ(got.revision, "C");
    EXPECT_EQ(got.title, "Plate");
    EXPECT_EQ(taken.notes, set.notes);
    EXPECT_FALSE(mbd::TakeProductFromFile(read, *other, taken)); // What the document says stays.
}

TEST_F(StepDefinition, WhatThePartSaysAboutItselfIsNoMaterial) {
    set.notes = "BREAK ALL EDGES";
    for (const bool hasMaterial : {false, true}) {
        auto out = Parts();
        out.roots.front().name = "Tr\u00e4ger";
        if (hasMaterial) {
            out.roots.front().material = "Steel";
            out.roots.front().density = 7.85e-6;
        }
        mbd::AddProductToFile(session, set, {body}, out);
        const auto read = Back(out);
        EXPECT_EQ(read.roots.front().material, hasMaterial ? "Steel" : "");
        EXPECT_NEAR(read.roots.front().density, out.roots.front().density, 1.0e-9);
    }
}

TEST_F(StepDefinition, EveryCopyOfAPartHasItsOwnDatums) {
    Write({Flat({0.0, 0.0, -1.0})}, Sign(drawing::Datum{"A"}));
    set.items.back().hidden = true; // The tolerance still needs it.
    Write({HoleFace()}, Sign(GeometricTolerance{Characteristic::Perpendicularity, true, "0.1", {"A"}}));
    ASSERT_TRUE(session.SetRecord(mbd::kAnnotationsRecord, mbd::Serialize(set)).ok);
    const auto part = std::filesystem::temp_directory_path() / "spark3d_copies.spark";
    ASSERT_TRUE(document::SaveDocument(session.ExportState(), part).ok);
    document::DocumentSession assembly;
    document::ComponentLibrary library;
    io::AssemblyDocument out;
    std::vector<std::string> bodies;
    for (const double at : {0.0, 200.0}) {
        document::FeatureNode node;
        node.type = document::FeatureType::Component;
        node.componentFile = document::ComponentFileName(part);
        node.component = library.Load(node.componentFile);
        node.plane = document::PlaceFromAngles({at, 0.0, 0.0}, {});
        bodies.push_back(assembly.AddFeature(node).affectedBodyIds.at(0));
        io::AssemblyNode root;
        root.name = bodies.back();
        root.shape = assembly.GetBodyShape(bodies.back()).value;
        out.roots.push_back(root);
    }
    const auto places = mbd::AddPartsToFile(mbd::ComponentAnnotations(assembly, true), mbd::PartFeatures(assembly), bodies, {}, out);
    EXPECT_EQ(places, (std::vector<std::size_t>{0, 1, 2, 3}));
    const auto read = Back(out);
    EXPECT_NE(FileText().find(",'A')"), std::string::npos);
    EXPECT_EQ(FileText().find("A~"), std::string::npos) << "The numbers are only for the way through Open CASCADE";
    const auto taken = mbd::ReadFromFile(read, Import(read), *other, {});
    EXPECT_EQ(taken.leftOut, 0);
    const mbd::PartFeatures there(*other);
    std::vector<std::string> texts;
    for (const auto& item : taken.set.items) { // Each on its own copy
        ASSERT_FALSE(item.on.empty());
        texts.push_back((there.Find(item.on[0])->middle.x > 150.0 ? "2: " : "1: ") + mbd::Describe(item, there));
    }
    std::sort(texts.begin(), texts.end());
    EXPECT_EQ(texts, (std::vector<std::string>{"1: A", "1: \u00d80.1 | A", "2: B", "2: \u00d80.1 | B"}));
    std::filesystem::remove(part);
}

TEST(StepText, AFitInOneWordIsDivided) {
    const auto prepared = io::PrepareStepFile(
        "ISO-10303-21;\nDATA;\n#1=FLATNESS_TOLERANCE('','',#2,#3);\n#4=LIMITS_AND_FITS('G6','hole','','');\n"
        "#5=LIMITS_AND_FITS('H','hole','7','');\nENDSEC;\nEND-ISO-10303-21;\n");
    ASSERT_TRUE(prepared);
    EXPECT_NE(prepared->text.find("#4=LIMITS_AND_FITS('G','hole','6','')"), std::string::npos) << prepared->text;
    EXPECT_NE(prepared->text.find("#5=LIMITS_AND_FITS('H','hole','7','')"), std::string::npos);
}

TEST(StepText, EntitiesAreChangedByTheirNumbers) {
    io::StepFileText file(
        "ISO-10303-21;\nDATA;\n#1=PRODUCT('A;#2','it''s','',(#3));\n#3=PRODUCT_CONTEXT('',#4,'mechanical');\n"
        "#5=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\nENDSEC;\nEND-ISO-10303-21;\n");
    EXPECT_EQ(file.All("PRODUCT"), std::vector<int>{1});
    auto fields = file.Fields(1, "PRODUCT");
    ASSERT_TRUE(fields);
    ASSERT_EQ(fields->size(), 4u);
    EXPECT_EQ((*fields)[1], "'it''s'");
    (*fields)[2] = io::Quoted("\u00d8");
    file.SetFields(1, "PRODUCT", *fields);
    file.Remove(3);
    EXPECT_GT(file.Add("NEW(#1)"), 5);
    const auto done = file.Done();
    EXPECT_NE(done.find("#1=PRODUCT('A;#2','it''s','\\X2\\00D8\\X0\\',(#3));"), std::string::npos) << done;
    EXPECT_EQ(done.find("PRODUCT_CONTEXT"), std::string::npos);
    EXPECT_LT(done.find("NEW(#1);"), done.find("ENDSEC"));
    EXPECT_NEAR(io::UnitInMm(file, 5).value_or(0.0), 1.0, 1.0e-12);
}

} // namespace
