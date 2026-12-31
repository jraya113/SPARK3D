// Writes a DWG file from a DXF file that SPARK3D made: spark3d-dwg <in.dxf> <out.dwg>
// Reads the lines of a DWG file into a DXF file: spark3d-dwg <in.dwg> <out.dxf>, see dwg_reading.cpp
//
// This is a program of its own, so that an error in LibreDWG cannot harm the open document. It reads
// only those DXF files that dxf_export.cpp writes. LibreDWG has its own reader for DXF files, but that one leaves
// everything out of a file in the old version that dxf_export.cpp uses.

#include "dwg_reading.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <locale>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

// After the standard headers, because dwg.h defines the word "restrict", which those of Windows use.
#include <libredwg/dwg.h>
#include <libredwg/dwg_api.h>

namespace {

struct Pair {
    int code;
    std::string value;
};

/// What starts with a pair of code 0
struct Record {
    std::string type;
    std::vector<Pair> pairs;

    [[nodiscard]] std::string Text(int code) const {
        const auto it = std::find_if(pairs.begin(), pairs.end(), [code](const Pair& pair) { return pair.code == code; });
        return it == pairs.end() ? std::string() : it->value;
    }
    [[nodiscard]] double Number(int code) const {
        std::istringstream text(Text(code));
        text.imbue(std::locale::classic());
        double value = 0.0;
        text >> value;
        return value;
    }
    [[nodiscard]] dwg_point_3d Point(int first) const { return {Number(first), Number(first + 10), 0.0}; }
    [[nodiscard]] dwg_point_2d FlatPoint(int first) const { return {Number(first), Number(first + 10)}; }
};

std::vector<Record> Read(std::istream& in) {
    std::vector<Record> records;
    std::string code;
    std::string value;
    while (std::getline(in, code) && std::getline(in, value)) {
        if (value.ends_with('\r')) {
            value.pop_back();
        }
        const int number = std::atoi(code.c_str());
        if (number == 0) {
            records.push_back({value, {}});
        } else if (!records.empty()) {
            records.back().pairs.push_back({number, value});
        }
    }
    return records;
}

/// LibreDWG takes UTF-8. The DXF file has only those letters of its code page beyond ASCII that have
/// the same number in Unicode.
std::string Utf8(const std::string& text) {
    std::string out;
    for (const char letter : text) {
        const auto code = static_cast<unsigned char>(letter);
        if (code < 0x80) {
            out += letter;
        } else {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }
    return out;
}

class Writer {
public:
    Writer() : dwg_(dwg_new_Document(R_2000, 0, 0)) {
        if (!dwg_) {
            return;
        }
        dwg_->header.codepage = 30; // ANSI_1252, as in the DXF file
        dwg_->header_vars.INSUNITS = 4;
        if (const auto* space = dwg_model_space_object(dwg_)) {
            space_ = space->tio.object->tio.BLOCK_HEADER;
        }
    }

    [[nodiscard]] bool IsReady() const { return dwg_ && space_; }
    [[nodiscard]] bool Failed() const { return failed_; }
    /// False when nothing usable was written.
    bool Save(const char* path) { return dwg_write_file(path, dwg_) < DWG_ERR_CRITICAL; }

    void Add(const Record& record) {
        if (record.type == "LTYPE") {
            AddLineType(record);
        } else if (record.type == "LAYER") {
            AddLayer(record);
        } else if (record.type == "STYLE") {
            AddStyle(record);
        } else if (record.type == "LINE") {
            const auto from = record.Point(10);
            const auto to = record.Point(11);
            Place(record, dwg_add_LINE(space_, &from, &to));
        } else if (record.type == "CIRCLE") {
            const auto center = record.Point(10);
            Place(record, dwg_add_CIRCLE(space_, &center, record.Number(40)));
        } else if (record.type == "ARC") {
            const auto center = record.Point(10);
            Place(record, dwg_add_ARC(space_, &center, record.Number(40), Radians(record.Number(50)), Radians(record.Number(51))));
        } else if (record.type == "SOLID") {
            const auto first = record.Point(10);
            const auto second = record.FlatPoint(11);
            const auto third = record.FlatPoint(12);
            const auto fourth = record.FlatPoint(13);
            Place(record, dwg_add_SOLID(space_, &first, &second, &third, &fourth));
        } else if (record.type == "TEXT") {
            AddText(record);
        } else if (record.type == "POLYLINE") {
            polyline_ = record;
            points_.clear();
        } else if (record.type == "VERTEX") {
            points_.push_back(record.FlatPoint(10));
        } else if (record.type == "SEQEND") {
            Place(polyline_, dwg_add_LWPOLYLINE(space_, static_cast<int>(points_.size()), points_.data()));
        }
    }

    void SetExtent(const Record& header) {
        // The sizes of the sheet are the points after $EXTMAX and $LIMMAX.
        double width = 0.0;
        double height = 0.0;
        for (const auto& pair : header.pairs) {
            if (pair.code == 10) {
                width = std::max(width, std::atof(pair.value.c_str()));
            } else if (pair.code == 20) {
                height = std::max(height, std::atof(pair.value.c_str()));
            }
        }
        auto& variables = dwg_->header_vars;
        variables.EXTMIN = {0.0, 0.0, 0.0};
        variables.EXTMAX = {width, height, 0.0};
        variables.LIMMIN = {0.0, 0.0};
        variables.LIMMAX = {width, height};
    }

private:
    static double Radians(double degrees) { return degrees * std::numbers::pi / 180.0; }

    BITCODE_H Refer(void* object) { return dwg_add_handleref(dwg_, 5, dwg_obj_generic_handlevalue(object), nullptr); }

    template <typename Entity>
    void Place(const Record& record, Entity* entity) {
        if (!entity) {
            failed_ = true;
            return;
        }
        if (const auto layer = layers_.find(record.Text(8)); layer != layers_.end()) {
            entity->parent->layer = Refer(layer->second);
        }
    }

    void AddLineType(const Record& record) {
        const auto dashes = std::count_if(record.pairs.begin(), record.pairs.end(), [](const Pair& pair) { return pair.code == 49; });
        if (dashes == 0) {
            return; // The solid line is there already.
        }
        auto* type = dwg_add_LTYPE(dwg_, record.Text(2).c_str());
        if (!type) {
            failed_ = true;
            return;
        }
        type->pattern_len = record.Number(40);
        type->numdashes = static_cast<BITCODE_RC>(dashes);
        type->dashes = static_cast<Dwg_LTYPE_dash*>(std::calloc(static_cast<std::size_t>(dashes), sizeof(Dwg_LTYPE_dash)));
        if (!type->dashes) {
            failed_ = true;
            type->numdashes = 0;
            return;
        }
        auto* dash = type->dashes;
        for (const auto& pair : record.pairs) {
            if (pair.code == 49) {
                dash->parent = type;
                dash->length = std::atof(pair.value.c_str());
                dash->scale = 1.0;
                ++dash;
            }
        }
        types_[record.Text(2)] = type;
    }

    void AddLayer(const Record& record) {
        auto* layer = dwg_add_LAYER(dwg_, record.Text(2).c_str());
        if (!layer) {
            failed_ = true;
            return;
        }
        layer->color.index = static_cast<BITCODE_BSd>(record.Number(62));
        if (const auto type = types_.find(record.Text(6)); type != types_.end()) {
            layer->ltype = Refer(type->second);
        }
        layers_[record.Text(2)] = layer;
    }

    void AddStyle(const Record& record) {
        style_ = dwg_add_STYLE(dwg_, "SHEET"); // The document has a style named Standard already.
        if (!style_) {
            failed_ = true;
            return;
        }
        style_->font_file = dwg_add_u8_input(dwg_, record.Text(3).c_str());
    }

    void AddText(const Record& record) {
        const auto at = record.Point(10);
        auto* text = dwg_add_TEXT(space_, Utf8(record.Text(1)).c_str(), &at, record.Number(40));
        Place(record, text);
        if (!text) {
            return;
        }
        text->rotation = Radians(record.Number(50));
        text->width_factor = 1.0;
        text->horiz_alignment = static_cast<BITCODE_BS>(record.Number(72));
        if (text->horiz_alignment != 0) {
            const auto aligned = record.FlatPoint(11);
            text->alignment_pt.x = aligned.x;
            text->alignment_pt.y = aligned.y;
        }
        if (style_) {
            text->style = Refer(style_);
        }
    }

    Dwg_Data* dwg_; // Freed when the program ends
    Dwg_Object_BLOCK_HEADER* space_ = nullptr;
    std::map<std::string, Dwg_Object_LTYPE*> types_;
    std::map<std::string, Dwg_Object_LAYER*> layers_;
    Dwg_Object_STYLE* style_ = nullptr;
    Record polyline_;
    std::vector<dwg_point_2d> points_;
    bool failed_ = false;
};

} // namespace

int main(int count, char** arguments) {
    if (count != 3) {
        std::cerr << "Usage: spark3d-dwg <in.dxf> <out.dwg>, or spark3d-dwg <in.dwg> <out.dxf>\n";
        return 2;
    }
    if (std::string(arguments[1]).ends_with(".dwg")) {
        const char* problem = WriteDwgAsDxf(arguments[1], arguments[2]);
        std::cerr << (problem ? problem : "") << '\n';
        return problem ? 1 : 0;
    }
    std::ifstream in(arguments[1], std::ios::binary);
    const auto records = Read(in);
    if (records.empty()) {
        std::cerr << "The DXF file could not be read\n";
        return 1;
    }
    Writer writer;
    if (!writer.IsReady()) {
        std::cerr << "LibreDWG could not start a drawing\n";
        return 1;
    }
    for (const auto& record : records) {
        if (record.type == "SECTION" && record.Text(2) == "HEADER") {
            writer.SetExtent(record);
        } else {
            writer.Add(record);
        }
    }
    if (writer.Failed() || !writer.Save(arguments[2])) {
        std::cerr << "LibreDWG could not write the drawing\n";
        return 1;
    }
    return 0;
}
