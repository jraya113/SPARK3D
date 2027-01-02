// What the rules of CAx-IF for PMI in AP242 ask of our STEP files. NIST's analyzer checks the same.
#include "plate_with_hole.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/step_views.hpp"
#include "step_text.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace {

using namespace spark3d;

class StepRules : public PlateWithHole {
protected:
    /// Makes a hole from above and returns its narrowest wall.
    mbd::Reference Drill(double x, double y, std::map<std::string, double> parameters) {
        document::FeatureNode hole;
        hole.type = document::FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Flat({0.0, 0.0, 1.0}).item;
        hole.origin = {x, y, 12.0};
        hole.parameters = std::move(parameters);
        hole.parameters["offsetU"] = 25.0 - y;
        hole.parameters["offsetV"] = x - 40.0;
        const auto made = session.AddFeature(hole);
        EXPECT_TRUE(made.ok) << made.error;
        const mbd::PartFeatures part(session);
        mbd::Reference out;
        double least = 1.0e9;
        for (const auto& face : part.Faces()) {
            const auto* f = part.Find(face);
            if (f->shape == mbd::Feature::Shape::Cylinder && std::hypot(f->point.x - x, f->point.y - y) < 1.0e-6 && f->radius < least) {
                least = f->radius;
                out = face;
            }
        }
        EXPECT_LT(least, 1.0e9) << "No hole at " << x << ", " << y;
        return out;
    }
    mbd::Annotation& Write(std::vector<mbd::Reference> on, decltype(mbd::Annotation::content) content) {
        const mbd::PartFeatures part(session);
        mbd::Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        mbd::Place(item, part, {}, set.textHeight, mbd::Shown(set, part));
        set.items.push_back(std::move(item));
        return set.items.back();
    }
    mbd::Annotation& WriteCallout(const mbd::Reference& wall) {
        mbd::Size size;
        size.kind = mbd::SizeKind::Diameter;
        size.wholeHole = true;
        return Write({wall}, size);
    }
    io::AssemblyDocument Out() const {
        auto out = Parts();
        mbd::AddToFile(set, mbd::PartFeatures(session), {}, out);
        return out;
    }
    /// The words of each size of the file, apart from its number
    static std::vector<std::string> WordsOnSizes(const io::StepFileText& text) {
        std::vector<std::string> out;
        for (const int id : text.All("SHAPE_DIMENSION_REPRESENTATION")) {
            for (const int item : io::NumbersIn(text.Fields(id, "SHAPE_DIMENSION_REPRESENTATION")->at(1))) {
                if (const auto words = text.Fields(item, "DESCRIPTIVE_REPRESENTATION_ITEM")) {
                    EXPECT_EQ(words->front(), "'dimensional note'");
                    out.push_back(io::FromQuoted(words->back()));
                }
            }
        }
        return out;
    }

    mbd::AnnotationSet set;
};

TEST_F(StepRules, SizesSayOnlyWhatTheyMay) {
    mbd::Size exact;
    exact.kind = mbd::SizeKind::Diameter;
    exact.tolerance = mbd::SizeTolerance::Exact;
    exact.prefix = "4X ";
    exact.suffix = " THRU";
    Write({HoleFace()}, exact);
    const auto read = Back(Out());
    const io::StepFileText text(FileText());
    EXPECT_EQ(WordsOnSizes(text), std::vector<std::string>{"theoretical"});

    std::vector<std::string> words; // On the face of the size, where other programs look for them
    for (const int id : text.All("PROPERTY_DEFINITION")) {
        if (const auto fields = text.Fields(id, "PROPERTY_DEFINITION"); fields->front() == "'semantic text'") {
            EXPECT_TRUE(text.Fields(io::NumberIn(fields->back()).value_or(0), "SHAPE_ASPECT") || text.Fields(io::NumberIn(fields->back()).value_or(0), "COMPOSITE_SHAPE_ASPECT"));
            for (const int held : text.All("PROPERTY_DEFINITION_REPRESENTATION")) {
                const auto pair = *text.Fields(held, "PROPERTY_DEFINITION_REPRESENTATION");
                for (const int item : pair.front() == io::Ref(id) ? io::NumbersIn(text.Fields(*io::NumberIn(pair.back()), "REPRESENTATION")->at(1)) : std::vector<int>{}) {
                    words.push_back(io::FromQuoted(text.Fields(item, "DESCRIPTIVE_REPRESENTATION_ITEM")->back()));
                }
            }
        }
    }
    EXPECT_EQ(words, (std::vector<std::string>{"4X", "THRU"}));

    ASSERT_EQ(read.annotations.size(), 1U);
    EXPECT_TRUE(read.annotations[0].size.exact);
    EXPECT_EQ(read.annotations[0].size.notes, (std::vector<std::string>{"4X", "THRU"})) << "They come back to their size";
}

TEST_F(StepRules, PicturesHaveTheNameOfTheirKind) {
    Write({Flat({0.0, 0.0, -1.0})}, drawing::Sign(drawing::Datum{"A"}));
    Write({HoleFace()}, drawing::Sign(drawing::GeometricTolerance{drawing::Characteristic::Position, true, "0.1", {"A"}}));
    mbd::Size size;
    size.kind = mbd::SizeKind::Diameter;
    Write({HoleFace()}, size);
    Write({Flat({0.0, 0.0, 1.0})}, mbd::Note{"DEBURR"});
    Write({Flat({0.0, 0.0, 1.0})}, drawing::Sign(drawing::SurfaceTexture{drawing::SurfaceProcess::Machined, "Ra 1.6"}));
    (void)Back(Out());
    const io::StepFileText text(FileText());
    std::set<std::string> names;
    std::multiset<std::string> kinds;
    const auto pictures = text.All("TESSELLATED_ANNOTATION_OCCURRENCE");
    for (const int id : pictures) {
        const auto fields = *text.Fields(id, "TESSELLATED_ANNOTATION_OCCURRENCE");
        names.insert(io::FromQuoted(fields.front()));
        kinds.insert(io::FromQuoted(text.Fields(*io::NumberIn(fields.back()), "TESSELLATED_GEOMETRIC_SET")->front()));
    }
    EXPECT_EQ(names.size(), pictures.size());
    EXPECT_FALSE(names.contains(""));
    EXPECT_EQ(kinds, (std::multiset<std::string>{"datum", "diameter dimension", "note", "position", "surface roughness"}));
}

TEST_F(StepRules, ViewsHaveTheirPictureAtTheDistanceOfTheVolume) {
    Write({Flat({0.0, 0.0, 1.0})}, mbd::Note{"TOP"});
    (void)Back(Out());
    EXPECT_NE(FileText().find("10303 442 1 1 4"), std::string::npos);
    auto out = Out();
    io::StepView view;
    view.name = "Front";
    view.eye = {40.0, -200.0, 6.0};
    view.target = {40.0, 25.0, 6.0};
    out.views = {view};
    (void)Back(out);
    EXPECT_NE(FileText().find("10303 442 3 1 4"), std::string::npos) << "Views came with the second edition.";
    const io::StepFileText text(FileText());
    ASSERT_EQ(text.All("VIEW_VOLUME").size(), 1U);
    const auto volume = *text.Fields(text.All("VIEW_VOLUME")[0], "VIEW_VOLUME");
    const auto box = *text.Fields(*io::NumberIn(volume.back()), "PLANAR_BOX");
    const auto place = *text.Fields(*io::NumberIn(box.back()), "AXIS2_PLACEMENT_3D");
    const auto corner = io::RealsIn(text.Fields(*io::NumberIn(place[1]), "CARTESIAN_POINT")->back());
    ASSERT_EQ(corner.size(), 3U);
    EXPECT_NEAR(corner[2], 225.0, 1.0e-9);
    EXPECT_NEAR(io::RealsIn(volume[2]).at(0), corner[2], 1.0e-9);
    EXPECT_EQ(text.Fields(text.All("MODEL_GEOMETRIC_VIEW")[0], "MODEL_GEOMETRIC_VIEW")->front(), "'Front'");
}

TEST_F(StepRules, AnglesAreWrittenInDegrees) {
    mbd::Size angle;
    angle.kind = mbd::SizeKind::Angle;
    angle.tolerance = mbd::SizeTolerance::Symmetric;
    angle.upper = 0.5;
    angle.decimals = 1;
    Write({Flat({-1.0, 0.0, 0.0}), Flat({0.0, 0.0, 1.0})}, angle);
    const auto read = Back(Out());
    const auto text = FileText();
    EXPECT_NE(text.find("PLANE_ANGLE_MEASURE(90.)"), std::string::npos);
    EXPECT_NE(text.find("PLANE_ANGLE_MEASURE(0.5)"), std::string::npos);
    EXPECT_NE(text.find("'NR2 2.1'"), std::string::npos) << "As many digits as the number has";
    ASSERT_EQ(read.annotations.size(), 1U);
    EXPECT_NEAR(read.annotations[0].size.value, 90.0, 1.0e-9);
    EXPECT_NEAR(read.annotations[0].size.upper.value_or(0.0), 0.5, 1.0e-9);
    EXPECT_NEAR(read.annotations[0].size.lower.value_or(0.0), -0.5, 1.0e-9);
}

TEST_F(StepRules, EachStepOfAHoleIsASize) {
    constexpr double kBore = static_cast<double>(kernel::HoleType::Counterbore);
    constexpr double kSink = static_cast<double>(kernel::HoleType::Countersink);
    const auto blind = Drill(40, 10, {{"diameter", 5.0}, {"depth", 8.0}, {"pointAngleDeg", 118.0}});
    const auto bore = Drill(40, 35, {{"kind", kBore}, {"diameter", 6.0}, {"throughAll", 1.0}, {"headDiameter", 11.0}, {"headDepth", 3.5}});
    const auto second = Drill(60, 35, {{"kind", kBore}, {"diameter", 6.0}, {"throughAll", 1.0}, {"headDiameter", 11.0}, {"headDepth", 3.5}});
    const auto sink = Drill(65, 12, {{"kind", kSink}, {"diameter", 4.5}, {"throughAll", 1.0}, {"headDiameter", 9.0}, {"headAngleDeg", 90.0}});
    WriteCallout(blind);
    WriteCallout(bore).also = {second};
    WriteCallout(sink);
    const auto out = Out();
    const auto find = [&](const io::AssemblyDocument& in, io::StepSize::Kind kind, double value) {
        return std::find_if(in.annotations.begin(), in.annotations.end(), [&](const auto& one) { return one.size.kind == kind && std::abs(one.size.value - value) < 1.0e-6; });
    };
    const auto read = Back(out);
    using Kind = io::StepSize::Kind;
    for (const auto& [kind, value] : {std::pair{Kind::Distance, 8.0}, std::pair{Kind::Diameter, 11.0}, std::pair{Kind::Distance, 3.5}, std::pair{Kind::Diameter, 9.0}, std::pair{Kind::Angle, 90.0}}) {
        ASSERT_NE(find(out, kind, value), out.annotations.end()) << value;
        ASSERT_NE(find(read, kind, value), read.annotations.end()) << value;
    }
    EXPECT_EQ(out.annotations.size(), 8U) << "Three callouts and these five";
    const auto depth = *find(read, Kind::Distance, 3.5);
    EXPECT_EQ(depth.on.size(), 1U) << "Both holes are in the same face";
    EXPECT_EQ(depth.to.size(), 2U);
    EXPECT_TRUE(WordsOnSizes(io::StepFileText(FileText())).empty());

    document::DocumentSession other;
    document::FeatureNode imported;
    imported.type = document::FeatureType::ImportedBody;
    imported.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(read.roots.at(0).shape).value);
    const auto taken = mbd::ReadFromFile(read, {other.AddFeature(imported).affectedBodyIds.at(0)}, other, {});
    EXPECT_EQ(taken.set.items.size(), 3U) << "The callouts say it all again.";
    EXPECT_EQ(taken.leftOut, 0);
    const auto texts = [](const mbd::AnnotationSet& from, const document::ICommandSession& of) {
        std::multiset<std::string> all;
        for (const auto& item : from.items) {
            all.insert(mbd::Describe(item, mbd::PartFeatures(of)));
        }
        return all;
    };
    EXPECT_EQ(texts(taken.set, other), texts(set, session));
}

} // namespace
