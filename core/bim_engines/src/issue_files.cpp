#include "spark3d/bim_engines/issue_files.hpp"

#include "spark3d/bim/part_facts.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/package/xml_reader.hpp"
#include "xml_tree.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <map>
#include <sstream>

namespace spark3d::bim_engines {

namespace {

using bim::BuildingIssue;
using bim::IssueView;
using bim::Result;

constexpr std::uint64_t kMostBytes = 1ULL << 30; // Of all entries when unpacked
constexpr std::size_t kLargestPicture = 20'000'000;
constexpr const char* kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";

std::string Number(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(12);
    out << (std::isfinite(value) ? value : 0.0);
    return out.str();
}

std::string Tag(const char* name, const std::string& text) {
    return text.empty() ? std::string() : "<" + std::string(name) + ">" + XmlText(text) + "</" + name + ">";
}

std::string PlaceTag(const char* name, const bim::Vec3& p) {
    return "<" + std::string(name) + "><X>" + Number(p.x) + "</X><Y>" + Number(p.y) + "</Y><Z>" + Number(p.z) + "</Z></" + name + ">";
}

// --- Writing ---

std::string Markup(const BuildingIssue& issue, bool hasView) {
    // BCF wants to know who and when.
    const auto by = [](const std::string& author) { return author.empty() ? std::string("Spark Designer") : author; };
    const auto at = [](const std::string& date) { return date.empty() ? bim::IssueDate() : date; };
    std::string out = kHeader;
    out += "<Markup><Topic Guid=\"" + XmlText(issue.id) + "\"";
    out += issue.kind.empty() ? "" : " TopicType=\"" + XmlText(issue.kind) + "\"";
    out += issue.status.empty() ? "" : " TopicStatus=\"" + XmlText(issue.status) + "\"";
    out += ">" + Tag("Title", issue.title.empty() ? "Issue" : issue.title) + Tag("Priority", issue.priority) + Tag("CreationDate", at(issue.date)) +
           Tag("CreationAuthor", by(issue.author)) + Tag("DueDate", issue.dueDate) + Tag("AssignedTo", issue.assignedTo) +
           Tag("Description", issue.description) + "</Topic>";
    for (const auto& comment : issue.comments) {
        out += "<Comment Guid=\"" + XmlText(comment.id) + "\">" + Tag("Date", at(comment.date)) + Tag("Author", by(comment.author)) +
               "<Comment>" + XmlText(comment.text) + "</Comment></Comment>";
    }
    if (hasView) {
        out += "<Viewpoints Guid=\"" + XmlText(issue.id) + "\"><Viewpoint>viewpoint.bcfv</Viewpoint>";
        out += issue.picture.empty() ? "" : "<Snapshot>snapshot.png</Snapshot>";
        out += "</Viewpoints>";
    }
    return out + "</Markup>\n";
}

std::string ViewText(const BuildingIssue& issue) {
    std::string out = kHeader;
    out += "<VisualizationInfo Guid=\"" + XmlText(issue.id) + "\"><Components>";
    if (!issue.parts.empty()) {
        out += "<Selection>";
        for (const auto& part : issue.parts) {
            out += "<Component IfcGuid=\"" + XmlText(bim::IfcIdOf(part)) + "\"/>";
        }
        out += "</Selection>";
    }
    out += "<Visibility DefaultVisibility=\"true\"/></Components>";
    if (issue.view) {
        const auto& view = *issue.view;
        const char* kind = view.height ? "OrthogonalCamera" : "PerspectiveCamera";
        // Version 2.1 knows only angles from 45 to 60 degrees.
        out += "<" + std::string(kind) + ">" + PlaceTag("CameraViewPoint", view.eye) + PlaceTag("CameraDirection", view.direction) +
               PlaceTag("CameraUpVector", view.up) +
               (view.height ? Tag("ViewToWorldScale", Number(*view.height)) : Tag("FieldOfView", Number(std::clamp(view.angle, 45.0, 60.0)))) +
               "</" + kind + ">";
    }
    return out + "</VisualizationInfo>\n";
}

// --- Reading ---

std::optional<bim::Vec3> PlaceAt(const XmlElement& from, const char* name) {
    const auto* place = from.Child(name);
    if (!place) {
        return std::nullopt;
    }
    const auto x = package::ToNumber(place->TextOf("X"));
    const auto y = package::ToNumber(place->TextOf("Y"));
    const auto z = package::ToNumber(place->TextOf("Z"));
    return x && y && z ? std::optional(bim::Vec3{*x, *y, *z}) : std::nullopt;
}

std::optional<IssueView> ViewFrom(const XmlElement& info) {
    const auto* flat = info.Child("OrthogonalCamera");
    const auto* camera = flat ? flat : info.Child("PerspectiveCamera");
    if (!camera) {
        return std::nullopt;
    }
    const auto eye = PlaceAt(*camera, "CameraViewPoint");
    const auto direction = PlaceAt(*camera, "CameraDirection");
    const auto up = PlaceAt(*camera, "CameraUpVector");
    if (!eye || !direction || !up || std::hypot(direction->x, direction->y, direction->z) < 1e-9) {
        return std::nullopt;
    }
    IssueView view{*eye, *direction, *up};
    view.angle = std::clamp(package::ToNumber(camera->TextOf("FieldOfView")).value_or(60.0), 1.0, 170.0);
    if (flat) {
        view.height = std::max(0.001, package::ToNumber(camera->TextOf("ViewToWorldScale")).value_or(10.0));
    }
    return view;
}

/// The IDs of the selected parts in IFC files
std::vector<std::string> SelectedIn(const XmlElement& info) {
    std::vector<std::string> ids;
    const auto* components = info.Child("Components");
    if (!components) {
        return ids;
    }
    const auto* selection = components->Child("Selection");
    // Version 2.0 has no list of its own for them.
    for (const auto& each : (selection ? selection : components)->children) {
        const auto id = each.Attribute("IfcGuid");
        if (each.name == "Component" && !id.empty() && each.Attribute("Selected") != "false") {
            ids.push_back(id);
        }
    }
    return ids;
}

bool IsPlainId(const std::string& id) {
    const auto isPlain = [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_'; };
    return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), isPlain);
}

void ReadComments(const XmlElement& markup, BuildingIssue& issue) {
    for (const auto* each : markup.Every("Comment")) {
        const auto* text = each->Child("Comment");
        if (text && !text->text.empty()) {
            const auto id = each->Attribute("Guid");
            issue.comments.push_back({IsPlainId(id) ? id : bim::NewIssueId(), each->TextOf("Date"), each->TextOf("Author"), text->text});
        }
    }
}

/// Fills in what was seen. `folder` holds the files of the issue.
void ReadView(const package::Reader& folder, const XmlElement& markup, BuildingIssue& issue) {
    auto views = markup.Every("ViewPoint"); // Version 3.0
    if (views.empty()) {
        views = markup.Every("Viewpoints");
    }
    std::string file = "viewpoint.bcfv";
    std::string picture = "snapshot.png";
    if (!views.empty()) {
        file = views.front()->TextOf("Viewpoint").empty() ? file : views.front()->TextOf("Viewpoint");
        picture = views.front()->TextOf("Snapshot").empty() ? picture : views.front()->TextOf("Snapshot");
    }
    if (const auto text = folder.Read(file)) {
        if (const auto info = ParseXml(*text)) {
            issue.view = ViewFrom(*info);
            issue.parts = SelectedIn(*info);
        }
    }
    if (auto image = folder.Read(picture); image && image->size() <= kLargestPicture && image->starts_with("\x89PNG")) {
        issue.picture = std::move(*image);
    }
}

std::optional<BuildingIssue> ReadIssue(const package::Reader& folder) {
    const auto text = folder.Read("markup.bcf");
    const auto markup = text ? ParseXml(*text) : std::nullopt;
    const auto* topic = markup ? markup->Child("Topic") : nullptr;
    if (!topic) {
        return std::nullopt;
    }
    BuildingIssue issue;
    issue.id = topic->Attribute("Guid");
    issue.id = IsPlainId(issue.id) ? issue.id : bim::NewIssueId();
    issue.title = topic->TextOf("Title");
    issue.kind = topic->Attribute("TopicType");
    issue.status = topic->Attribute("TopicStatus").empty() ? "Open" : topic->Attribute("TopicStatus");
    issue.priority = topic->TextOf("Priority");
    issue.assignedTo = topic->TextOf("AssignedTo");
    issue.date = topic->TextOf("CreationDate");
    issue.author = topic->TextOf("CreationAuthor");
    issue.dueDate = topic->TextOf("DueDate");
    issue.description = topic->TextOf("Description");
    ReadComments(*markup, issue);
    ReadView(folder, *markup, issue);
    return issue;
}

} // namespace

Result<bool> SaveIssues(const std::vector<BuildingIssue>& issues, const std::filesystem::path& file) {
    std::vector<package::Entry> entries{
        {"bcf.version", std::string(kHeader) + "<Version VersionId=\"2.1\"><DetailedVersion>2.1</DetailedVersion></Version>\n", 0}};
    for (const auto& issue : issues) {
        const bool hasView = issue.view || !issue.parts.empty() || !issue.picture.empty();
        entries.push_back({issue.id + "/markup.bcf", Markup(issue, hasView), 0});
        if (hasView) {
            entries.push_back({issue.id + "/viewpoint.bcfv", ViewText(issue), 0});
        }
        if (!issue.picture.empty()) {
            entries.push_back({issue.id + "/snapshot.png", issue.picture, 0});
        }
    }
    const auto bytes = package::Write(entries);
    if (!bytes) {
        return Result<bool>::Failure("There is not enough memory for the file.");
    }
    const std::string problem = package::WriteSafely(file, *bytes);
    return problem.empty() ? Result<bool>::Success(true) : Result<bool>::Failure(problem);
}

Result<std::vector<BuildingIssue>> OpenIssues(const std::filesystem::path& file, const bim::IfcDocument& building) {
    using Answer = Result<std::vector<BuildingIssue>>;
    const auto reader = package::Reader::OpenFile(file);
    if (!reader || reader->UnpackedSize() > kMostBytes) {
        return Answer::Failure("This is no BCF file, or it is damaged.");
    }
    std::vector<BuildingIssue> issues;
    constexpr std::string_view kMarkup = "/markup.bcf";
    for (const auto& name : reader->Names()) {
        if (name.ends_with(kMarkup)) {
            if (auto issue = ReadIssue(reader->In(name.substr(0, name.size() - kMarkup.size())))) {
                issues.push_back(std::move(*issue));
            }
        }
    }
    if (issues.empty()) {
        return Answer::Failure("The file has no issues that Spark Designer can read.");
    }
    std::map<std::string, std::string> parts; // By their IDs in IFC
    for (const auto& part : building.Elements()) {
        parts.emplace(bim::IfcIdOf(part.globalId), part.globalId);
    }
    for (auto& issue : issues) {
        for (auto& id : issue.parts) {
            const auto known = parts.find(id);
            id = known == parts.end() ? id : known->second;
        }
    }
    return Answer::Success(std::move(issues));
}

} // namespace spark3d::bim_engines
