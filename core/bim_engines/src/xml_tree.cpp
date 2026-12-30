#include "xml_tree.hpp"

#include "spark3d/package/xml_reader.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::bim_engines {

namespace {

constexpr std::size_t kDeepest = 100;

std::string_view Trimmed(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    const auto first = text.find_first_not_of(kSpace);
    return first == std::string_view::npos ? std::string_view() : text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

/// Without comments, and with the texts of CDATA sections written as others are
std::string Plain(std::string_view text) {
    constexpr std::string_view kComment = "<!--";
    constexpr std::string_view kData = "<![CDATA[";
    std::string out;
    while (true) {
        const std::size_t at = std::min(text.find(kComment), text.find(kData));
        out += text.substr(0, at);
        if (at == std::string_view::npos) {
            return out;
        }
        text.remove_prefix(at);
        const bool isData = text.starts_with(kData);
        text.remove_prefix(isData ? kData.size() : kComment.size());
        const std::size_t end = text.find(isData ? "]]>" : "-->");
        if (isData) {
            out += XmlText(text.substr(0, end));
        }
        if (end == std::string_view::npos) {
            return out;
        }
        text.remove_prefix(end + 3);
    }
}

std::string NameOf(const std::string& name) {
    return name.substr(name.find(':') + 1); // From the start without a colon
}

} // namespace

const XmlElement* XmlElement::Child(std::string_view wanted) const {
    const auto found = std::find_if(children.begin(), children.end(), [&](const auto& each) { return each.name == wanted; });
    return found == children.end() ? nullptr : &*found;
}

std::string XmlElement::TextOf(std::string_view wanted) const {
    const auto* child = Child(wanted);
    return child ? child->text : std::string();
}

std::string XmlElement::Attribute(std::string_view wanted) const {
    const auto found = attributes.find(wanted);
    return found == attributes.end() ? std::string() : found->second;
}

std::vector<const XmlElement*> XmlElement::Every(std::string_view wanted) const {
    std::vector<const XmlElement*> out;
    for (const auto& child : children) {
        if (child.name == wanted) {
            out.push_back(&child);
            continue;
        }
        const auto inside = child.Every(wanted);
        out.insert(out.end(), inside.begin(), inside.end());
    }
    return out;
}

std::optional<XmlElement> ParseXml(std::string_view raw) {
    const std::string whole = Plain(raw);
    const std::string_view text = whole;
    std::vector<XmlElement> open;
    std::size_t at = 0;
    while (true) {
        const std::size_t before = at;
        const std::size_t end = std::min(text.find('<', at), text.size());
        auto tag = package::NextTag(text, at);
        if (!tag) {
            return std::nullopt;
        }
        if (!open.empty()) {
            open.back().text += text.substr(before, end - before);
        }
        const bool isWhole = !tag->closing && at >= 2 && text[at - 2] == '/';
        if (!tag->closing) {
            if (open.size() >= kDeepest) {
                return std::nullopt;
            }
            open.push_back({NameOf(tag->name), std::move(tag->attributes), {}, {}});
        } else if (open.empty() || open.back().name != NameOf(tag->name)) {
            return std::nullopt;
        }
        if (tag->closing || isWhole) {
            XmlElement done = std::move(open.back());
            open.pop_back();
            done.text = package::Unescape(Trimmed(done.text));
            if (open.empty()) {
                return done;
            }
            open.back().children.push_back(std::move(done));
        }
    }
}

std::string XmlText(std::string_view text) {
    std::string out;
    for (const char letter : text) {
        switch (letter) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default:
            // XML has no other control characters.
            if (static_cast<unsigned char>(letter) >= 0x20 || letter == '\n' || letter == '\t') {
                out += letter;
            }
        }
    }
    return out;
}

} // namespace spark3d::bim_engines
