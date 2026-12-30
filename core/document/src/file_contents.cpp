#include "spark3d/document/file_contents.hpp"

#include "document_text.hpp"
#include "file_bytes.hpp"
#include "linked_copies.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;
using package::Container;
using package::Kind;

constexpr const char* kContent = "componentContent"; // See FeatureNode::componentContent

Container Load(const std::string& file) {
    std::string problem;
    auto container = Container::Load(ComponentPath(file), problem);
    if (container) {
        return std::move(*container);
    }
    const auto text = ReadText(file);
    Container out;
    if (!text.isAlone || !out.Put({}, text.kind, {EntryOf(text)})) {
        throw std::runtime_error(problem);
    }
    return out;
}

/// Takes out the copies of linked parts that no feature needs any more.
void DropUnusedCopies(Container& container) {
    for (const auto& document : container.Documents()) {
        const auto names = container.EntriesOf(document.inside);
        const std::string start = CopyEntry({}).substr(0, CopyEntry({}).find('/') + 1);
        if (std::none_of(names.begin(), names.end(), [&](const auto& name) { return name.starts_with(start); })) {
            continue;
        }
        const json content = json::parse(container.Read(document.inside, package::kDocumentEntry).value_or(std::string()), nullptr, false);
        if (!content.is_object()) {
            continue; // Nobody knows what a damaged document needs.
        }
        std::set<std::string> used;
        for (const auto& feature : content.value("features", json::array())) {
            const auto mark = feature.is_object() ? feature.find(kContent) : feature.end();
            if (mark != feature.end() && mark->is_string()) {
                used.insert(CopyEntry(mark->get<std::string>()));
            }
        }
        for (const auto& name : names) {
            if (name.starts_with(start) && !used.contains(name)) {
                container.RemoveEntry(document.inside, name);
            }
        }
    }
}

void Save(Container& container, const std::filesystem::path& file, package::Backup backup) {
    DropUnusedCopies(container);
    if (!package::RaiseRevisions(container)) {
        throw std::runtime_error("There is not enough memory to pack the file");
    }
    if (const auto problem = container.Save(file, backup); !problem.empty()) {
        throw std::runtime_error("The file was not saved. " + problem);
    }
}

void NeedMemory(bool enough) {
    if (!enough) {
        throw std::runtime_error("There is not enough memory to pack the file");
    }
}

/// Puts copies of documents into a container, each one after those that it uses, because it has to name them.
class Copier {
public:
    Copier(Container& target, std::filesystem::path file, const TakesAlong& takes)
        : target_(target),
          file_(std::move(file)),
          takes_(takes) {}

    /// The place of the copy. `wanted` is a place for it, or nothing for a free one.
    std::string Put(const std::string& document, const std::optional<std::string>& wanted = {}) {
        if (const auto done = places_.find(document); done != places_.end()) {
            return done->second;
        }
        if (!open_.insert(document).second) {
            throw std::runtime_error(StemOf(document) + " uses itself");
        }
        DocumentText text = ReadText(document);
        const auto own = package::FileOf(ComponentPath(document));
        ChangeLinks(text, [&](const std::string& name) {
            const auto link = LinkedFile(ComponentPath(document), name);
            return NewLink(link, own).value_or(NameFrom(file_, link));
        });
        ChangePointClouds(text, document, file_);
        const auto entry = EntryOf(text);
        const std::string inside = wanted ? *wanted : PlaceFor(document, text.kind, entry.data);
        if (!isReused_) {
            Store(document, inside, text, entry);
        }
        isReused_ = false;
        open_.erase(document);
        places_.emplace(document, inside);
        return inside;
    }

    /// How a copy of the linked document is named, or nothing when the link stays. `own` is the file of the document with
    /// the link, whose documents are always taken.
    std::optional<std::string> NewLink(const std::string& link, const std::filesystem::path& own = {}) {
        const auto linked = package::FileOf(ComponentPath(link));
        if (linked == file_ || (linked != own && !(takes_ && takes_(link)))) {
            return std::nullopt;
        }
        if (package::IsThere(ComponentPath(link))) {
            return "#" + Put(link);
        }
        if (std::find(missing_.begin(), missing_.end(), link) == missing_.end()) {
            missing_.push_back(link);
        }
        return std::nullopt;
    }

    [[nodiscard]] CopiedDocuments Result() && {
        CopiedDocuments out;
        for (const auto& [document, inside] : places_) {
            out.places.emplace(document, ComponentFileName(package::AddressOf({file_, inside})));
        }
        out.missing = std::move(missing_);
        return out;
    }

private:
    std::string PlaceFor(const std::string& document, Kind kind, const std::string& data) {
        const std::string name = package::FitName(StemOf(document));
        const std::string plain = std::string(package::FolderFor(kind)) + "/" + name;
        if (const auto there = target_.Read(plain, MainEntry(kind)); there && *there == data) {
            isReused_ = true;
            return plain;
        }
        return target_.FreePlace(kind, name);
    }

    void Store(const std::string& document, const std::string& inside, const DocumentText& text, const package::Entry& entry) {
        if (text.isAlone) {
            NeedMemory(target_.Put(inside, text.kind, {entry}));
            return;
        }
        const auto place = package::PlaceOf(ComponentPath(document));
        auto from = sources_.find(place.file);
        if (from == sources_.end()) {
            from = sources_.emplace(place.file, Load(ComponentFileName(place.file))).first;
        }
        NeedMemory(target_.Copy(from->second, place.inside, inside) && target_.SetEntry(inside, entry));
    }

    Container& target_;
    std::filesystem::path file_;
    const TakesAlong& takes_;
    std::map<std::string, std::string> places_;
    std::map<std::filesystem::path, Container> sources_;
    std::set<std::string> open_; // On the way down from the first one
    std::vector<std::string> missing_;
    bool isReused_ = false;
};

template <class T, class Work>
kernel::Result<T> Try(const Work& work) {
    try {
        return kernel::Result<T>::Success(work());
    } catch (const std::exception& ex) {
        return kernel::Result<T>::Failure(ex.what());
    }
}

/// Changes the names of other files in all documents of the container that `from` had. A file from before there were
/// packages has only the main one.
void ChangeAllLinks(Container& container, const std::string& from, const std::filesystem::path& to,
                    const std::function<std::string(const std::string& document, const std::string& name)>& change) {
    auto documents = package::DocumentsIn(ComponentPath(from));
    if (documents.empty()) {
        documents.emplace_back();
    }
    for (const auto& listed : documents) {
        const auto document = ComponentFileName(package::AddressOf({ComponentPath(from), listed.inside}));
        DocumentText text = ReadText(document);
        const json before = text.content;
        ChangeLinks(text, [&](const std::string& name) { return change(document, name); });
        ChangePointClouds(text, document, to);
        if (text.content != before) {
            NeedMemory(container.SetEntry(listed.inside, EntryOf(text)));
        }
    }
}

/// Placed parts are called after their part, such as "Shaft:1". A name that the user gave stays, as in ReplaceComponents.
void RenamePlaced(Container& container, const std::string& link, const std::string& from, const std::string& to) {
    for (const auto& document : container.Documents()) {
        json content = json::parse(container.Read(document.inside, package::kDocumentEntry).value_or(std::string()), nullptr, false);
        if (!content.is_object() || !content.contains("features") || !content["features"].is_array()) {
            continue;
        }
        bool changed = false;
        for (auto& feature : content["features"]) {
            const auto name = feature.is_object() && feature.value("component", json()) == link ? feature.value("name", json()) : json();
            if (name.is_string() && name.get_ref<const std::string&>().starts_with(from + ":")) {
                feature["name"] = to + name.get<std::string>().substr(from.size());
                changed = true;
            }
        }
        if (changed) {
            NeedMemory(container.SetEntry(document.inside, {std::string(package::kDocumentEntry), content.dump(1), package::WholeNumber(content, "version", 1)}));
        }
    }
}

/// Puts copies of what the documents link beside them, where there are none yet.
void AddCopies(Container& container, const std::filesystem::path& file) {
    for (const auto& document : container.Documents()) {
        json content = json::parse(container.Read(document.inside, package::kDocumentEntry).value_or(std::string()), nullptr, false);
        if (!content.is_object() || !content.contains("features") || !content["features"].is_array()) {
            continue;
        }
        bool changed = false;
        for (auto& feature : content["features"]) {
            const auto name = feature.is_object() ? feature.value("component", json()) : json();
            if (!name.is_string() || name.get_ref<const std::string&>().starts_with('#') || generators::IsLibraryKey(name.get<std::string>())) {
                continue;
            }
            const auto had = feature.value(kContent, json());
            if (had.is_string() && container.Read(document.inside, CopyEntry(had.get<std::string>()))) {
                continue;
            }
            const auto link = LinkedFile(file, name.get<std::string>());
            const auto mark = package::ContentAt(ComponentPath(link));
            const auto copy = mark.empty() ? kernel::Result<std::string>::Failure({}) : PackAlone(link);
            if (copy && container.SetEntry(document.inside, {CopyEntry(mark), copy.value})) {
                feature[kContent] = mark;
                changed = true;
            }
        }
        if (changed) {
            NeedMemory(container.SetEntry(document.inside, {std::string(package::kDocumentEntry), content.dump(1), package::WholeNumber(content, "version", 1)}));
        }
    }
}

} // namespace

kernel::Result<std::string> PackAlone(const std::string& document) {
    static thread_local std::set<std::string> open; // On the way down, in case files link each other in a circle
    return Try<std::string>([&]() {
        if (!open.insert(document).second) {
            throw std::runtime_error(StemOf(document) + " uses itself");
        }
        const auto close = std::unique_ptr<const std::string, void (*)(const std::string*)>(&document, [](const std::string* done) { open.erase(*done); });
        // As if it were beside its file, so that it names other files in the same way.
        const auto path = package::HomeOf(ComponentPath(document)) / (".copy" + std::string(package::kEnding));
        const TakesAlong none;
        Container container;
        Copier copier(container, path, none);
        static_cast<void>(copier.Put(document, std::string()));
        AddCopies(container, path);
        DropUnusedCopies(container);
        auto bytes = container.Bytes();
        NeedMemory(bytes.has_value());
        return std::move(*bytes);
    });
}

std::string NeedPackage(const std::filesystem::path& file) {
    std::error_code ignored;
    if (!std::filesystem::exists(file, ignored)) {
        return {};
    }
    const auto done = Try<bool>([&]() {
        const auto name = ComponentFileName(file);
        if (package::DocumentsIn(file).empty()) {
            auto container = Load(name);
            Save(container, file, package::Backup::Keep);
        }
        return true;
    });
    return done.error;
}

kernel::Result<std::vector<ContainedDocument>> ListContents(const std::string& file) {
    return Try<std::vector<ContainedDocument>>([&]() {
        const auto path = package::FileOf(ComponentPath(file));
        auto documents = package::DocumentsIn(path);
        if (documents.empty()) {
            documents.push_back({{}, {}, ReadText(ComponentFileName(path)).kind});
        }
        std::vector<ContainedDocument> out;
        std::map<std::string, std::vector<std::string>> usedBy;
        for (const auto& [inside, name, kind] : documents) {
            ContainedDocument document{ComponentFileName(package::AddressOf({path, inside})), inside, name, kind, {}, {}, {}};
            document.name = inside.empty() ? StemOf(document.file) : name;
            const auto text = ReadText(document.file);
            document.copied = CopiedLinksOf(text, document.file);
            for (const auto& link : LinksOf(text, document.file)) {
                if (package::FileOf(ComponentPath(link)) == ComponentPath(ComponentFileName(path))) {
                    usedBy[link].push_back(document.file);
                } else {
                    document.links.push_back(link);
                }
            }
            out.push_back(std::move(document));
        }
        for (auto& document : out) {
            document.usedBy = std::move(usedBy[document.file]);
        }
        return out;
    });
}

kernel::Result<CopiedDocuments> CopyInto(const std::string& file, const std::vector<std::string>& documents, const TakesAlong& takes) {
    return Try<CopiedDocuments>([&]() {
        const auto path = ComponentPath(file);
        auto container = Load(file);
        Copier copier(container, path, takes);
        for (const auto& document : documents) {
            static_cast<void>(copier.Put(document));
        }
        Save(container, path, package::Backup::Keep);
        return std::move(copier).Result();
    });
}

kernel::Result<CopiedDocuments> CopyOut(const std::string& document, const std::string& file, const TakesAlong& takes) {
    return Try<CopiedDocuments>([&]() {
        const auto path = ComponentPath(file);
        if (package::FileOf(ComponentPath(document)) == path) {
            throw std::runtime_error("The document is in this file already. Choose another name");
        }
        Container container;
        Copier copier(container, path, takes);
        static_cast<void>(copier.Put(document, std::string()));
        Save(container, path, package::Backup::None);
        return std::move(copier).Result();
    });
}

kernel::Result<CopiedDocuments> MoveOut(const std::string& document, const std::string& file) {
    const auto place = package::PlaceOf(ComponentPath(document));
    if (place.IsMain()) {
        return kernel::Result<CopiedDocuments>::Failure("The main document stays in its file");
    }
    auto copied = CopyOut(document, file);
    if (!copied) {
        return copied;
    }
    return Try<CopiedDocuments>([&]() {
        const auto own = ComponentFileName(place.file);
        auto container = Load(own);
        ChangeAllLinks(container, own, place.file, [&](const std::string&, const std::string& name) {
            return name == "#" + place.inside ? NameFrom(place.file, ComponentFileName(ComponentPath(file))) : name;
        });
        container.Remove(place.inside);
        Save(container, place.file, package::Backup::Keep);
        return std::move(copied.value);
    });
}

kernel::Result<CopiedDocuments> PackLinks(const std::string& file, const TakesAlong& takes) {
    return Try<CopiedDocuments>([&]() {
        const auto path = package::FileOf(ComponentPath(file));
        const auto own = ComponentFileName(path);
        const TakesAlong all = [](const std::string&) { return true; };
        auto container = Load(own);
        Copier copier(container, path, takes ? takes : all);
        ChangeAllLinks(container, own, path, [&](const std::string& document, const std::string& name) {
            const auto link = LinkedFile(ComponentPath(document), name);
            return name.starts_with('#') ? name : copier.NewLink(link).value_or(name);
        });
        auto done = std::move(copier).Result();
        if (!done.places.empty()) {
            Save(container, path, package::Backup::Keep);
        }
        return done;
    });
}

kernel::Result<bool> CopyFile(const std::string& from, const std::string& to) {
    return Try<bool>([&]() {
        const auto path = ComponentPath(to);
        auto container = Load(from);
        ChangeAllLinks(container, from, path, [&](const std::string& document, const std::string& name) {
            return name.starts_with('#') ? name : NameFrom(path, LinkedFile(ComponentPath(document), name));
        });
        Save(container, path, package::Backup::None);
        return true;
    });
}

kernel::Result<std::string> RenameInFile(const std::string& document, std::string_view name) {
    return Try<std::string>([&]() {
        const auto place = package::PlaceOf(ComponentPath(document));
        const auto file = ComponentFileName(place.file);
        auto container = Load(file);
        const std::string fit = package::FitName(name);
        const std::string wanted = place.inside.substr(0, place.inside.find('/') + 1) + fit;
        if (place.IsMain() || !container.Has(place.inside)) {
            throw std::runtime_error("There is no such document in the file");
        }
        if (wanted == place.inside) {
            return document;
        }
        auto others = container;
        others.Remove(place.inside); // Its own name does not count, as when only the size of letters changes.
        if (others.FreePlace(package::KindAt(ComponentPath(document)).value_or(Kind::Part), fit) != wanted) {
            throw std::runtime_error("The file has something with the name " + fit + " already");
        }
        ChangeAllLinks(container, file, place.file, [&](const std::string&, const std::string& link) { return link == "#" + place.inside ? "#" + wanted : link; });
        RenamePlaced(container, "#" + wanted, StemOf(document), fit);
        container.Move(place.inside, wanted);
        Save(container, place.file, package::Backup::Keep);
        return ComponentFileName(package::AddressOf({place.file, wanted}));
    });
}

kernel::Result<bool> CanRemoveFromFile(const std::string& document) {
    return Try<bool>([&]() {
        const auto place = package::PlaceOf(ComponentPath(document));
        const auto contents = ListContents(document);
        if (!contents) {
            throw std::runtime_error(contents.error);
        }
        const auto found = std::find_if(contents.value.begin(), contents.value.end(), [&](const auto& each) { return each.inside == place.inside; });
        if (place.IsMain() || found == contents.value.end()) {
            throw std::runtime_error("There is no such document in the file");
        }
        if (!found->usedBy.empty()) {
            throw std::runtime_error(found->name + " is used by " + StemOf(found->usedBy.front()) + ", so it stays in the file");
        }
        return true;
    });
}

kernel::Result<bool> RemoveFromFile(const std::string& document) {
    if (auto can = CanRemoveFromFile(document); !can) {
        return can;
    }
    return Try<bool>([&]() {
        const auto place = package::PlaceOf(ComponentPath(document));
        auto container = Load(ComponentFileName(place.file));
        container.Remove(place.inside);
        Save(container, place.file, package::Backup::Keep);
        return true;
    });
}

kernel::Result<bool> KeepOnlyMain(const std::string& file) {
    return Try<bool>([&]() {
        const auto path = ComponentPath(file);
        const auto documents = package::DocumentsIn(path);
        if (documents.size() < 2) {
            return true;
        }
        auto container = Load(file);
        for (const auto& document : documents) {
            if (!document.inside.empty()) {
                container.Remove(document.inside);
            }
        }
        Save(container, path, package::Backup::None);
        return true;
    });
}

} // namespace spark3d::document
