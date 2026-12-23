#include "spark3d/drawing/drawing_file.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <system_error>
#include <tuple>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// Writes the pairs of group code and value that a DXF file consists of.
class DxfWriter {
public:
    DxfWriter() {
        text_.imbue(std::locale::classic());
        text_ << std::fixed << std::setprecision(6);
    }
    DxfWriter& operator()(int code, const std::string& value) { return Write(code, value); }
    DxfWriter& operator()(int code, const char* value) { return Write(code, value); }
    DxfWriter& operator()(int code, double value) { return Write(code, value); }
    DxfWriter& operator()(int code, int value) { return Write(code, value); }
    /// A point. `first` is 10 for the first one of an entity, 11 for the second one and so on.
    DxfWriter& At(int first, const Vec2& p) { return (*this)(first, p.u)(first + 10, p.v)(first + 20, 0.0); }
    [[nodiscard]] std::string Text() const { return text_.str(); }

private:
    template <typename Value>
    DxfWriter& Write(int code, const Value& value) {
        text_ << code << '\n'
              << value << '\n';
        return *this;
    }
    std::ostringstream text_;
};

/// The code point at `at`, which moves on to the next one. Damaged UTF-8 gives a question mark.
std::uint32_t NextCodePoint(const std::string& text, std::size_t& at) {
    const auto first = static_cast<unsigned char>(text[at++]);
    const int more = first < 0x80 ? 0 : (first & 0xE0U) == 0xC0U ? 1
                                    : (first & 0xF0U) == 0xE0U   ? 2
                                    : (first & 0xF8U) == 0xF0U   ? 3
                                                                 : -1;
    if (more < 0) {
        return '?';
    }
    std::uint32_t code = more == 0 ? first : first & (0x3FU >> more);
    for (int i = 0; i < more; ++i) {
        if (at >= text.size() || (static_cast<unsigned char>(text[at]) & 0xC0U) != 0x80U) {
            return '?';
        }
        code = (code << 6U) | (static_cast<unsigned char>(text[at++]) & 0x3FU);
    }
    return code;
}

/// Text in the ANSI_1252 code page, with the codes that CAD programs read for everything else.
std::string DxfText(const std::string& text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) {
        const std::uint32_t code = NextCodePoint(text, at);
        if (code == 0xD8U) {
            out += "%%c";
        } else if (code == 0xB0U) {
            out += "%%d";
        } else if (code == 0xB1U) {
            out += "%%p";
        } else if (code < 32U) {
            out += ' ';
        } else if (code < 127U || (code >= 0xA0U && code <= 0xFFU)) {
            out += static_cast<char>(static_cast<unsigned char>(code)); // The same in this code page
        } else if (code <= 0xFFFFU) {
            std::ostringstream hex;
            hex << "\\U+" << std::uppercase << std::hex << std::setw(4) << std::setfill('0') << code;
            out += hex.str();
        } else {
            out += '?'; // The format has no code for these.
        }
    }
    return out;
}

/// The number of the usual color of CAD programs that is most like this one. The format knows no others.
int NumberOf(const Color& color) {
    const auto away = [&](double red, double green, double blue) {
        const double r = red - color.red;
        const double g = green - color.green;
        const double b = blue - color.blue;
        return 0.3 * r * r + 0.59 * g * g + 0.11 * b * b;
    };
    int best = 7; // Black on white paper, white on a black screen
    double closest = std::min(away(0.0, 0.0, 0.0), away(255.0, 255.0, 255.0));
    const auto look = [&](int number, double red, double green, double blue) {
        if (const double distance = away(red, green, blue); distance < closest) {
            closest = distance;
            best = number;
        }
    };
    look(8, 128.0, 128.0, 128.0);
    look(9, 192.0, 192.0, 192.0);
    // From 10 on, 24 hues with five degrees of brightness each. The odd numbers are paler.
    constexpr std::array kBright{255.0, 189.0, 129.0, 104.0, 79.0};
    for (int hue = 0; hue < 24; ++hue) {
        const auto part = [hue](double from) {
            const double h = std::fmod(hue / 4.0 + from, 6.0);
            return std::clamp(std::abs(h - 3.0) - 1.0, 0.0, 1.0);
        };
        for (std::size_t i = 0; i < kBright.size(); ++i) {
            const int number = 10 + 10 * hue + 2 * static_cast<int>(i);
            look(number, kBright[i] * part(0.0), kBright[i] * part(4.0), kBright[i] * part(2.0));
        }
    }
    return best;
}

/// The names of the layers, line types and fonts that the file needs.
class Names {
public:
    explicit Names(const SheetGraphics& sheet)
        : styles_(sheet.styles) {
        for (const Pen pen : kPens) {
            taken_.insert(StyleOf(pen).name);
        }
        for (const auto& layer : styles_.layers) { // The format allows only these characters.
            std::string name;
            for (const char c : layer.name) {
                const bool isPlain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
                name += !isPlain ? '_' : c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            }
            name = name.substr(0, 24);
            std::string free = name.empty() ? "LAYER" : name;
            for (int number = 2; !taken_.insert(free).second; ++number) {
                free = name + "_" + std::to_string(number);
            }
            layers_[layer.id] = free;
        }
        for (const auto& stroke : sheet.strokes) {
            static_cast<void>(LineType(stroke.pen, stroke.layer));
        }
        for (const Pen pen : kPens) {
            static_cast<void>(LineType(pen, 0));
        }
        for (const auto& label : sheet.labels) {
            static_cast<void>(Font(label));
        }
    }

    [[nodiscard]] std::string LayerOf(Pen pen, int layer) const {
        const auto it = layers_.find(layer);
        return it == layers_.end() ? StyleOf(pen).name : it->second;
    }
    const std::string& LineType(Pen pen, int layer) {
        const auto pattern = LookOf(styles_, pen, layer).pattern;
        for (const auto& [known, name] : types_) {
            if (known == pattern) {
                return name;
            }
        }
        std::string name = "CONTINUOUS";
        if (!pattern.empty()) {
            const auto usual = std::find_if(kPens.begin(), kPens.end(), [&](Pen each) { return StyleOf(each).pattern == pattern; });
            name = usual == kPens.end() ? "DASHES_" + std::to_string(types_.size()) : StyleOf(*usual).name;
        }
        types_.emplace_back(pattern, name);
        return types_.back().second;
    }
    std::string Font(const Label& label) {
        if (label.font.empty() && !label.bold && !label.italic) {
            return "STANDARD";
        }
        const auto key = std::tuple(label.font, label.bold, label.italic);
        const auto [it, isNew] = fonts_.try_emplace(key, "FONT_" + std::to_string(fonts_.size() + 1));
        return it->second;
    }

    void WriteTables(DxfWriter& write) const {
        write(0, "SECTION")(2, "TABLES");
        write(0, "TABLE")(2, "LTYPE")(70, static_cast<int>(types_.size()) + 1);
        write(0, "LTYPE")(2, "CONTINUOUS")(70, 0)(3, "Solid line")(72, 65)(73, 0)(40, 0.0);
        for (const auto& [pattern, name] : types_) {
            if (pattern.empty()) {
                continue;
            }
            double length = 0.0;
            for (const double part : pattern) {
                length += part;
            }
            write(0, "LTYPE")(2, name)(70, 0)(3, "")(72, 65)(73, static_cast<int>(pattern.size()))(40, length);
            double sign = 1.0; // Gaps are negative.
            for (const double part : pattern) {
                write(49, sign * part);
                sign = -sign;
            }
        }
        write(0, "ENDTAB");
        write(0, "TABLE")(2, "LAYER")(70, static_cast<int>(kPens.size() + layers_.size()));
        const auto typeOf = [&](Pen pen, int layer) {
            const auto pattern = LookOf(styles_, pen, layer).pattern;
            const auto it = std::find_if(types_.begin(), types_.end(), [&](const auto& each) { return each.first == pattern; });
            return it == types_.end() ? std::string("CONTINUOUS") : it->second;
        };
        int color = 7;
        for (const Pen pen : kPens) {
            const auto look = LookOf(styles_, pen, 0);
            write(0, "LAYER")(2, StyleOf(pen).name)(70, 0)(62, look.color ? NumberOf(*look.color) : pen == Pen::Text ? 7 : color)(6, typeOf(pen, 0));
            color = color == 7 ? 1 : color + 1; // Visible lines are black or white, the others colored.
        }
        for (const auto& [id, name] : layers_) {
            const auto look = LookOf(styles_, Pen::Thin, id);
            write(0, "LAYER")(2, name)(70, 0)(62, look.color ? NumberOf(*look.color) : 7)(6, typeOf(Pen::Thin, id));
        }
        write(0, "ENDTAB");
        write(0, "TABLE")(2, "STYLE")(70, static_cast<int>(fonts_.size()) + 1);
        write(0, "STYLE")(2, "STANDARD")(70, 0)(40, 0.0)(41, 1.0)(50, 0.0)(71, 0)(42, kTextHeight)(3, "arial.ttf")(4, "");
        for (const auto& [key, name] : fonts_) {
            const auto& [font, isBold, isItalic] = key;
            const auto known = std::find_if(kFonts.begin(), kFonts.end(), [&wanted = font](const FontName& each) { return wanted == each.name; });
            std::string file = known == kFonts.end() ? "arial.ttf" : known->file;
            if (isBold && file == "arial.ttf") {
                file = isItalic ? "arialbi.ttf" : "arialbd.ttf";
            } // Programs lean the letters of the others by themselves.
            write(0, "STYLE")(2, name)(70, 0)(40, 0.0)(41, 1.0)(50, isItalic && file != "arialbi.ttf" ? 12.0 : 0.0)(71, 0)(42, kTextHeight)(3, file)(4, "");
        }
        write(0, "ENDTAB")(0, "ENDSEC");
    }

private:
    const Styles& styles_;
    std::set<std::string> taken_;
    std::map<int, std::string> layers_;
    std::vector<std::pair<std::vector<double>, std::string>> types_;
    std::map<std::tuple<std::string, bool, bool>, std::string> fonts_;
};

void WriteCurve(DxfWriter& write, Names& names, const Stroke& stroke) {
    const std::string layer = names.LayerOf(stroke.pen, stroke.layer);
    // What is on one of the user's layers keeps its own dashes.
    const auto start = [&](const char* type) -> DxfWriter& {
        write(0, type)(8, layer);
        return stroke.layer == 0 ? write : write(6, names.LineType(stroke.pen, stroke.layer));
    };
    const auto& curve = stroke.curve;
    const auto degrees = [](double radians) {
        const double turn = std::fmod(radians * 180.0 / kPi, 360.0);
        return turn < 0.0 ? turn + 360.0 : turn;
    };
    switch (curve.kind) {
    case Curve::Kind::Line:
        start("LINE").At(10, curve.points.front()).At(11, curve.points.back());
        break;
    case Curve::Kind::Arc:
        if (curve.sweep >= 2.0 * kPi - 1.0e-9) {
            start("CIRCLE").At(10, curve.center)(40, curve.radius);
        } else {
            start("ARC").At(10, curve.center)(40, curve.radius)(50, degrees(curve.start))(51, degrees(curve.start + curve.sweep));
        }
        break;
    case Curve::Kind::Polyline:
        start("POLYLINE")(66, 1).At(10, {})(70, 0);
        for (const auto& p : curve.points) {
            write(0, "VERTEX")(8, layer).At(10, p);
        }
        write(0, "SEQEND")(8, layer);
        break;
    }
}

} // namespace

kernel::Result<bool> ExportDxf(const SheetGraphics& sheet, const std::filesystem::path& path) {
    using Out = kernel::Result<bool>;
    DxfWriter write;
    write(0, "SECTION")(2, "HEADER")(9, "$ACADVER")(1, "AC1009")(9, "$DWGCODEPAGE")(3, "ANSI_1252")(9, "$INSUNITS")(70, 4)(9, "$LTSCALE")(40, 1.0);
    write(9, "$EXTMIN").At(10, {0.0, 0.0})(9, "$EXTMAX").At(10, {sheet.width, sheet.height});
    write(9, "$LIMMIN")(10, 0.0)(20, 0.0)(9, "$LIMMAX")(10, sheet.width)(20, sheet.height)(0, "ENDSEC");
    Names names(sheet);
    names.WriteTables(write);
    write(0, "SECTION")(2, "ENTITIES");
    for (const auto& stroke : sheet.strokes) {
        WriteCurve(write, names, stroke);
    }
    for (const auto& fill : sheet.fills) {
        // A SOLID with the last corner twice is a triangle.
        for (std::size_t i = 1; i + 1 < fill.points.size(); ++i) {
            write(0, "SOLID")(8, names.LayerOf(Pen::Thin, fill.layer)).At(10, fill.points[0]).At(11, fill.points[i]).At(12, fill.points[i + 1]).At(13, fill.points[i + 1]);
        }
    }
    for (const auto& label : sheet.labels) {
        write(0, "TEXT")(8, names.LayerOf(Pen::Text, label.layer)).At(10, label.at)(40, label.height)(1, DxfText(label.text))(50, label.angle * 180.0 / kPi)(7, names.Font(label));
        if (label.align != Align::Left) {
            write(72, label.align == Align::Center ? 1 : 2).At(11, label.at);
        }
    }
    write(0, "ENDSEC")(0, "EOF");

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << write.Text();
    file.close();
    if (!file) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        return Out::Failure("The DXF file could not be written");
    }
    return Out::Success(true);
}

} // namespace spark3d::drawing
