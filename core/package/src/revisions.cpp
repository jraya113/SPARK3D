#include "spark3d/package/revisions.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/sha256.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

namespace spark3d::package {

namespace {

using nlohmann::json;

// What a document is looked at with, or calculated from it. The rest makes it another part when it changes.
constexpr std::array kViewFields{"format", "version", "nextFeature", "nextBody", "bodyVolumes", "animation"};
constexpr std::array kViewProperties{"view", "render", "simulation", "rocketFlight", "presentationModel", "presentationView"};
constexpr std::array kViewRecords{"browser", "presentation", "clearance", "representations", "lengthUnit"};

constexpr const char* kProject = "project";
constexpr const char* kRevision = "revision";

std::string_view MainEntry(Kind kind) {
    return kind == Kind::Drawing ? kDrawingEntry : kind == Kind::Presentation ? kPresentationEntry : kDocumentEntry;
}

/// The value itself when an older file has it as a text
json Unfolded(const json& value) {
    return value.is_string() ? ValueFor<json>(value.get_ref<const std::string&>()) : value;
}

/// The place that a link names in the same file, or nothing for another file
std::optional<std::string> InsideOf(const json& object, const char* field) {
    const auto link = object.is_object() ? object.find(field) : object.end();
    if (link == object.end() || !link->is_string() || !link->get_ref<const std::string&>().starts_with('#')) {
        return std::nullopt;
    }
    return link->get_ref<const std::string&>().substr(1);
}

/// Without the folder, because moving a file does not change the part
std::string NameIn(const std::string& link) {
    return link.substr(link.find_last_of("/\\") + 1);
}

/// What kReleasedEntry says
struct Released {
    std::string revision;
    std::string content;
    std::vector<std::string> earlier; // Revisions that were released before

    [[nodiscard]] bool WasEarlier(const std::string& other) const { return std::ranges::find(earlier, other) != earlier.end(); }
};

std::optional<Released> ParseReleased(const std::string& text) {
    try {
        const json j = json::parse(text);
        return Released{j.at(kRevision).get<std::string>(), j.at("content").get<std::string>(), j.value("earlier", std::vector<std::string>())};
    } catch (const json::exception&) {
        return std::nullopt; // Then the document counts as never released.
    }
}

Entry EntryOf(const Released& released) {
    json j{{kRevision, released.revision}, {"content", released.content}};
    if (!released.earlier.empty()) {
        j["earlier"] = released.earlier;
    }
    return {std::string(kReleasedEntry), j.dump(1, ' ', false, json::error_handler_t::replace), 1};
}

json ProjectOf(const json& content) {
    const auto records = content.find("records");
    if (records == content.end() || !records->is_object() || !records->contains(kProject)) {
        return json::object();
    }
    json project = Unfolded(records->at(kProject));
    return project.is_object() ? project : json::object();
}

std::string RevisionIn(const json& content) {
    const json project = ProjectOf(content);
    const auto revision = project.find(kRevision);
    return revision != project.end() && revision->is_string() ? revision->get<std::string>() : std::string();
}

/// The documents of one file with what they use of each other
class Items {
public:
    using Read = std::function<std::optional<std::string>(const std::string& inside, std::string_view entry)>;

    Items(const std::vector<DocumentInFile>& documents, const Read& read) {
        for (const auto& document : documents) {
            const auto text = read(document.inside, MainEntry(document.kind)).value_or(std::string());
            json content = IsTooDeep(text) ? json() : json::parse(text, nullptr, false);
            if (!content.is_object() || document.kind == Kind::Presentation) {
                continue; // The oldest documents and damaged ones have no revisions.
            }
            if (document.kind == Kind::Drawing) {
                AddDrawing(document.inside, std::move(content));
                continue;
            }
            auto& item = items_[document.inside];
            item.content = std::move(content);
            if (const auto released = read(document.inside, kReleasedEntry); released && !IsTooDeep(*released)) {
                item.released = ParseReleased(*released);
            }
        }
    }

    /// Of the part that a drawing shows, or of the document itself
    [[nodiscard]] std::optional<std::string> ItemOf(const std::string& inside) const {
        const auto shown = shown_.find(inside);
        const std::string& item = shown == shown_.end() ? inside : shown->second;
        return items_.contains(item) ? std::optional(item) : std::nullopt;
    }

    [[nodiscard]] std::vector<std::string> Places() const {
        std::vector<std::string> out;
        for (const auto& [inside, item] : items_) {
            out.push_back(inside);
        }
        return out;
    }

    [[nodiscard]] const std::map<std::string, std::string>& Drawings() const { return shown_; }

    /// The documents that this one is made of, and itself
    void Collect(const std::string& inside, std::set<std::string>& out) const {
        const auto item = items_.find(inside);
        if (item == items_.end() || !out.insert(inside).second) {
            return;
        }
        for (const json& feature : item->second.content.value("features", json::array())) {
            if (const auto part = InsideOf(feature, "component")) {
                Collect(*part, out);
            }
        }
    }

    /// The checksum of the document with its drawings and everything that it uses in this file
    [[nodiscard]] std::string ContentOf(const std::string& inside) {
        const auto found = items_.find(inside);
        if (found == items_.end()) {
            return "missing";
        }
        auto& item = found->second;
        if (!item.mark.empty()) {
            return item.mark;
        }
        item.mark = "open"; // Ends a circle of documents, which a damaged file can have.
        std::string all = OwnContent(item.content).dump(-1, ' ', false, json::error_handler_t::replace);
        for (const auto& drawing : item.drawings) {
            all += "\n" + drawing;
        }
        item.mark = Sha256(all);
        return item.mark;
    }

    [[nodiscard]] std::string RevisionOf(const std::string& inside) const { return RevisionIn(items_.at(inside).content); }

    [[nodiscard]] const std::optional<Released>& ReleasedOf(const std::string& inside) const { return items_.at(inside).released; }

    /// The text of the document with another revision
    [[nodiscard]] std::string TextWith(const std::string& inside, const std::string& revision) const {
        json content = items_.at(inside).content;
        json project = ProjectOf(content);
        project[kRevision] = revision;
        if (!content.contains("records") || !content["records"].is_object()) {
            content["records"] = json::object();
        }
        content["records"][kProject] = std::move(project);
        return content.dump(1, ' ', false, json::error_handler_t::replace);
    }

    [[nodiscard]] int VersionOf(const std::string& inside) const {
        const json version = items_.at(inside).content.value("version", json(1));
        return version.is_number_integer() ? version.get<int>() : 1;
    }

private:
    struct Item {
        json content;
        std::optional<Released> released;
        std::vector<std::string> drawings; // What stands for each of them
        std::string mark;                  // As ContentOf
    };

    void AddDrawing(const std::string& inside, json content) {
        const json models = content.value("models", json::array());
        const auto shown = models.is_array() && !models.empty() ? InsideOf(models.front(), "file") : std::nullopt;
        if (!shown) {
            return;
        }
        shown_.emplace(inside, *shown);
        content.erase("models"); // Their own changes count already.
        auto& item = items_[*shown];
        item.drawings.push_back(Sha256(OwnContent(content).dump(-1, ' ', false, json::error_handler_t::replace)));
        std::ranges::sort(item.drawings);
    }

    json OwnContent(json content) {
        for (const char* field : kViewFields) {
            content.erase(field);
        }
        const auto clean = [&](const char* list, const auto& leftOut) {
            auto values = content.find(list);
            if (values == content.end() || !values->is_object()) {
                return;
            }
            for (const char* name : leftOut) {
                values->erase(name);
            }
            for (auto& value : *values) {
                value = Unfolded(value);
            }
        };
        clean("properties", kViewProperties);
        clean("records", kViewRecords);
        if (auto records = content.find("records"); records != content.end() && records->is_object()) {
            json project = ProjectOf(content);
            project.erase(kRevision);
            records->erase(kProject);
            if (!project.empty()) {
                (*records)[kProject] = std::move(project);
            }
            if (records->empty()) {
                content.erase("records"); // As before it had a revision
            }
        }
        if (auto features = content.find("features"); features != content.end() && features->is_array()) {
            for (auto& feature : *features) {
                if (!feature.is_object()) {
                    continue;
                }
                feature.erase("error");
                if (const auto part = InsideOf(feature, "component")) {
                    feature["component"] = ContentOf(*part);
                    // "Shaft:1" is the name of the part and a number, and another name for a part is no change.
                    const std::string own = part->substr(part->find('/') + 1) + ":";
                    if (const auto name = feature.find("name"); name != feature.end() && name->is_string() && name->get_ref<const std::string&>().starts_with(own)) {
                        *name = name->get_ref<const std::string&>().substr(own.size() - 1);
                    }
                    feature.erase("componentContent"); // From when it was a file of its own
                } else if (const auto link = feature.find("component"); link != feature.end() && link->is_string()) {
                    *link = NameIn(link->get<std::string>());
                }
            }
        }
        return content;
    }

    std::map<std::string, Item> items_;
    std::map<std::string, std::string> shown_; // What each drawing shows
};

Items ItemsOf(const Container& container) {
    return Items(container.Documents(), [&](const std::string& inside, std::string_view entry) { return container.Read(inside, entry); });
}

Items ItemsOf(const Reader& whole) {
    return Items(DocumentsIn(whole), [&](const std::string& inside, std::string_view entry) { return whole.In(inside).Read(entry); });
}

std::optional<Items> ItemsOf(const std::filesystem::path& file) {
    const auto whole = Reader::OpenFile(file);
    return whole ? std::optional(ItemsOf(*whole)) : std::nullopt;
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsSmall(char c) { return c >= 'a' && c <= 'z'; }
bool IsLetter(char c) { return IsSmall(c) || (c >= 'A' && c <= 'Z'); }
char SameCase(char letter, char as) { return IsSmall(as) ? static_cast<char>(letter - 'A' + 'a') : letter; }

/// The capital letters that follow this one in the alphabet
std::string_view LettersAfter(char c) {
    static constexpr std::string_view kAll = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    return kAll.substr(static_cast<std::size_t>(IsSmall(c) ? c - 'a' : c - 'A') + 1);
}

/// What the document should say, or what it says when somebody chose that
std::string WantedRevision(const Released& released, const std::string& now, bool isChanged) {
    const std::string next = NextRevision(released.revision);
    const std::string wanted = isChanged ? next : released.revision;
    // A window that was open all the time can still have an earlier one.
    return now.empty() || now == released.revision || now == next || released.WasEarlier(now) ? wanted : now;
}

} // namespace

std::string NextRevision(std::string_view revision) {
    static constexpr std::string_view kLetters = "ABCDEFGHJKLMNPRTUVWY";
    if (revision.empty() || revision == "-") {
        return std::string(1, kLetters.front()); // Some companies call the first one "-".
    }
    std::string next(revision);
    for (std::size_t i = next.size(); i-- > 0;) {
        char& c = next[i];
        const bool isDigit = IsDigit(c);
        if (!isDigit && !IsLetter(c)) {
            return next + '1';
        }
        const auto after = isDigit ? std::string_view::npos : kLetters.find_first_of(LettersAfter(c));
        if (isDigit && c != '9') {
            ++c;
            return next;
        }
        if (after != std::string_view::npos) {
            c = SameCase(kLetters[after], c);
            return next;
        }
        c = isDigit ? '0' : SameCase(kLetters.front(), c);
        const bool isFirst = i == 0 || (isDigit ? !IsDigit(next[i - 1]) : !IsLetter(next[i - 1]));
        if (isFirst) {
            return next.insert(i, 1, isDigit ? '1' : c); // 10 after 9, AA after Y, and P10 after P9
        }
    }
    return next;
}

std::map<std::string, Revision> RevisionsIn(const std::filesystem::path& file) {
    std::map<std::string, Revision> out;
    auto items = ItemsOf(FileOf(file));
    if (!items) {
        return out;
    }
    for (const auto& inside : items->Places()) {
        Revision revision{items->RevisionOf(inside), {}, false};
        if (const auto& released = items->ReleasedOf(inside)) {
            revision.released = released->revision;
            revision.isChanged = released->content != items->ContentOf(inside);
        }
        out.emplace(inside, std::move(revision));
    }
    for (const auto& [drawing, shown] : items->Drawings()) {
        if (const auto item = out.find(shown); item != out.end()) {
            out.emplace(drawing, item->second);
        }
    }
    return out;
}

std::string RevisionOfReleased(const std::filesystem::path& address) {
    const auto document = OpenAt(address);
    return document ? RevisionOfReleased(*document) : std::string();
}

std::string RevisionOfReleased(const Reader& document) {
    if (!document.Has(kReleasedEntry)) {
        return {};
    }
    const json content = json::parse(document.Read(kDocumentEntry).value_or(std::string()), nullptr, false);
    return content.is_object() ? RevisionIn(content) : std::string();
}

std::string ContentAt(const std::filesystem::path& address) {
    struct Known {
        std::filesystem::file_time_type changed{};
        std::uintmax_t size = 0;
        std::map<std::string, std::string> contents; // By the place in the file
    };
    static std::mutex mutex;
    static std::map<std::filesystem::path, Known> files; // An assembly asks for the same ones each time it is saved.
    const auto place = PlaceOf(address);
    std::error_code failed;
    const auto changed = std::filesystem::last_write_time(place.file, failed);
    const auto size = failed ? 0 : std::filesystem::file_size(place.file, failed);
    if (failed) {
        return {};
    }
    const std::scoped_lock lock(mutex);
    auto& known = files[place.file];
    if (known.changed != changed || known.size != size) {
        known = {changed, size, {}};
        if (auto items = ItemsOf(place.file)) {
            for (const auto& inside : items->Places()) {
                known.contents.emplace(inside, items->ContentOf(inside));
            }
        }
    }
    const auto found = known.contents.find(place.inside);
    return found == known.contents.end() ? std::string() : found->second;
}

std::string ContentIn(const Reader& whole, std::string_view inside) {
    Items items = ItemsOf(whole);
    const auto places = items.Places();
    const auto place = std::ranges::find(places, inside);
    return place == places.end() ? std::string() : items.ContentOf(*place);
}

bool RaiseRevisions(Container& container) {
    const auto documents = container.Documents();
    if (std::ranges::none_of(documents, [&](const auto& document) { return container.Read(document.inside, kReleasedEntry).has_value(); })) {
        return true;
    }
    Items items = ItemsOf(container);
    for (const auto& inside : items.Places()) {
        const auto& released = items.ReleasedOf(inside);
        if (!released) {
            continue;
        }
        const std::string now = items.RevisionOf(inside);
        const std::string wanted = WantedRevision(*released, now, released->content != items.ContentOf(inside));
        if (wanted != now &&
            !container.SetEntry(inside, {std::string(kDocumentEntry), items.TextWith(inside, wanted), items.VersionOf(inside)})) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> UnchangedIn(const Container& container) {
    std::vector<std::string> out;
    Items items = ItemsOf(container);
    for (const auto& inside : items.Places()) {
        if (const auto& released = items.ReleasedOf(inside); released && released->content == items.ContentOf(inside)) {
            out.push_back(inside);
        }
    }
    return out;
}

bool KeepUnchanged(Container& container, const std::vector<std::string>& documents) {
    Items items = ItemsOf(container);
    return std::ranges::all_of(documents, [&](const std::string& inside) {
        Released released = items.ReleasedOf(inside).value();
        released.content = items.ContentOf(inside);
        return container.SetEntry(inside, EntryOf(released));
    });
}

std::string Release(const std::filesystem::path& address, const std::string& revision) {
    const auto place = PlaceOf(address);
    std::string problem;
    auto container = Container::Load(place.file, problem);
    if (!container) {
        return problem;
    }
    Items items = ItemsOf(*container);
    const auto item = items.ItemOf(place.inside);
    if (!item) {
        return "Only a part or an assembly of this file can be released";
    }
    std::set<std::string> all;
    items.Collect(*item, all);
    for (const auto& inside : all) {
        const std::string now = items.RevisionOf(inside);
        const auto& before = items.ReleasedOf(inside);
        Released released{inside == *item && !revision.empty() ? revision : now.empty() ? "A" : now, items.ContentOf(inside), {}};
        if (before) {
            released.earlier = before->earlier;
            if (before->revision != released.revision && !before->WasEarlier(before->revision)) {
                released.earlier.push_back(before->revision);
            }
            std::erase(released.earlier, released.revision);
        }
        if ((now != released.revision &&
             !container->SetEntry(inside, {std::string(kDocumentEntry), items.TextWith(inside, released.revision), items.VersionOf(inside)})) ||
            !container->SetEntry(inside, EntryOf(released))) {
            return "There is not enough memory to pack the file";
        }
    }
    // The assemblies around them are the same as before, unless their parts changed too.
    if (!RaiseRevisions(*container)) {
        return "There is not enough memory to pack the file";
    }
    return container->Save(place.file, container->Count() > 1 ? Backup::Keep : Backup::None);
}

} // namespace spark3d::package
