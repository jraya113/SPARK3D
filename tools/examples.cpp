// Makes the example files. Built against SPARK3D's own libraries and the test helpers of tests/.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/documents.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {
using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;
using nlohmann::json;
namespace fs = std::filesystem;

class Examples : public SketchModelTest {
protected:
    fs::path out = std::getenv("EXAMPLES_OUT");
    fs::path media = std::getenv("EXAMPLES_MEDIA");
    ComponentLibrary library;
    std::map<std::string, int> placed_;

    /// Down into the highest flat face, with its axis at this X and Y of the model
    void Hole(const std::string& body, double x, double y, double diameter, double depth = 0.0) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        double top = -1e9;
        double low = 1e9;
        for (const auto& face : session.ListFaces(body)) {
            low = std::min(low, face.info.bounds.min.z);
            if (face.info.normal.z > 0.99 && face.info.centroid.z > top) {
                top = face.info.centroid.z;
                hole.targetFaceId = face.id;
            }
        }
        // offsetU runs along xDir of the face, which is -Y on a face that looks up. offsetV runs along X there.
        const auto plane = session.GetFacePlane(body, hole.targetFaceId).value;
        const kernel::Vec3 way{x - plane.origin.x, y - plane.origin.y, 0.0};
        const kernel::Vec3 u = plane.xDir;
        const kernel::Vec3 v{plane.normal.y * u.z - plane.normal.z * u.y, plane.normal.z * u.x - plane.normal.x * u.z, 0.0};
        hole.parameters = {{param::kDiameter, diameter}, {param::kOffsetU, way.x * u.x + way.y * u.y}, {param::kOffsetV, way.x * v.x + way.y * v.y}};
        hole.parameters[depth > 0.0 ? param::kDepth : param::kThroughAll] = depth > 0.0 ? depth : 1.0;
        const double before = Volume(body);
        Add(hole);
        const double cut = std::numbers::pi * diameter * diameter / 4.0 * (depth > 0.0 ? depth : top - low);
        EXPECT_NEAR(before - Volume(body), cut, 1e-3) << "The hole breaks an edge";
        bool isThere = false;
        for (const auto& face : session.ListFaces(body)) {
            isThere = isThere || (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && std::hypot(face.info.centroid.x - x, face.info.centroid.y - y) < 1e-6);
        }
        EXPECT_TRUE(isThere) << "The hole is elsewhere";
    }
    void SaveNew(const std::string& name) {
        const auto saved = SaveDocument(session.ExportState(), out / (name + ".SPARK"), LinkedCopies::Keep);
        ASSERT_TRUE(saved) << saved.error;
        session.Reset();
    }
    std::string Place(const std::string& file, kernel::Vec3 at, kernel::Vec3 turned = {}) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = file.starts_with("library:") ? file : ComponentFileName(out / (file + ".SPARK"));
        f.component = library.Load(f);
        EXPECT_EQ(f.component->error, "");
        f.plane = PlaceFromAngles(at, turned);
        f.name = (f.component->name.empty() ? file : f.component->name) + " " + std::to_string(++placed_[file]);
        return BodyOf(Add(f));
    }
    void Repeat(FeatureType type, const std::string& body, std::map<std::string, double> parameters) {
        FeatureNode f;
        f.type = type;
        f.targetBodyId = body;
        f.parameters = {parameters.begin(), parameters.end()};
        Add(f);
    }
    /// What a program must show, and how the file says it
    json Expected(const std::string& name) {
        const fs::path file = out / (name + ".SPARK");
        const auto reader = package::OpenAt(file);
        const auto text = reader->Read(package::kShapesEntry);
        const json shapes = text ? json::parse(*text) : json::object();
        json bodies = json::array();
        const auto list = [](const kernel::Vec3& v) {
            const auto round = [](double x) { return std::round(x * 1e4) / 1e4 + 0.0; };
            return json{round(v.x), round(v.y), round(v.z)};
        };
        for (const auto& body : session.ListBodies()) {
            std::string how = "its part, in its place";
            for (const auto& item : shapes.value("bodies", json::array())) {
                if (item.at("id") == body.id) {
                    how = item.contains("copyOf") ? "copyOf " + item.at("copyOf").get<std::string>() : item.at("file").get<std::string>();
                }
            }
            json holes = json::array(); // The axes of all round faces along Z, by X and Y
            for (const auto& face : session.ListFaces(body.id)) {
                const auto& box = face.info.bounds;
                const bool isRound = std::abs((box.min.x + box.max.x) / 2.0 - face.info.centroid.x) < 1e-3 && std::abs((box.min.y + box.max.y) / 2.0 - face.info.centroid.y) < 1e-3;
                if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && isRound) { // Not the bends of a sheet
                    holes.push_back({{"x", std::round(face.info.centroid.x * 1e4) / 1e4}, {"y", std::round(face.info.centroid.y * 1e4) / 1e4},
                                     {"diameter", std::round((face.info.bounds.max.x - face.info.bounds.min.x) * 1e2) / 1e2},
                                     {"zMin", std::round(face.info.bounds.min.z * 1e4) / 1e4}, {"zMax", std::round(face.info.bounds.max.z * 1e4) / 1e4}});
                }
            }
            const auto features = session.ListFeatures();
            const auto placed = ComponentOfBody(features, body.id);
            json item{{"id", body.id}, {"name", body.name}, {"volume", std::round(body.volume * 1e3) / 1e3},
                      {"min", list(body.bounds.min)}, {"max", list(body.bounds.max)}, {"stored", how}};
            if (!holes.empty()) {
                item["roundFaces"] = holes;
            }
            if (placed.component) {
                const auto& from = placed.component->componentFile;
                item["part"] = from.starts_with("library:") ? from : fs::path(from).filename().string();
            }
            bodies.push_back(std::move(item));
        }
        json out_{{"file", name + ".SPARK"}, {"bodies", bodies}};
        if (shapes.contains("removed")) {
            out_["removed"] = shapes.at("removed");
        }
        if (shapes.contains("version")) {
            out_["shapesVersion"] = shapes.at("version");
        }
        CheckShown(file, shapes);
        return out_;
    }
    /// Shows the file with nothing but its parts and shapes.json, and compares that with what SPARK3D built.
    void CheckShown(const fs::path& file, const json& shapes) {
        std::map<std::string, kernel::Shape> shown;
        ComponentLibrary fresh;
        const auto state = LoadDocument(file, &fresh);
        ASSERT_TRUE(state) << state.error;
        for (const auto& f : state.value.features) {
            if (f.type == FeatureType::Component) {
                shown[f.outputBodyId] = kernel::PlaceOnFrame(f.component->shape, f.plane).value;
            }
        }
        for (const auto& id : shapes.value("removed", std::vector<std::string>())) {
            EXPECT_EQ(shown.erase(id), 1U);
        }
        const auto reader = package::OpenAt(file);
        const auto vec = [](const json& v) { return kernel::Vec3{v.at(0), v.at(1), v.at(2)}; };
        for (const auto& body : shapes.value("bodies", json::array())) {
            const std::string id = body.at("id");
            if (body.contains("copyOf")) {
                const auto& p = body.at("place");
                shown[id] = kernel::PlaceOnFrame(shown.at(body.at("copyOf")), {vec(p.at("origin")), vec(p.at("normal")), vec(p.at("xDir"))}).value;
            } else {
                shown[id] = kernel::KernelAdapter::DeserializeBrep(reader->Read(body.at("file").get<std::string>()).value()).value;
            }
        }
        ASSERT_EQ(shown.size(), session.ListBodies().size());
        for (const auto& body : session.ListBodies()) {
            EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(shown.at(body.id)).value, body.volume, 1e-6 * body.volume) << body.id;
            const auto box = kernel::KernelAdapter::ComputeBoundingBox(shown.at(body.id)).value;
            EXPECT_NEAR(box.min.x, body.bounds.min.x, 1e-3) << body.id;
            EXPECT_NEAR(box.max.y, body.bounds.max.y, 1e-3) << body.id;
            EXPECT_NEAR(box.max.z, body.bounds.max.z, 1e-3) << body.id;
        }
    }
    void WriteExpected(const std::string& name, const json& j) const { std::ofstream(out / (name + ".expected.json")) << j.dump(1) << "\n"; }
};

TEST_F(Examples, Presentation) {
    const auto plate = [&](const std::string& name, double height, double hole) {
        const auto body = Box(80, 60, height);
        for (const double x : {10.0, 70.0}) {
            for (const double y : {10.0, 50.0}) {
                Hole(body, x, y, hole);
            }
        }
        SaveNew(name);
    };
    plate("housing", 12, 5.0);
    plate("gasket", 1, 6.6);
    plate("cover", 6, 6.6);
    const auto housing = Place("housing", {0, 0, 0});
    const auto gasket = Place("gasket", {0, 0, 12});
    const auto cover = Place("cover", {0, 0, 13});
    std::vector<std::string> screws;
    for (const auto& [x, y] : {std::pair{10.0, 10.0}, {70.0, 10.0}, {70.0, 50.0}, {10.0, 50.0}}) {
        screws.push_back(Place("library:iso-4017?size=M6&length=16", {x, y, 19}));
    }
    ASSERT_TRUE(SaveDocument(session.ExportState(), out / "cover_assembly.SPARK", LinkedCopies::Keep));
    json expected = Expected("cover_assembly");

    PresentationFile show;
    show.model = ComponentFileName(out / "cover_assembly.SPARK");
    PresentationView view;
    view.name = "Mount the cover";
    view.spacing = 100.0;
    PresentationStep a{"Prepare the housing", {housing}};
    a.id = "prepare";
    a.text = "Put the housing on the bench with the threaded holes up.\nClean the sealing face.";
    a.tools = {{"Lint-free cloth", "", 1, "", {}}};
    a.notes = {{"warning", "Wear gloves. The edges are sharp.", {}}, {"check", "The sealing face has no scratches.", {}}};
    a.attachments = {{"drawing", "cover_drawing.pdf", "The housing is on page 2.", 2, {}}};
    PresentationStep b{"Place gasket and cover", {gasket, cover}};
    b.id = "cover";
    b.text = "Lay the gasket on the housing and the cover on top.\nAll holes must line up.";
    b.notes = {{"caution", "Do not use a gasket twice.", {}}, {"info", "Both sides of the gasket are the same.", {}}};
    b.attachments = {{"picture", "holes.png", "The holes line up.", 0, {}}, {"video", "lower_cover.mp4", "Lower the cover straight down.", 0, {}}};
    PresentationStep c{"Tighten the screws", screws};
    c.id = "screws";
    c.text = "Put in all screws by hand first. Then tighten them crosswise: 1, 3, 2, 4.";
    c.fasteners = {{"Hex head screw ISO 4017", "M6 x 16", "9 Nm", 4, {}}};
    c.tools = {{"Torque wrench", "9 Nm", 1, "wrench.png", {}}, {"Socket", "10 mm", 1, "", {}}};
    c.notes = {{"check", "Every screw has clicked once.", {}}};
    c.attachments = {{"picture", "order.png", "The order of the screws", 0, {}}, {"audio", "click.wav", "The click of the wrench", 0, {}},
                     {"drawing", "cover_drawing.pdf", "The whole drawing", 0, {}}};
    c.others = {{"exampleOfAnUnknownValue", R"({"keep":["this",1,true]})"}};
    view.steps = {a, b, c};
    show.shown = show.views.Add(view);

    // The media come from a first file, as they would from Instructor.
    std::vector<package::Entry> entries{{std::string(package::kPresentationEntry), R"({"format":"SPARK3D presentation"})", 3}};
    for (const auto& item : fs::directory_iterator(media)) {
        std::ifstream in(item.path(), std::ios::binary);
        entries.push_back({"media/" + item.path().filename().string(), {std::istreambuf_iterator<char>(in), {}}});
    }
    const fs::path source = fs::temp_directory_path() / "examples_media.SPARK";
    fs::remove(source);
    ASSERT_EQ(package::SaveAt(source, package::Kind::Presentation, entries), "");
    show.filesFrom = source;
    const auto file = out / "cover_instructions.SPARK";
    const auto saved = SavePresentation(show, file);
    ASSERT_TRUE(saved) << saved.error;
    fs::remove(source);

    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.views.views.at(0).steps, view.steps);
    const auto reader = package::OpenAt(file);
    json files = json::object();
    for (const auto& name : reader->Names()) {
        if (name.starts_with("media/")) {
            files[name] = reader->Read(name).value().size();
        }
    }
    EXPECT_EQ(files.size(), 6U);
    expected["presentation"] = {{"file", "cover_instructions.SPARK"},
                                {"mediaBytes", files},
                                {"steps", json::parse(reader->Read(package::kPresentationEntry).value()).at("views").at(0).at("steps")}};
    WriteExpected("cover_instructions", expected);
}

TEST_F(Examples, Assembly) {
    Box(200, 150, 10);
    SaveNew("base");
    {
        const auto post = Box(20, 12, 30);
        Hole(post, 15, 8, 4.0); // Beside the middle, so that it looks different from every side
        SaveNew("post");
    }
    const auto bent = [&](bool isFlat) {
        const auto section = Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
        FeatureNode contour = From(FeatureType::SheetMetalContour, section);
        contour.parameters = {{"thickness", 2}, {"width", 40}, {"bendRadius", 3}, {"kFactor", 0.5}};
        const auto body = BodyOf(Add(contour));
        if (isFlat) {
            FeatureNode unfold = From(FeatureType::SheetMetalUnfold, {}, body);
            unfold.targetFaceId = FaceWhere(body, [](const auto& face) { return face.normal.y > 0.99 && face.centroid.y < 10.0; });
            Add(unfold);
        }
    };
    bent(false);
    SaveNew("bracket_folded");
    bent(true);
    ASSERT_TRUE(SaveDocument(session.ExportState(), out / "bracket_unfolded.SPARK", LinkedCopies::Keep));
    json all = json::array({Expected("bracket_unfolded")});
    session.Reset();

    const auto base = Place("base", {0, 0, 0});
    Hole(base, 140, 75, 16.0);                                                 // A cut through the base
    Hole(base, 180, 20, 10.0, 4.0);                                           // and a pocket
    Repeat(FeatureType::PatternRectangular, Place("post", {10, 10, 10}), {{param::kCountX, 4}, {param::kCountY, 2}, {param::kSpacingX, 30}, {param::kSpacingY, 25}});
    const auto drilled = Place("post", {10, 100, 10}, {0, 0, 30});
    Hole(drilled, 12, 107, 6.0, 12.0);                                           // A part that only the assembly changes, and copies of it
    Repeat(FeatureType::PatternRectangular, drilled, {{param::kCountX, 3}, {param::kCountY, 1}, {param::kSpacingX, 35}});
    Repeat(FeatureType::Mirror, Place("post", {-40, 60, 0}, {0, 0, 15}), {{param::kPlane, 1}});
    const auto first = Place("post", {150, 100, 10});
    const auto second = Place("post", {160, 105, 20});                         // Joined to the first one, so it is used up
    FeatureNode join;
    join.type = FeatureType::CombineBodies;
    join.targetBodyId = first;
    join.toolBodyIds = {second};
    Add(join);
    Repeat(FeatureType::PatternCircular, Place("library:iso-4017?size=M6&length=16", {30, 0, 60}), {{param::kCount, 6}, {param::kAngleDeg, 360}, {param::kAxis, 2}});
    Place("bracket_folded", {260, 0, 0});
    Place("bracket_unfolded", {260, 100, 0});
    ASSERT_TRUE(SaveDocument(session.ExportState(), out / "assembly_features.SPARK", LinkedCopies::Keep));
    all.push_back(Expected("assembly_features"));
    WriteExpected("assembly_features", all);
}
} // namespace
