#include "spark3d/package/package.hpp"

#include "packing.hpp"
#include "spark3d/package/manifest.hpp"
#include "spark3d/package/sha256.hpp"
#include "spark3d/package/writer.hpp"
#include "zip_directory.hpp"
#include "zip_numbers.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace spark3d::package {

struct Reader::Archive {
    ZipSource zip;
    std::vector<ZipItem> items;
    std::optional<Manifest> manifest;

    [[nodiscard]] const ZipItem* Find(std::string_view name) const {
        const auto it = std::ranges::find(items, name, &ZipItem::name);
        return it == items.end() ? nullptr : &*it;
    }

    [[nodiscard]] std::optional<std::string> Read(std::string_view name) const {
        const ZipItem* item = Find(name);
        if (!item) {
            return std::nullopt;
        }
        std::string room;
        const auto packed = PackedBytes(zip, *item, room);
        if (!packed) {
            return std::nullopt;
        }
        std::optional<std::string> data;
        if (item->method == kStored && packed->size() == item->size) {
            data = std::string(*packed);
        } else if (item->method == kDeflated && item->size / kBestRatio <= packed->size()) {
            data = Inflate(*packed, static_cast<std::size_t>(item->size));
        }
        if (!data || Crc(*data) != item->crc || (name.ends_with(".json") && IsTooDeep(*data))) {
            return std::nullopt;
        }
        const ManifestItem* listed = manifest ? manifest->Find(name) : nullptr;
        if (listed && (listed->bytes != data->size() || listed->sha256 != Sha256(*data))) {
            return std::nullopt;
        }
        return data;
    }
};

std::optional<std::string> Write(std::span<const Entry> entries) {
    Writer writer;
    for (const auto& entry : entries) {
        const auto packed = Pack(entry);
        if (!packed || !writer.Add(*packed)) {
            return std::nullopt;
        }
    }
    return std::move(writer).Finish();
}

std::optional<PackedEntry> PackListed(const Entry& entry) {
    auto packed = Pack(entry);
    if (packed) {
        packed->sha256 = Sha256(entry.data);
    }
    return packed;
}

std::optional<std::string> WriteContainer(Kind kind, std::span<const PackedEntry> entries,
                                          const std::map<std::string, Kind, std::less<>>& others) {
    Manifest manifest;
    manifest.others = others;
    manifest.kind = kind;
    for (const auto& entry : entries) {
        if (!entry.sha256.empty()) {
            manifest.entries[entry.name] = {entry.sha256, entry.size, entry.schemaVersion};
        }
    }
    const auto list = Pack({std::string(kManifestEntry), ToText(manifest)});
    Writer writer;
    if (!list || !writer.Add(*list) || !std::ranges::all_of(entries, [&](const PackedEntry& entry) { return writer.Add(entry); })) {
        return std::nullopt;
    }
    return std::move(writer).Finish();
}

std::optional<std::string> WriteContainer(Kind kind, std::span<const Entry> entries) {
    std::vector<PackedEntry> packed;
    packed.reserve(entries.size());
    for (const auto& entry : entries) {
        auto one = PackListed(entry);
        if (!one) {
            return std::nullopt;
        }
        packed.push_back(std::move(*one));
    }
    return WriteContainer(kind, packed);
}

bool IsPackage(std::string_view bytes) {
    return bytes.size() >= 4 && Get(bytes, 0, 4) == kLocalHeader;
}

std::optional<Reader> Reader::From(Archive archive, std::string* problem) {
    const auto fail = [problem](const char* why) {
        if (problem) {
            *problem = why;
        }
        return std::nullopt;
    };
    std::string room;
    const auto first = archive.zip.At(0, 4, room);
    auto items = first && IsPackage(*first) ? ReadDirectory(archive.zip) : std::nullopt;
    if (!items) {
        return fail("The file is damaged: its end is missing");
    }
    archive.items = std::move(*items);
    if (const auto list = archive.Read(kManifestEntry)) {
        archive.manifest = ParseManifest(*list);
        if (archive.manifest && archive.manifest->version > kContainerVersion) {
            return fail("This file was saved by a newer version of SPARK3D");
        }
    }
    return Reader(std::make_shared<const Archive>(std::move(archive)));
}

std::optional<Reader> Reader::Open(std::string_view bytes, std::string* problem) {
    auto reader = From(Archive{ZipSource(bytes), {}, {}}, problem);
    std::string room;
    if (reader && !std::ranges::all_of(reader->archive_->items, [&](const ZipItem& item) {
            return PackedBytes(reader->archive_->zip, item, room).has_value();
        })) {
        if (problem) {
            *problem = "The file is damaged: a part of it is missing";
        }
        return std::nullopt;
    }
    return reader;
}

std::optional<Reader> Reader::OpenFile(const std::filesystem::path& file, std::string* problem) {
    return From(Archive{ZipSource(file), {}, {}}, problem);
}

const Manifest* Reader::Listed() const {
    return archive_->manifest ? &*archive_->manifest : nullptr;
}

Reader Reader::In(std::string_view folder) const {
    Reader inside = *this;
    if (!folder.empty()) {
        inside.folder_ += std::string(folder) + "/";
    }
    return inside;
}

std::vector<std::string> Reader::Names() const {
    std::vector<std::string> names;
    for (const auto& item : archive_->items) {
        if (item.name.starts_with(folder_)) {
            names.push_back(item.name.substr(folder_.size()));
        }
    }
    return names;
}

std::uint64_t Reader::UnpackedSize() const {
    double size = 0.0; // Lies can add up to more than 64 bits.
    for (const auto& item : archive_->items) {
        size += static_cast<double>(item.size);
    }
    return size < 1.0e18 ? static_cast<std::uint64_t>(size) : std::numeric_limits<std::uint64_t>::max();
}

bool Reader::Has(std::string_view name) const {
    return archive_->Find(Whole(name)) != nullptr;
}

std::optional<std::string> Reader::Read(std::string_view name) const {
    return archive_->Read(Whole(name));
}

std::optional<PackedEntry> Reader::ReadPacked(std::string_view name) const {
    const ZipItem* item = archive_->Find(Whole(name));
    std::string room;
    const auto packed = item ? PackedBytes(archive_->zip, *item, room) : std::nullopt;
    if (!packed || (item->method != kStored && item->method != kDeflated)) {
        return std::nullopt;
    }
    PackedEntry out{std::string(name), item->method, item->crc, item->size, std::string(*packed), {}, 0};
    if (const ManifestItem* listed = archive_->manifest ? archive_->manifest->Find(item->name) : nullptr) {
        out.sha256 = listed->sha256;
        out.schemaVersion = listed->schemaVersion;
    } else if (const auto data = Read(name)) {
        out.sha256 = Sha256(*data);
    }
    return out;
}

std::string Reader::ContentMark(std::string_view name) const {
    const ZipItem* item = archive_->Find(Whole(name));
    if (!item) {
        return {};
    }
    const ManifestItem* listed = archive_->manifest ? archive_->manifest->Find(item->name) : nullptr;
    return std::to_string(item->size) + " " + std::to_string(item->crc) + " " + (listed ? listed->sha256 : std::string());
}

std::optional<std::string> DocumentText(std::string_view bytes, std::string& error) {
    if (!IsPackage(bytes)) {
        if (IsTooDeep(bytes)) {
            error = "The document is damaged: its content cannot be read";
            return std::nullopt;
        }
        return std::string(bytes);
    }
    const auto reader = Reader::Open(bytes, &error);
    if (!reader) {
        return std::nullopt;
    }
    if (!reader->Has(kDocumentEntry)) {
        error = "This file is not a SPARK3D document";
        return std::nullopt;
    }
    auto text = reader->Read(kDocumentEntry);
    if (!text) {
        error = "The document is damaged: its content cannot be unpacked";
    }
    return text;
}

} // namespace spark3d::package
