#include "spark3d/bim_engines/issue_files.hpp"

#include "sample_house.hpp"
#include "spark3d/bim/part_facts.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <fstream>
#include <iterator>
#include <set>

using namespace spark3d::bim;
using spark3d::bim_engines::OpenIssues;
using spark3d::bim_engines::SaveIssues;

namespace {

BuildingIssue Sample() {
    BuildingIssue issue;
    issue.id = NewIssueId();
    issue.title = "Door <too> narrow & low";
    issue.kind = "Request";
    issue.priority = "High";
    issue.date = "2026-01-31T12:00:00Z";
    issue.author = "architect";
    issue.assignedTo = "builder";
    issue.description = "At least 0.9 m\nin the \"Küche\"";
    issue.parts = {"DOOR_1", "WALL_11"};
    issue.comments = {{NewIssueId(), "2026-02-01T08:00:00Z", "builder", "Done?"}, {NewIssueId(), "2026-02-02T08:00:00Z", "architect", "Yes"}};
    issue.view = IssueView{{1.5, -4.0, 1.7}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, 50.0};
    issue.picture = "\x89PNG picture \xff\x01";
    return issue;
}

void Write(const std::filesystem::path& file, const std::vector<spark3d::package::Entry>& entries) {
    std::ofstream(file, std::ios::binary) << spark3d::package::Write(entries).value_or("");
}

} // namespace

TEST(IssueFiles, ReturnWhatWasSaved) {
    const spark3d::process::TemporaryFolder folder("spark3d_issues_");
    const auto file = folder.Path() / "issues.bcf";
    const auto house = SampleHouse();
    auto flat = Sample();
    flat.view->height = 12.5;
    flat.view->angle = 60.0; // Has no meaning there
    BuildingIssue plain;
    plain.id = NewIssueId();
    plain.title = "Only a title";
    plain.date = "2026-01-31T12:00:00Z";
    plain.author = "architect";
    const std::vector<BuildingIssue> issues{Sample(), flat, plain};
    const auto saved = SaveIssues(issues, file);
    ASSERT_TRUE(saved) << saved.error;
    const auto read = OpenIssues(file, house);
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.size(), 3U);
    for (const auto& issue : issues) {
        const auto found = std::find_if(read.value.begin(), read.value.end(), [&](const auto& each) { return each.id == issue.id; });
        ASSERT_NE(found, read.value.end());
        EXPECT_EQ(*found, issue) << issue.title;
    }
    // The parts have the IDs of the IFC file.
    std::ifstream in(file, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(in), {});
    const auto reader = spark3d::package::Reader::Open(bytes);
    ASSERT_TRUE(reader);
    const auto view = reader->Read(issues[0].id + "/viewpoint.bcfv");
    ASSERT_TRUE(view);
    EXPECT_NE(view->find("IfcGuid=\"" + IfcIdOf("DOOR_1") + "\""), std::string::npos) << *view;
    const auto ifc = house.SerializeIfc4();
    EXPECT_NE(ifc.value.find("IFCDOOR('" + IfcIdOf("DOOR_1") + "'"), std::string::npos);
}

TEST(IssueFiles, ReadTheOtherVersions) {
    const spark3d::process::TemporaryFolder folder("spark3d_issues_");
    const IfcDocument empty;
    const std::string camera = "<PerspectiveCamera><CameraViewPoint><X>1</X><Y>2</Y><Z>3</Z></CameraViewPoint><CameraDirection><X>0</X><Y>1</Y><Z>0</Z>"
                               "</CameraDirection><CameraUpVector><X>0</X><Y>0</Y><Z>1</Z></CameraUpVector><FieldOfView>45</FieldOfView></PerspectiveCamera>";
    Write(folder.Path() / "3.bcf", {{"bcf.version", "<Version VersionId=\"3.0\"/>", 0},
                                    {"a1/markup.bcf", "<Markup><Topic Guid=\"a1\" TopicType=\"Clash\" TopicStatus=\"Closed\"><Title>New</Title><Comments><Comment Guid=\"c1\">"
                                                      "<Date>2026-01-01T00:00:00Z</Date><Author>x</Author><Comment>Hello</Comment></Comment></Comments>"
                                                      "<Viewpoints><ViewPoint Guid=\"v1\"><Viewpoint>v1.bcfv</Viewpoint></ViewPoint></Viewpoints></Topic></Markup>", 0},
                                    {"a1/v1.bcfv", "<VisualizationInfo><Components><Selection><Component IfcGuid=\"2O2Fr$t4X7Zf8NOew3FLOH\"/></Selection><Visibility>"
                                                   "<Exceptions><Component IfcGuid=\"other\"/></Exceptions></Visibility></Components>" + camera + "</VisualizationInfo>", 0}});
    const auto third = OpenIssues(folder.Path() / "3.bcf", empty);
    ASSERT_TRUE(third) << third.error;
    ASSERT_EQ(third.value.size(), 1U);
    EXPECT_TRUE(third.value[0].IsClosed());
    ASSERT_EQ(third.value[0].comments.size(), 1U);
    EXPECT_EQ(third.value[0].comments[0].text, "Hello");
    EXPECT_EQ(third.value[0].parts, std::vector<std::string>{"2O2Fr$t4X7Zf8NOew3FLOH"});
    ASSERT_TRUE(third.value[0].view);
    EXPECT_DOUBLE_EQ(third.value[0].view->eye.z, 3.0);

    Write(folder.Path() / "2.bcfzip", {{"b/markup.bcf", "<Markup><Topic Guid=\"../../b\"><Title>Old</Title></Topic></Markup>", 0},
                                       {"b/viewpoint.bcfv", "<VisualizationInfo><Components><Component IfcGuid=\"p1\" Selected=\"true\"/>"
                                                            "<Component IfcGuid=\"p2\" Selected=\"false\"/></Components></VisualizationInfo>", 0}});
    const auto second = OpenIssues(folder.Path() / "2.bcfzip", empty);
    ASSERT_TRUE(second) << second.error;
    EXPECT_EQ(second.value[0].parts, std::vector<std::string>{"p1"});
    EXPECT_EQ(second.value[0].id.find('/'), std::string::npos);
    EXPECT_FALSE(second.value[0].IsClosed());
}

TEST(IssueFiles, RefuseOtherFiles) {
    const spark3d::process::TemporaryFolder folder("spark3d_issues_");
    std::ofstream(folder.Path() / "a.bcf") << "no zip";
    EXPECT_FALSE(OpenIssues(folder.Path() / "a.bcf", IfcDocument()));
    EXPECT_FALSE(OpenIssues(folder.Path() / "missing.bcf", IfcDocument()));
    Write(folder.Path() / "b.bcf", {{"x/markup.bcf", "<Markup><Topic", 0}});
    EXPECT_FALSE(OpenIssues(folder.Path() / "b.bcf", IfcDocument()));
}

TEST(BuildingIssues, StayInTheDocument) {
    const std::vector<BuildingIssue> issues{Sample(), Sample()};
    EXPECT_NE(issues[0].id, issues[1].id);
    EXPECT_EQ(ReadIssues(WriteIssues(issues)), issues);
    EXPECT_TRUE(WriteIssues({}).empty());
    for (const char* text : {"", "[]", "{", "{\"issues\":3}", "{\"issues\":[1,{\"title\":\"no id\"}]}"}) {
        EXPECT_TRUE(ReadIssues(text).empty()) << text;
    }
    const auto odd = ReadIssues("{\"issues\":[{\"id\":\"a\",\"view\":[1,2],\"parts\":[1,\"p\"],\"comments\":[2],\"picture\":\"****\"}]}");
    ASSERT_EQ(odd.size(), 1U);
    EXPECT_FALSE(odd[0].view);
    EXPECT_EQ(odd[0].parts, std::vector<std::string>{"p"});
}

TEST(BuildingIssues, JoinWithThoseOfAFile) {
    std::vector<BuildingIssue> issues{Sample()};
    auto changed = issues[0];
    changed.status = "Closed";
    changed.picture.clear();
    changed.comments = {{"new", "2026-02-01T10:00:00Z", "builder", "In between"}};
    auto other = Sample();
    EXPECT_EQ(MergeIssues(issues, {changed, other}), 1U);
    ASSERT_EQ(issues.size(), 2U);
    EXPECT_TRUE(issues[0].IsClosed());
    EXPECT_FALSE(issues[0].picture.empty());
    ASSERT_EQ(issues[0].comments.size(), 3U);
    EXPECT_EQ(issues[0].comments[1].text, "In between");
}
