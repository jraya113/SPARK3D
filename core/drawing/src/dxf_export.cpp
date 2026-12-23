#include "spark3d/drawing/drawing_file.hpp"

#include "vec.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <system_error>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr std::array kPens{Pen::Outline, Pen::Tangent, Pen::Hidden, Pen::Center, Pen::Thin, Pen::Cut, Pen::Frame, Pen::Phantom};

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

void WriteTables(DxfWriter& write) {
    write(0, "SECTION")(2, "TABLES");
    write(0, "TABLE")(2, "LTYPE")(70, static_cast<int>(kPens.size()) + 1);
    write(0, "LTYPE")(2, "CONTINUOUS")(70, 0)(3, "Solid line")(72, 65)(73, 0)(40, 0.0);
    for (const Pen pen : kPens) {
        const auto& style = StyleOf(pen);
        if (style.pattern.empty()) {
            continue;
        }
        double length = 0.0;
        for (const double part : style.pattern) {
            length += part;
        }
        write(0, "LTYPE")(2, style.name)(70, 0)(3, "")(72, 65)(73, static_cast<int>(style.pattern.size()))(40, length);
        double sign = 1.0; // Gaps are negative.
        for (const double part : style.pattern) {
            write(49, sign * part);
            sign = -sign;
        }
    }
    write(0, "ENDTAB");
    write(0, "TABLE")(2, "LAYER")(70, static_cast<int>(kPens.size()) + 1);
    write(0, "LAYER")(2, "TEXT")(70, 0)(62, 7)(6, "CONTINUOUS");
    int color = 7;
    for (const Pen pen : kPens) {
        const auto& style = StyleOf(pen);
        write(0, "LAYER")(2, style.name)(70, 0)(62, color)(6, style.pattern.empty() ? "CONTINUOUS" : style.name);
        color = color == 7 ? 1 : color + 1; // Visible lines are black or white, the others colored.
    }
    write(0, "ENDTAB");
    write(0, "TABLE")(2, "STYLE")(70, 1);
    write(0, "STYLE")(2, "STANDARD")(70, 0)(40, 0.0)(41, 1.0)(50, 0.0)(71, 0)(42, kTextHeight)(3, "arial.ttf")(4, "");
    write(0, "ENDTAB")(0, "ENDSEC");
}

void WriteCurve(DxfWriter& write, const Stroke& stroke) {
    const char* layer = StyleOf(stroke.pen).name;
    const auto& curve = stroke.curve;
    const auto degrees = [](double radians) {
        const double turn = std::fmod(radians * 180.0 / kPi, 360.0);
        return turn < 0.0 ? turn + 360.0 : turn;
    };
    switch (curve.kind) {
    case Curve::Kind::Line:
        write(0, "LINE")(8, layer).At(10, curve.points.front()).At(11, curve.points.back());
        break;
    case Curve::Kind::Arc:
        if (curve.sweep >= 2.0 * kPi - 1.0e-9) {
            write(0, "CIRCLE")(8, layer).At(10, curve.center)(40, curve.radius);
        } else {
            write(0, "ARC")(8, layer).At(10, curve.center)(40, curve.radius)(50, degrees(curve.start))(51, degrees(curve.start + curve.sweep));
        }
        break;
    case Curve::Kind::Polyline:
        write(0, "POLYLINE")(8, layer)(66, 1).At(10, {})(70, 0);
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
    WriteTables(write);
    write(0, "SECTION")(2, "ENTITIES");
    for (const auto& stroke : sheet.strokes) {
        WriteCurve(write, stroke);
    }
    for (const auto& fill : sheet.fills) {
        // A SOLID with the last corner twice is a triangle.
        for (std::size_t i = 1; i + 1 < fill.points.size(); ++i) {
            write(0, "SOLID")(8, StyleOf(Pen::Thin).name).At(10, fill.points[0]).At(11, fill.points[i]).At(12, fill.points[i + 1]).At(13, fill.points[i + 1]);
        }
    }
    for (const auto& label : sheet.labels) {
        write(0, "TEXT")(8, "TEXT").At(10, label.at)(40, label.height)(1, DxfText(label.text))(50, label.angle * 180.0 / kPi)(7, "STANDARD");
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
