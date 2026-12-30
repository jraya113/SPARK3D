#include "spark3d/bim/sheet_annotations.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;

std::string EscapeXmlText(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:   out += c; break;
        }
    }
    return out;
}

std::string OffsetKey(const std::string& sheetNo, const std::string& tagId) {
    return sheetNo + "::" + tagId;
}

} // namespace

void SheetAnnotationStore::AddNote(const SheetAnnotationNote& note) {
    const auto it = std::find_if(notes_.begin(), notes_.end(), [&](const SheetAnnotationNote& n) {
        return n.id == note.id;
    });
    if (it != notes_.end()) {
        *it = note;
    } else {
        notes_.push_back(note);
    }
}

bool SheetAnnotationStore::RemoveNote(const std::string& id) {
    const auto it = std::find_if(notes_.begin(), notes_.end(), [&](const SheetAnnotationNote& n) {
        return n.id == id;
    });
    if (it == notes_.end()) return false;
    notes_.erase(it);
    return true;
}

std::vector<SheetAnnotationNote> SheetAnnotationStore::NotesForSheet(const std::string& sheetNo) const {
    std::vector<SheetAnnotationNote> out;
    for (const auto& n : notes_) {
        if (n.sheetNo == sheetNo) {
            out.push_back(n);
        }
    }
    return out;
}

void SheetAnnotationStore::SetTagOffset(
    const std::string& sheetNo,
    const std::string& tagId,
    double offsetX,
    double offsetY) {
    tagOffsets_[OffsetKey(sheetNo, tagId)] = {sheetNo, tagId, offsetX, offsetY};
}

std::optional<TagPositionOverride> SheetAnnotationStore::GetTagOffset(
    const std::string& sheetNo,
    const std::string& tagId) const {
    const auto it = tagOffsets_.find(OffsetKey(sheetNo, tagId));
    if (it == tagOffsets_.end()) return std::nullopt;
    return it->second;
}

std::string SheetAnnotationStore::ApplyToSvg(const std::string& baseSvg, const std::string& sheetNo) const {
    const auto sheetNotes = NotesForSheet(sheetNo);
    if (sheetNotes.empty()) return baseSvg;

    std::ostringstream layer;
    layer << std::fixed << std::setprecision(1);
    layer << "<g id=\"user-annotations\">\n";
    for (const auto& n : sheetNotes) {
        if (n.hasLeader) {
            layer << "<line x1=\"" << n.x << "\" y1=\"" << n.y
                  << "\" x2=\"" << n.leaderToX << "\" y2=\"" << n.leaderToY
                  << "\" stroke=\"" << EscapeXmlText(n.colorHex) << "\" stroke-width=\"1.2\"/>\n";
            layer << "<circle cx=\"" << n.leaderToX << "\" cy=\"" << n.leaderToY
                  << "\" r=\"2.8\" fill=\"" << EscapeXmlText(n.colorHex) << "\"/>\n";
        }
        const double boxW = std::max(44.0, static_cast<double>(n.text.size()) * n.fontSizePx * 0.56 + 14.0);
        const double boxH = n.fontSizePx + 10.0;
        layer << "<rect x=\"" << (n.x - 4.0) << "\" y=\"" << (n.y - n.fontSizePx - 3.0)
              << "\" width=\"" << boxW << "\" height=\"" << boxH
              << "\" rx=\"3\" fill=\"#fffbeb\" fill-opacity=\"0.92\" stroke=\""
              << EscapeXmlText(n.colorHex) << "\" stroke-width=\"0.9\"/>\n";
        layer << "<text x=\"" << (n.x + 2.0) << "\" y=\"" << n.y
              << "\" font-family=\"sans-serif\" font-size=\"" << n.fontSizePx
              << "\" font-weight=\"bold\" fill=\"" << EscapeXmlText(n.colorHex) << "\">"
              << EscapeXmlText(n.text) << "</text>\n";
    }
    layer << "</g>\n";

    const auto pos = baseSvg.rfind("</svg>");
    if (pos == std::string::npos) {
        return baseSvg + "\n" + layer.str();
    }
    std::string result = baseSvg;
    result.insert(pos, layer.str());
    return result;
}

std::string SheetAnnotationStore::ToJson() const {
    json j;
    j["notes"] = json::array();
    for (const auto& n : notes_) {
        j["notes"].push_back({
            {"id", n.id},
            {"sheetNo", n.sheetNo},
            {"x", n.x},
            {"y", n.y},
            {"text", n.text},
            {"colorHex", n.colorHex},
            {"fontSizePx", n.fontSizePx},
            {"hasLeader", n.hasLeader},
            {"leaderToX", n.leaderToX},
            {"leaderToY", n.leaderToY},
        });
    }
    j["tagOffsets"] = json::array();
    for (const auto& [_, o] : tagOffsets_) {
        j["tagOffsets"].push_back({
            {"sheetNo", o.sheetNo},
            {"tagId", o.tagId},
            {"offsetX", o.offsetX},
            {"offsetY", o.offsetY},
        });
    }
    return j.dump(2);
}

Result<SheetAnnotationStore> SheetAnnotationStore::FromJson(const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        SheetAnnotationStore store;
        if (j.contains("notes") && j["notes"].is_array()) {
            for (const auto& item : j["notes"]) {
                SheetAnnotationNote n;
                n.id = item.value("id", "");
                n.sheetNo = item.value("sheetNo", "");
                n.x = item.value("x", 0.0);
                n.y = item.value("y", 0.0);
                n.text = item.value("text", "");
                n.colorHex = item.value("colorHex", "#0f172a");
                n.fontSizePx = item.value("fontSizePx", 12.0);
                n.hasLeader = item.value("hasLeader", false);
                n.leaderToX = item.value("leaderToX", 0.0);
                n.leaderToY = item.value("leaderToY", 0.0);
                if (!n.id.empty()) store.AddNote(n);
            }
        }
        if (j.contains("tagOffsets") && j["tagOffsets"].is_array()) {
            for (const auto& item : j["tagOffsets"]) {
                store.SetTagOffset(
                    item.value("sheetNo", ""),
                    item.value("tagId", ""),
                    item.value("offsetX", 0.0),
                    item.value("offsetY", 0.0));
            }
        }
        return Result<SheetAnnotationStore>::Success(std::move(store));
    } catch (const std::exception& ex) {
        return Result<SheetAnnotationStore>::Failure(std::string("Invalid annotation JSON: ") + ex.what());
    }
}

Result<bool> SheetAnnotationStore::SaveFile(const std::filesystem::path& path) const {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return Result<bool>::Failure("Failed to save annotations: " + PathText(path));
    }
    ofs << ToJson();
    return Result<bool>::Success(true);
}

Result<SheetAnnotationStore> SheetAnnotationStore::LoadFile(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return Result<SheetAnnotationStore>::Failure("Failed to read annotations: " + PathText(path));
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return FromJson(ss.str());
}

} // namespace spark3d::bim
