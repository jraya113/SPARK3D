#include "glyphs.hpp"

#include "painter.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>

namespace spark3d::drawing {

using namespace detail;

namespace {

struct TypedSign {
    std::string_view typed;
    char32_t sign;
};
constexpr char32_t Circled(char letter) {
    return sign::kCircledA + static_cast<char32_t>(letter - 'A');
}
constexpr std::array kTyped{
    TypedSign{"(M)", Circled('M')}, TypedSign{"(L)", Circled('L')}, TypedSign{"(P)", Circled('P')}, TypedSign{"(F)", Circled('F')},
    TypedSign{"(T)", Circled('T')}, TypedSign{"(U)", Circled('U')}, TypedSign{"(I)", Circled('I')}, TypedSign{"(E)", Circled('E')},
    TypedSign{"(ST)", sign::kStatistical}, TypedSign{"(CF)", sign::kContinuous}, TypedSign{"(SF)", sign::kSpotface},
    TypedSign{"(CB)", sign::kCounterbore}, TypedSign{"(CS)", sign::kCountersink}, TypedSign{"(DEEP)", sign::kDepth},
    TypedSign{"(SQ)", sign::kSquare}, TypedSign{"(DP)", sign::kDynamicProfile}, TypedSign{"(TR)", sign::kTranslation}};

bool IsCircled(char32_t code) {
    return code >= Circled('A') && code <= Circled('Z');
}

void Append(std::string& out, char32_t code) { // All signs are between U+0800 and U+FFFF.
    out += static_cast<char>(0xE0U | (code >> 12U));
    out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
    out += static_cast<char>(0x80U | (code & 0x3FU));
}

/// The sign that starts here, or 0. All of them take three bytes.
char32_t SignAt(std::string_view text, std::size_t at) {
    const auto byte = [&](std::size_t i) { return static_cast<char32_t>(static_cast<unsigned char>(text[i])); };
    if (at + 2 >= text.size() || (byte(at) & 0xF0U) != 0xE0U) {
        return 0;
    }
    const char32_t code = ((byte(at) & 0x0FU) << 12U) | ((byte(at + 1) & 0x3FU) << 6U) | (byte(at + 2) & 0x3FU);
    return SignWidth(code, 1.0) > 0.0 ? code : 0;
}

/// Draws a sign whose lower left corner is at `origin`.
void DrawSignGlyph(Painter& paint, char32_t code, const Vec2& origin, double height, double angle) {
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const Vec2 up = Left(along);
    const auto at = [&](double u, double v) { return Add(origin, Add(Mul(along, u * height), Mul(up, v * height))); };
    const auto path = [&](std::initializer_list<Vec2> points) {
        for (const Vec2* p = points.begin(); p + 1 != points.end(); ++p) {
            paint.Line(Pen::Thin, at(p->u, p->v), at((p + 1)->u, (p + 1)->v));
        }
    };
    const auto letters = [&](const std::string& text, double u, double v, double size) {
        paint.Text(text, at(u, v), size * height, Align::Center, angle);
    };
    if (IsCircled(code)) {
        paint.Draw(Pen::Thin, Arc(at(0.86, 0.5), 0.75 * height, 0.0, 2.0 * kPi));
        letters(std::string(1, static_cast<char>('A' + (code - sign::kCircledA))), 0.86, 0.1, 0.8);
        return;
    }
    switch (code) {
    case sign::kStatistical:
    case sign::kContinuous:
        path({{0.1, 0.5}, {0.6, 1.2}, {2.2, 1.2}, {2.7, 0.5}, {2.2, -0.2}, {0.6, -0.2}, {0.1, 0.5}});
        letters(code == sign::kStatistical ? "ST" : "CF", 1.4, 0.1, 0.8);
        break;
    case sign::kSpotface:
        letters("SF", 1.0, 0.25, 0.6);
        [[fallthrough]];
    case sign::kCounterbore: {
        const double right = code == sign::kSpotface ? 1.8 : 1.6;
        path({{0.2, 1.0}, {0.2, 0.0}, {right, 0.0}, {right, 1.0}});
        break;
    }
    case sign::kCountersink:
        path({{0.2, 1.0}, {0.9, 0.0}, {1.6, 1.0}});
        break;
    case sign::kDepth:
        path({{0.2, 1.0}, {1.2, 1.0}});
        path({{0.7, 1.0}, {0.7, 0.3}});
        paint.Shape({at(0.7, 0.0), at(0.5, 0.5), at(0.9, 0.5)});
        break;
    case sign::kSquare:
        path({{0.1, 0.0}, {1.1, 0.0}, {1.1, 1.0}, {0.1, 1.0}, {0.1, 0.0}});
        break;
    case sign::kConicalTaper:
        path({{0.3, 0.0}, {0.3, 1.0}, {1.7, 0.5}, {0.3, 0.0}});
        path({{0.1, 0.5}, {1.9, 0.5}});
        break;
    case sign::kSlope:
        path({{0.1, 0.0}, {0.1, 1.0}, {1.7, 0.0}, {0.1, 0.0}});
        break;
    case sign::kDynamicProfile:
        path({{0.1, 0.0}, {0.7, 1.0}, {1.3, 0.0}, {0.1, 0.0}});
        break;
    case sign::kTranslation:
        path({{0.1, 0.0}, {0.1, 1.0}, {1.1, 0.5}, {0.1, 0.0}});
        break;
    default:
        break;
    }
}

} // namespace

double SignWidth(char32_t code, double height) {
    if (IsCircled(code)) {
        return 1.72 * height;
    }
    switch (code) {
    case sign::kStatistical:
    case sign::kContinuous:
        return 2.8 * height;
    case sign::kSpotface:
        return 2.0 * height;
    case sign::kCounterbore:
    case sign::kCountersink:
    case sign::kSlope:
        return 1.8 * height;
    case sign::kConicalTaper:
        return 2.0 * height;
    case sign::kDepth:
    case sign::kDynamicProfile:
        return 1.4 * height;
    case sign::kSquare:
    case sign::kTranslation:
        return 1.3 * height;
    default:
        return 0.0;
    }
}

std::vector<TextPiece> SplitText(std::string_view text) {
    std::vector<TextPiece> out;
    std::string plain;
    for (std::size_t i = 0; i < text.size();) {
        const char32_t code = SignAt(text, i);
        if (code == 0) {
            plain += text[i++];
            continue;
        }
        if (!plain.empty()) {
            out.push_back({std::move(plain)});
            plain.clear();
        }
        out.push_back({{}, code});
        i += 3;
    }
    if (!plain.empty()) {
        out.push_back({std::move(plain)});
    }
    return out;
}

std::string WithSigns(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto found = std::find_if(kTyped.begin(), kTyped.end(), [&](const TypedSign& each) {
            return text.compare(i, each.typed.size(), each.typed) == 0;
        });
        if (found == kTyped.end()) {
            out += text[i++];
        } else {
            Append(out, found->sign);
            i += found->typed.size();
        }
    }
    return out;
}

void Painter::Arrow(const Vec2& tip, const Vec2& way, double length) {
    const ArrowHead head = length > 0.0 ? ArrowHead::Filled : look_.head;
    length = length > 0.0 ? length : look_.arrow;
    const Vec2 back = Sub(tip, Mul(way, length));
    const Vec2 side = Mul(Left(way), length / 6.0);
    switch (head) {
    case ArrowHead::Filled:
        out_.fills.push_back({owner_, {tip, Add(back, side), Sub(back, side)}});
        break;
    case ArrowHead::Open:
        Line(Pen::Thin, tip, Add(back, side));
        Line(Pen::Thin, tip, Sub(back, side));
        break;
    case ArrowHead::Dot: {
        constexpr int kSides = 16;
        std::vector<Vec2> points;
        for (int i = 0; i < kSides; ++i) {
            points.push_back(Polar(tip, 0.2 * length, 2.0 * kPi * i / kSides));
        }
        out_.fills.push_back({owner_, std::move(points)});
        break;
    }
    case ArrowHead::Slash: {
        const Vec2 half = Mul(Unit(Add(way, Left(way))), 0.5 * length);
        Line(Pen::Thin, Sub(tip, half), Add(tip, half));
        break;
    }
    }
}

void Painter::Text(const std::string& text, const Vec2& at, double height, Align align, double angle, bool bold) {
    bold = bold || isBold_;
    const auto pieces = SplitText(text);
    const std::string font = font_ == kFonts.front().name ? std::string() : font_;
    if (pieces.size() == 1 && pieces[0].sign == 0) {
        out_.labels.push_back({owner_, text, at, height, angle, align, bold, isItalic_, font});
        return;
    }
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const double width = TextWidth(text, height, bold);
    Vec2 place = Sub(at, Mul(along, align == Align::Left ? 0.0 : align == Align::Center ? 0.5 * width : width));
    for (const auto& piece : pieces) {
        if (piece.sign == 0) {
            out_.labels.push_back({owner_, piece.text, place, height, angle, Align::Left, bold, isItalic_, font});
            place = Add(place, Mul(along, TextWidth(piece.text, height, bold)));
        } else {
            DrawSignGlyph(*this, piece.sign, place, height, angle);
            place = Add(place, Mul(along, SignWidth(piece.sign, height)));
        }
    }
}

} // namespace spark3d::drawing
