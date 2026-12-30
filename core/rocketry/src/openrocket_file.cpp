#include "spark3d/rocketry/openrocket_file.hpp"

#include "inflate.hpp"
#include "spark3d/package/xml_reader.hpp"

#include <algorithm>

namespace spark3d::rocketry {

using package::NextTag;
using package::ToNumber;
using package::Unescape;

namespace {

constexpr std::size_t kMostBytes = 256U * 1024U * 1024U; // Designs with many saved flights are large.
constexpr std::size_t kDeepest = 200;

std::size_t Little(std::string_view bytes, std::size_t at, std::size_t count) {
    std::size_t value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        value |= static_cast<std::size_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }
    return value;
}

/// The design inside a zip file, or nothing when it has none.
std::optional<std::string> FromZip(std::string_view zip) {
    constexpr std::size_t kEnd = 22;
    constexpr std::size_t kEntry = 46;
    constexpr std::size_t kLocal = 30;
    const std::size_t end = zip.rfind("PK\x05\x06");
    if (end == std::string_view::npos || zip.size() - end < kEnd) {
        return std::nullopt;
    }
    std::size_t at = Little(zip, end + 16, 4);
    for (std::size_t left = Little(zip, end + 10, 2); left > 0; --left) {
        if (at > zip.size() || zip.size() - at < kEntry || !zip.substr(at).starts_with("PK\x01\x02")) {
            return std::nullopt;
        }
        const std::size_t method = Little(zip, at + 10, 2);
        const std::size_t packed = Little(zip, at + 20, 4);
        const std::size_t nameLength = Little(zip, at + 28, 2);
        const std::size_t local = Little(zip, at + 42, 4);
        const auto name = zip.substr(at + kEntry, nameLength);
        if (name.ends_with(".ork")) {
            if (local > zip.size() || zip.size() - local < kLocal) {
                return std::nullopt;
            }
            const std::size_t data = local + kLocal + Little(zip, local + 26, 2) + Little(zip, local + 28, 2);
            if (data > zip.size() || packed > zip.size() - data) {
                return std::nullopt;
            }
            const auto bytes = zip.substr(data, packed);
            return method == 0   ? std::optional(std::string(bytes))
                   : method == 8 ? Inflate(bytes, kMostBytes)
                                 : std::nullopt;
        }
        at += kEntry + nameLength + Little(zip, at + 30, 2) + Little(zip, at + 32, 2);
    }
    return std::nullopt;
}

std::optional<std::string> FromGzip(std::string_view file) {
    std::size_t at = 10;
    if (file.size() < at) {
        return std::nullopt;
    }
    const std::size_t flags = Little(file, 3, 1);
    if ((flags & 4U) != 0) {
        if (file.size() < at + 2) {
            return std::nullopt;
        }
        at += 2 + Little(file, at, 2);
    }
    for (const std::size_t text : {8U, 16U}) { // The file name and a comment
        if ((flags & text) != 0) {
            at = file.find('\0', at);
            if (at == std::string_view::npos) {
                return std::nullopt;
            }
            ++at;
        }
    }
    at += (flags & 2U) != 0 ? 2 : 0;
    return at < file.size() ? Inflate(file.substr(at), kMostBytes) : std::nullopt;
}

std::string Trimmed(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    const auto from = text.find_first_not_of(kSpace);
    return from == std::string_view::npos ? std::string()
                                          : std::string(text.substr(from, text.find_last_not_of(kSpace) - from + 1));
}

/// Reads the elements, but not the recorded flights, which can be most of the file.
std::string ReadTree(std::string_view text, OpenRocketNode& root) {
    std::vector<OpenRocketNode> open;
    std::size_t at = 0;
    while (true) {
        const std::size_t before = at;
        const auto tag = NextTag(text, at);
        if (!tag) {
            return "The file ends too early or is damaged";
        }
        const bool empty = at >= 2 && text[at - 2] == '/' && !tag->closing;
        if (!tag->closing && !empty) {
            if (tag->name == "databranch") {
                at = text.find("</databranch>", at);
                if (at == std::string_view::npos) {
                    return "The file ends too early or is damaged";
                }
                at += std::string_view("</databranch>").size();
                continue;
            }
            if (open.size() >= kDeepest) {
                return "The file is damaged";
            }
            open.push_back({tag->name, {}, tag->attributes, {}});
            continue;
        }
        OpenRocketNode done;
        if (empty) {
            done = {tag->name, {}, tag->attributes, {}};
        } else {
            if (open.empty() || open.back().name != tag->name) {
                return "The file is damaged";
            }
            done = std::move(open.back());
            open.pop_back();
            if (done.children.empty()) {
                const auto value = text.substr(before, text.find('<', before) - before);
                done.text = Unescape(Trimmed(value));
            }
        }
        if (open.empty()) {
            root = std::move(done);
            return {};
        }
        open.back().children.push_back(std::move(done));
    }
}

} // namespace

const OpenRocketNode* OpenRocketNode::Child(std::string_view childName) const {
    const auto it = std::find_if(children.begin(), children.end(), [&](const auto& c) { return c.name == childName; });
    return it == children.end() ? nullptr : &*it;
}

std::string OpenRocketNode::Text(std::string_view childName) const {
    const auto* child = Child(childName);
    return child ? child->text : std::string();
}

std::optional<double> OpenRocketNode::Number(std::string_view childName) const {
    const std::string value = Text(childName);
    std::string_view number = value;
    if (number.starts_with("auto")) {
        number.remove_prefix(4);
    }
    return ToNumber(number);
}

double OpenRocketNode::Number(std::string_view childName, double fallback) const {
    return Number(childName).value_or(fallback);
}

std::string OpenRocketNode::Attribute(std::string_view key) const {
    const auto it = attributes.find(key);
    return it == attributes.end() ? std::string() : it->second;
}

double OpenRocketNode::AttributeNumber(std::string_view key, double fallback) const {
    return ToNumber(Attribute(key)).value_or(fallback);
}

OpenRocketFile ReadOpenRocketFile(std::string_view bytes) {
    OpenRocketFile file;
    std::optional<std::string> text;
    if (bytes.starts_with("PK\x03\x04")) {
        text = FromZip(bytes);
    } else if (bytes.starts_with("\x1F\x8B")) {
        text = FromGzip(bytes);
    } else {
        text = std::string(bytes);
    }
    if (!text) {
        file.error = "The file could not be unpacked. It may be damaged";
        return file;
    }
    if (text->find("<openrocket") == std::string::npos) {
        file.error = "This is not an OpenRocket design";
        return file;
    }
    file.error = ReadTree(*text, file.root);
    if (file.error.empty() && (file.root.name != "openrocket" || !file.root.Child("rocket"))) {
        file.error = "This is not an OpenRocket design";
    }
    return file;
}

} // namespace spark3d::rocketry
