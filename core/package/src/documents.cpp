#include "spark3d/package/documents.hpp"

#include "spark3d/package/file_names.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/package/writer.hpp"

#include "packing.hpp"
#include "zip_directory.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <system_error>
#include <utility>

namespace spark3d::package {

namespace {

namespace fs = std::filesystem;

constexpr std::array kFolders{kPartsFolder, kDrawingsFolder, kPresentationsFolder};
constexpr std::array kMainEntries{kDocumentEntry, kDrawingEntry, kPresentationEntry};

std::string TextOf(const fs::path& path) {
    const auto text = path.u8string(); // string() can fail on Windows.
    return {text.begin(), text.end()};
}

fs::path PathOf(std::string_view text) {
    return {std::u8string(text.begin(), text.end())};
}

/// Capital letters of other alphabets stay, which only means that two names can look alike.
std::string Small(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return out;
}

/// The place that an entry of a ZIP file belongs to: "parts/Shaft" for "parts/Shaft/document.json"
std::string_view PlaceOfEntry(std::string_view name) {
    const auto first = name.find('/');
    const auto second = first == std::string_view::npos ? first : name.find('/', first + 1);
    if (second == std::string_view::npos || std::ranges::find(kFolders, name.substr(0, first)) == kFolders.end()) {
        return {};
    }
    return name.substr(0, second);
}

/// By the main entry alone. A part and an assembly have the same one, so then the features decide.
std::optional<Kind> KindIn(const Reader& document) {
    if (document.Has(kDrawingEntry)) {
        return Kind::Drawing;
    }
    if (document.Has(kPresentationEntry)) {
        return Kind::Presentation;
    }
    if (!document.Has(kDocumentEntry)) {
        return std::nullopt;
    }
    using nlohmann::json;
    const json j = json::parse(document.Read(kDocumentEntry).value_or(std::string()), nullptr, false);
    try {
        if (!j.at("properties").value("assembly", std::string()).empty()) {
            return Kind::Assembly;
        }
        for (const json& feature : j.at("features")) {
            if (feature.at("type") == "Component") {
                return Kind::Assembly;
            }
        }
    } catch (const json::exception&) {
        return Kind::Part; // Opening it says what is wrong.
    }
    return Kind::Part;
}

std::string NameInside(const std::string& place) {
    return place.substr(place.find('/') + 1); // All of an empty place
}

std::vector<DocumentInFile> DocumentsOf(const Reader& whole) {
    std::set<std::string> places;
    for (const auto& name : whole.Names()) {
        const auto place = PlaceOfEntry(name);
        const auto rest = place.empty() ? std::string_view(name) : std::string_view(name).substr(place.size() + 1);
        if (std::ranges::find(kMainEntries, rest) != kMainEntries.end()) {
            places.emplace(place);
        }
    }
    std::vector<DocumentInFile> out;
    for (const auto& place : places) { // The empty one of the main document comes first.
        const auto* list = whole.Listed();
        const auto listed = list ? list->KindOf(place) : std::nullopt;
        const auto kind = listed ? listed : KindIn(whole.In(place));
        out.push_back({place, NameInside(place), kind.value_or(Kind::Part)});
    }
    return out;
}

std::uint64_t Mix(std::uint64_t hash, std::string_view text) {
    for (const char c : text) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    }
    return (hash ^ 0xffU) * 0x100000001b3U; // Between two texts
}

/// What is known of a document without opening it
struct Known {
    std::uint64_t stamp = 0;
    std::optional<Kind> kind;
};

/// The documents of a file, until the file changes
struct KnownFile {
    fs::file_time_type changed{};
    std::uintmax_t size = 0;
    std::map<std::string, Known> documents; // By the place in the file
};

std::map<std::string, Known> LookInto(const fs::path& file, const KnownFile& now) {
    std::map<std::string, Known> documents;
    const auto whole = Reader::OpenFile(file);
    if (!whole) { // A file of another kind, or an old document: when it was saved is all there is to know.
        // Android counts file times in 128 bits, which std::to_string does not take.
        const auto changed = static_cast<std::int64_t>(now.changed.time_since_epoch().count());
        documents[""].stamp = Mix(Mix(1, std::to_string(now.size)), std::to_string(changed));
        return documents;
    }
    for (const auto& name : whole->Names()) {
        if (name != kManifestEntry && !name.ends_with(kReleasedEntry)) { // A release does not change the document.
            auto& stamp = documents[std::string(PlaceOfEntry(name))].stamp;
            stamp = Mix(Mix(stamp, name), whole->ContentMark(name));
        }
    }
    for (const auto& document : DocumentsOf(*whole)) {
        documents[document.inside].kind = document.kind;
    }
    return documents;
}

std::optional<Known> KnownOf(const fs::path& address) {
    static std::mutex mutex;
    static std::map<fs::path, KnownFile> files;
    const auto place = PlaceOf(address);
    std::error_code failed;
    KnownFile now;
    now.changed = fs::last_write_time(place.file, failed);
    if (!failed) {
        now.size = fs::file_size(place.file, failed);
    }
    const std::scoped_lock lock(mutex);
    if (failed) {
        files.erase(place.file);
        return std::nullopt;
    }
    auto& entry = files[place.file];
    if (entry.documents.empty() || entry.changed != now.changed || entry.size != now.size) {
        now.documents = LookInto(place.file, now);
        entry = std::move(now);
    }
    const auto found = entry.documents.find(place.inside);
    return found == entry.documents.end() ? std::nullopt : std::optional(found->second);
}

/// Whether a file can be replaced as a whole: there is none, or it is certainly no package. A file that cannot be read
/// now, for example on a network drive, may hold documents.
bool HoldsNoDocuments(const fs::path& file) {
    std::error_code failed;
    if (fs::status(file, failed).type() == fs::file_type::not_found) {
        return true;
    }
    std::array<char, 4> start{};
    std::ifstream in(file, std::ios::binary);
    in.read(start.data(), start.size());
    return in.is_open() && !in.bad() && !IsPackage({start.data(), static_cast<std::size_t>(in.gcount())});
}

} // namespace

std::string_view FolderFor(Kind kind) {
    return kind == Kind::Drawing ? kDrawingsFolder : kind == Kind::Presentation ? kPresentationsFolder : kPartsFolder;
}

Place PlaceOf(const fs::path& address) {
    const fs::path folder = address.parent_path();
    const fs::path file = folder.parent_path();
    const auto kind = TextOf(folder.filename());
    std::error_code ignored;
    if (std::ranges::find(kFolders, kind) == kFolders.end() || OwnFileOf(TextOf(address.filename())) == OwnFile::None ||
        OwnFileOf(TextOf(file.filename())) == OwnFile::None || fs::is_directory(file, ignored)) {
        return {address, {}};
    }
    return {file, kind + "/" + TextOf(address.stem())};
}

fs::path AddressOf(const Place& place) {
    if (place.IsMain()) {
        return place.file;
    }
    return place.file / PathOf(place.inside + std::string(kEnding));
}

fs::path FileOf(const fs::path& address) {
    return PlaceOf(address).file;
}

fs::path HomeOf(const fs::path& address) {
    return FileOf(address).parent_path();
}

bool IsThere(const fs::path& address) {
    const auto place = PlaceOf(address);
    std::error_code ignored;
    return place.IsMain() ? fs::exists(place.file, ignored) : StampOf(address).has_value();
}

std::optional<std::uint64_t> StampOf(const fs::path& address) {
    const auto known = KnownOf(address);
    return known ? std::optional(known->stamp) : std::nullopt;
}

std::optional<Kind> KindAt(const fs::path& address) {
    const auto known = KnownOf(address);
    return known ? known->kind : std::nullopt;
}

std::optional<Reader> OpenAt(const fs::path& address, std::string* problem) {
    const auto place = PlaceOf(address);
    auto whole = Reader::OpenFile(place.file, problem);
    if (!whole || place.IsMain()) {
        return whole;
    }
    auto document = whole->In(place.inside);
    if (document.Names().empty()) {
        if (problem) {
            *problem = "The file does not hold this document any more";
        }
        return std::nullopt;
    }
    return document;
}

std::vector<DocumentInFile> DocumentsIn(const fs::path& file) {
    const auto whole = Reader::OpenFile(file);
    return whole ? DocumentsIn(*whole) : std::vector<DocumentInFile>();
}

std::vector<DocumentInFile> DocumentsIn(const Reader& whole) { return DocumentsOf(whole); }

std::optional<std::vector<PackedEntry>> EntriesAt(
    const fs::path& address, const std::function<bool(std::string_view name)>& isWanted, std::string& problem) {
    const auto place = PlaceOf(address);
    if (HoldsNoDocuments(place.file)) {
        return std::vector<PackedEntry>();
    }
    const auto whole = Reader::OpenFile(place.file, &problem);
    if (!whole) {
        return std::nullopt;
    }
    const auto reader = whole->In(place.inside);
    auto names = reader.Names();
    std::ranges::sort(names);
    std::vector<PackedEntry> out;
    for (const auto& name : names) {
        // The main document sees the entries of the others as well.
        if (name == kManifestEntry || (place.IsMain() && !PlaceOfEntry(name).empty()) || !isWanted(name)) {
            continue;
        }
        auto entry = reader.ReadPacked(name);
        if (!entry) {
            problem = "The file is damaged: a part of it is missing";
            return std::nullopt;
        }
        out.push_back(std::move(*entry));
    }
    return out;
}

std::string FitName(std::string_view wanted) {
    constexpr std::size_t kLongest = 120;
    std::string name(wanted);
    std::ranges::replace_if(name, [](char c) { return static_cast<unsigned char>(c) < 0x20U || std::string_view("<>:\"/\\|?*#").find(c) != std::string_view::npos; }, '_');
    if (name.size() > kLongest) {
        std::size_t end = kLongest;
        while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0U) == 0x80U) {
            --end; // Not in the middle of a letter
        }
        name.resize(end);
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        name.pop_back();
    }
    name.erase(0, name.find_first_not_of(' '));
    return name.empty() ? "Unnamed" : name;
}

std::optional<Container> Container::Load(const fs::path& file, std::string& problem) {
    const auto whole = Reader::OpenFile(file, &problem);
    if (!whole) {
        return std::nullopt;
    }
    Container out;
    for (const auto& listed : DocumentsOf(*whole)) {
        Document document{listed.inside, listed.kind, {}};
        const auto reader = whole->In(listed.inside);
        for (const auto& name : reader.Names()) {
            // The main document sees the entries of the others as well.
            if (name == kManifestEntry || (listed.inside.empty() && !PlaceOfEntry(name).empty())) {
                continue;
            }
            auto entry = reader.ReadPacked(name);
            if (!entry) {
                problem = "The file is damaged: a part of it is missing";
                return std::nullopt;
            }
            document.entries.push_back(std::move(*entry));
        }
        out.documents_.push_back(std::move(document));
    }
    return out;
}

const Container::Document* Container::Find(std::string_view inside) const {
    const auto it = std::ranges::find(documents_, inside, &Document::inside);
    return it == documents_.end() ? nullptr : &*it;
}

bool Container::Has(std::string_view inside) const {
    return Find(inside) != nullptr;
}

std::vector<DocumentInFile> Container::Documents() const {
    std::vector<DocumentInFile> out;
    for (const auto& document : documents_) {
        out.push_back({document.inside, NameInside(document.inside), document.kind});
    }
    return out;
}

std::string Container::FreePlace(Kind kind, std::string_view wanted) const {
    const std::string start = std::string(FolderFor(kind)) + "/" + FitName(wanted);
    std::string place = start;
    const auto isTaken = [&](const Document& document) { return Small(document.inside) == Small(place); };
    for (int number = 2; std::ranges::any_of(documents_, isTaken); ++number) {
        place = start + " " + std::to_string(number);
    }
    return place;
}

bool Container::Put(const std::string& inside, Kind kind, const std::vector<Entry>& entries, std::vector<PackedEntry> packed) {
    Document document{inside, kind, {}};
    for (const auto& entry : entries) {
        auto listed = PackListed(entry);
        if (!listed) {
            return false;
        }
        document.entries.push_back(std::move(*listed));
    }
    std::ranges::move(packed, std::back_inserter(document.entries));
    Remove(inside);
    documents_.push_back(std::move(document));
    return true;
}

bool Container::Copy(const Container& from, std::string_view theirs, const std::string& inside) {
    const Document* found = from.Find(theirs);
    if (!found) {
        return false;
    }
    Document document = *found;
    document.inside = inside;
    Remove(inside);
    documents_.push_back(std::move(document));
    return true;
}

std::optional<std::string> Container::Read(std::string_view inside, std::string_view entry) const {
    const Document* document = Find(inside);
    if (!document) {
        return std::nullopt;
    }
    const auto found = std::ranges::find(document->entries, entry, &PackedEntry::name);
    if (found == document->entries.end()) {
        return std::nullopt;
    }
    return Unpack(*found);
}

bool Container::SetEntry(std::string_view inside, const Entry& entry) {
    const auto document = std::ranges::find(documents_, inside, &Document::inside);
    auto packed = PackListed(entry);
    if (document == documents_.end() || !packed) {
        return false;
    }
    const auto old = std::ranges::find(document->entries, entry.name, &PackedEntry::name);
    if (old == document->entries.end()) {
        document->entries.push_back(std::move(*packed));
    } else {
        *old = std::move(*packed);
    }
    return true;
}

void Container::Move(std::string_view inside, const std::string& to) {
    if (const auto document = std::ranges::find(documents_, inside, &Document::inside); document != documents_.end()) {
        document->inside = to;
    }
}

void Container::Remove(std::string_view inside) {
    std::erase_if(documents_, [&](const Document& document) { return document.inside == inside; });
}

std::vector<std::string> Container::EntriesOf(std::string_view inside) const {
    std::vector<std::string> out;
    if (const Document* document = Find(inside)) {
        std::ranges::transform(document->entries, std::back_inserter(out), &PackedEntry::name);
    }
    return out;
}

void Container::RemoveEntry(std::string_view inside, std::string_view entry) {
    if (const auto document = std::ranges::find(documents_, inside, &Document::inside); document != documents_.end()) {
        std::erase_if(document->entries, [&](const PackedEntry& each) { return each.name == entry; });
    }
}

std::optional<std::string> Container::Bytes() const {
    // In one order, so that the way to a file does not change its bytes.
    std::vector<const Document*> sorted;
    for (const auto& document : documents_) {
        sorted.push_back(&document);
    }
    std::ranges::sort(sorted, {}, [](const Document* document) { return std::string_view(document->inside); });
    if (sorted.empty() || !sorted.front()->inside.empty()) {
        return std::nullopt;
    }
    std::vector<PackedEntry> entries;
    std::map<std::string, Kind, std::less<>> others;
    for (const Document* document : sorted) {
        if (!document->inside.empty()) {
            others.emplace(document->inside, document->kind);
        }
        for (PackedEntry entry : document->entries) {
            entry.name = document->inside.empty() ? entry.name : document->inside + "/" + entry.name;
            entries.push_back(std::move(entry));
        }
    }
    return WriteContainer(sorted.front()->kind, entries, others);
}

std::string Container::Save(const fs::path& file, Backup backup) const {
    if (!Has({})) {
        return "The file has no main document";
    }
    const auto bytes = Bytes();
    return bytes ? WriteSafely(file, *bytes, backup) : std::string("There is not enough memory to pack the file");
}

std::string SaveAt(const fs::path& address, Kind kind, const std::vector<Entry>& entries, std::vector<PackedEntry> packed) {
    static std::mutex mutex;
    static std::set<fs::path> kept; // The files that have their backup
    const auto place = PlaceOf(address);
    std::string unread;
    auto loaded = Container::Load(place.file, unread);
    if (!loaded && !HoldsNoDocuments(place.file)) {
        return unread + ". The file stays as it was, because its other documents would be lost. Save under another name, or try again.";
    }
    if (!loaded && !place.IsMain()) {
        return unread;
    }
    Container container = loaded ? std::move(*loaded) : Container();
    // Whoever saves a document does not know that it was released.
    const auto released = container.Read(place.inside, kReleasedEntry);
    if (!container.Put(place.inside, kind, entries, std::move(packed)) || (released && !container.SetEntry(place.inside, {std::string(kReleasedEntry), *released, 1})) ||
        !RaiseRevisions(container)) {
        return "There is not enough memory to pack the file";
    }
    const std::scoped_lock lock(mutex);
    const bool isFirst = container.Count() > 1 && !kept.contains(place.file);
    auto problem = container.Save(place.file, isFirst ? Backup::Keep : Backup::None);
    if (isFirst && problem.empty()) {
        kept.insert(place.file);
    }
    return problem;
}

} // namespace spark3d::package
