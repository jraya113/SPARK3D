#include "spark3d/document/file_contents.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;
using package::Container;
using package::Kind;

/// The text of a document as JSON. What it says about other files can be read and changed without building anything.
struct Text {
    Kind kind = Kind::Part;
    json content;
    int version = 0;
    bool isAlone = false; // The oldest documents are the text without a package.
};

std::string_view MainEntry(Kind kind) {
    return kind == Kind::Drawing ? package::kDrawingEntry : kind == Kind::Presentation ? package::kPresentationEntry : package::kDocumentEntry;
}

std::string NameOf(const std::filesystem::path& path) {
    const auto name = path.filename().u8string();
    return {name.begin(), name.end()};
}

std::string StemOf(const std::string& file) {
    const auto name = ComponentPath(file).stem().u8string();
    return {name.begin(), name.end()};
}

bool HasParts(const json& content) {
    const auto features = content.find("features");
    return features != content.end() && features->is_array() &&
           std::any_of(features->begin(), features->end(), [](const json& f) { return f.is_object() && f.value("type", json()) == "Component"; });
}

Text ReadText(const std::string& file) {
    const auto path = ComponentPath(file);
    Text out;
    const auto kind = package::KindAt(path);
    out.kind = kind.value_or(Kind::Part);
    auto opened = OpenEntries(path, MainEntry(out.kind), "document");
    if (!opened) {
        throw std::runtime_error(NameOf(path) + ": " + opened.error);
    }
    out.content = json::parse(opened.value.text, nullptr, false);
    if (!out.content.is_object()) {
        throw std::runtime_error(NameOf(path) + " is damaged: its content cannot be read");
    }
    out.version = package::WholeNumber(out.content, "version", 1);
    out.isAlone = !opened.value.entries;
    if (!kind && HasParts(out.content)) {
        out.kind = Kind::Assembly;
    }
    return out;
}

package::Entry EntryOf(const Text& text) {
    return {std::string(MainEntry(text.kind)), text.content.dump(1), text.version};
}

/// Gives `change` every name of another file in the document, and takes the new name from it.
void ChangeLinks(Text& text, const std::function<std::string(const std::string&)>& change) {
    const auto changeIn = [&](json& object, const char* field) {
        const auto name = object.is_object() ? object.find(field) : object.end();
        if (name == object.end() || !name->is_string()) {
            return;
        }
        const auto& old = name->get_ref<const std::string&>();
        if (!old.empty() && !generators::IsLibraryKey(old)) {
            *name = change(old);
        }
    };
    const auto changeInEach = [&](const char* list, const char* field) {
        if (const auto found = text.content.find(list); found != text.content.end() && found->is_array()) {
            for (auto& each : *found) {
                changeIn(each, field);
            }
        }
    };
    if (text.kind == Kind::Presentation) {
        changeIn(text.content, "model");
        return;
    }
    if (text.kind == Kind::Drawing) {
        changeInEach("models", "file");
        return;
    }
    changeInEach("features", "component");
}

/// The links as whole paths. Point clouds are files of other programs, which always stay outside.
std::vector<std::string> LinksOf(Text text, const std::string& file) {
    std::vector<std::string> out;
    ChangeLinks(text, [&](const std::string& name) {
        auto whole = LinkedFile(ComponentPath(file), name);
        if (std::find(out.begin(), out.end(), whole) == out.end()) {
            out.push_back(std::move(whole));
        }
        return name;
    });
    return out;
}

void ChangePointClouds(Text& text, const std::string& from, const std::filesystem::path& to) {
    const auto records = text.content.find("records");
    if (records == text.content.end() || !records->is_object()) {
        return;
    }
    const std::string name(kPointCloudsRecord);
    if (const auto found = records->find(name); found != records->end()) {
        std::map<std::string, std::string> clouds{{name, package::TextFrom(*found)}};
        FindPointClouds(clouds, ComponentPath(from));
        NamePointCloudsFrom(clouds, to);
        if (const auto changed = clouds.find(name); changed != clouds.end()) {
            *found = package::ValueFor<json>(changed->second);
        }
    }
}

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

void Save(const Container& container, const std::filesystem::path& file, package::Backup backup) {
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
        Text text = ReadText(document);
        const auto own = package::FileOf(ComponentPath(document));
        ChangeLinks(text, [&](const std::string& name) {
            const auto link = LinkedFile(ComponentPath(document), name);
            const auto linked = package::FileOf(ComponentPath(link));
            const bool isWanted = linked != file_ && (linked == own || (takes_ && takes_(link)));
            if (isWanted && !package::IsThere(ComponentPath(link))) {
                if (std::find(missing_.begin(), missing_.end(), link) == missing_.end()) {
                    missing_.push_back(link);
                }
            } else if (isWanted) {
                return "#" + Put(link);
            }
            return NameFrom(file_, link);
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

    void Store(const std::string& document, const std::string& inside, const Text& text, const package::Entry& entry) {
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

/// Changes the names of other files in all documents of the container that `from` had.
void ChangeAllLinks(Container& container, const std::string& from, const std::filesystem::path& to,
                    const std::function<std::string(const std::string& document, const std::string& name)>& change) {
    for (const auto& listed : package::DocumentsIn(ComponentPath(from))) {
        const auto document = ComponentFileName(package::AddressOf({ComponentPath(from), listed.inside}));
        Text text = ReadText(document);
        const json before = text.content;
        ChangeLinks(text, [&](const std::string& name) { return change(document, name); });
        ChangePointClouds(text, document, to);
        if (text.content != before) {
            NeedMemory(container.SetEntry(listed.inside, EntryOf(text)));
        }
    }
}

} // namespace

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
            ContainedDocument document{ComponentFileName(package::AddressOf({path, inside})), inside, name, kind, {}, {}};
            document.name = inside.empty() ? StemOf(document.file) : name;
            for (const auto& link : LinksOf(ReadText(document.file), document.file)) {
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
        container.Move(place.inside, wanted);
        Save(container, place.file, package::Backup::Keep);
        return ComponentFileName(package::AddressOf({place.file, wanted}));
    });
}

kernel::Result<bool> RemoveFromFile(const std::string& document) {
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
        auto container = Load(ComponentFileName(place.file));
        container.Remove(place.inside);
        Save(container, place.file, package::Backup::Keep);
        return true;
    });
}

} // namespace spark3d::document
