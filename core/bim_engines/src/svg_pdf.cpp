#include "svg_pdf.hpp"

#include "spark3d/io/detail/pdf_file.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <string_view>
#include <utility>

namespace spark3d::bim_engines {

namespace {

using Attributes = std::map<std::string, std::string, std::less<>>;
constexpr double kPointsPerPixel = 0.75;

struct Point {
    double x = 0.0;
    double y = 0.0;
};

/// x' = a x + c y + e, y' = b x + d y + f
struct Matrix {
    double a = 1.0, b = 0.0, c = 0.0, d = 1.0, e = 0.0, f = 0.0;

    [[nodiscard]] Point Apply(const Point& p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    [[nodiscard]] Matrix Then(const Matrix& inner) const {
        const Point origin = Apply({inner.e, inner.f});
        return {a * inner.a + c * inner.b, b * inner.a + d * inner.b, a * inner.c + c * inner.d, b * inner.c + d * inner.d, origin.x, origin.y};
    }
    [[nodiscard]] double Scale() const { return std::sqrt(std::abs(a * d - b * c)); }
};

struct Line {
    std::vector<Point> points;
    bool closed = false;
};

/// All numbers of a text, whatever is between them
std::vector<double> Numbers(std::string_view text) {
    std::vector<double> out;
    const char* at = text.data();
    const char* end = at + text.size();
    while (at < end) {
        double value = 0.0;
        const char* stop = bim::ReadNumber(at, end, value);
        if (stop && std::isfinite(value)) {
            out.push_back(value);
            at = stop;
        } else {
            ++at;
        }
    }
    return out;
}

std::string Get(const Attributes& from, std::string_view key, const char* instead = "") {
    const auto found = from.find(key);
    return found == from.end() ? instead : found->second;
}

double Number(const Attributes& from, std::string_view key, double instead = 0.0) {
    const auto numbers = Numbers(Get(from, key));
    return numbers.empty() ? instead : numbers.front();
}

/// UTF-8 with the marks of XML, as letters of Windows-1252, which the fonts of a PDF file have. Others become "?".
std::string PlainText(std::string_view text) {
    static const std::map<std::string_view, std::uint32_t> marks{{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
    static const std::map<std::uint32_t, char> special{{0x20AC, '\x80'}, {0x2026, '\x85'}, {0x2018, '\x91'}, {0x2019, '\x92'}, {0x201C, '\x93'},
                                                       {0x201D, '\x94'}, {0x2022, '\x95'}, {0x2013, '\x96'}, {0x2014, '\x97'}};
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        std::uint32_t code = static_cast<unsigned char>(text[i]);
        std::size_t length = 1;
        if (const auto end = code == '&' ? text.find(';', i) : std::string_view::npos; end != std::string_view::npos && end - i < 9) {
            const auto mark = text.substr(i + 1, end - i - 1);
            if (const auto known = marks.find(mark); known != marks.end()) {
                code = known->second;
                length = end - i + 1;
            } else if (mark.starts_with('#')) {
                const bool hex = mark.size() > 1 && mark[1] == 'x';
                const auto digits = mark.substr(hex ? 2 : 1);
                std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
                length = end - i + 1;
            }
        } else if (code >= 0xC0) {
            length = code >= 0xF0 ? 4 : code >= 0xE0 ? 3 : 2;
            code &= 0xFFU >> (length + 1);
            for (std::size_t k = 1; k < length && i + k < text.size(); ++k) {
                code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
            }
        }
        i += length;
        if (const auto letter = special.find(code); letter != special.end()) {
            out += letter->second;
        } else if (code < 0x80 || (code >= 0xA0 && code < 0x100)) {
            out += static_cast<char>(code < 0x20 ? ' ' : code);
        } else {
            out += '?';
        }
    }
    return out;
}

/// Nothing for "none"
std::optional<std::array<float, 3>> Color(const std::string& text) {
    if (text.empty() || text == "none" || text == "transparent") {
        return std::nullopt;
    }
    if (text.starts_with("url(")) {
        return std::array<float, 3>{0.92F, 0.92F, 0.92F};
    }
    if (text == "white") {
        return std::array<float, 3>{1.0F, 1.0F, 1.0F};
    }
    std::array<float, 3> out{};
    if (text.front() == '#' && (text.size() == 4 || text.size() == 7)) {
        const std::size_t digits = text.size() == 7 ? 2 : 1;
        for (std::size_t i = 0; i < 3; ++i) {
            int value = 0;
            const char* at = text.data() + 1 + i * digits;
            std::from_chars(at, at + digits, value, 16);
            out[i] = static_cast<float>(digits == 2 ? value : value * 17) / 255.0F;
        }
    }
    return out; // Black for what is unknown
}

Matrix Transform(std::string_view text) {
    Matrix out;
    while (true) {
        const auto open = text.find('(');
        const auto close = text.find(')', open);
        if (close == std::string_view::npos) {
            return out;
        }
        const auto name = text.substr(0, open);
        const auto n = Numbers(text.substr(open + 1, close - open - 1));
        text.remove_prefix(close + 1);
        if (n.empty()) {
            continue;
        }
        const double second = n.size() > 1 ? n[1] : 0.0;
        if (name.ends_with("translate")) {
            out = out.Then({1.0, 0.0, 0.0, 1.0, n[0], second});
        } else if (name.ends_with("scale")) {
            out = out.Then({n[0], 0.0, 0.0, n.size() > 1 ? second : n[0], 0.0, 0.0});
        } else if (name.ends_with("rotate")) {
            const double angle = n[0] * std::numbers::pi / 180.0;
            const Point center{n.size() > 2 ? n[1] : 0.0, n.size() > 2 ? n[2] : 0.0};
            out = out.Then({1.0, 0.0, 0.0, 1.0, center.x, center.y})
                      .Then({std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle), 0.0, 0.0})
                      .Then({1.0, 0.0, 0.0, 1.0, -center.x, -center.y});
        } else if (name.ends_with("matrix") && n.size() == 6) {
            out = out.Then({n[0], n[1], n[2], n[3], n[4], n[5]});
        }
    }
}

Line Oval(const Point& center, double radiusX, double radiusY) {
    Line out;
    out.closed = true;
    for (int i = 0; i < 48; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / 48.0;
        out.points.push_back({center.x + radiusX * std::cos(angle), center.y + radiusY * std::sin(angle)});
    }
    return out;
}

/// The arc of an SVG path, for circles. `sweep`: with growing angles
void AddArc(std::vector<Point>& points, double radius, bool large, bool sweep, const Point& to) {
    const Point from = points.back();
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    const double distance = std::hypot(dx, dy);
    if (distance < 1e-9 || radius <= 0.0) {
        points.push_back(to);
        return;
    }
    radius = std::max(radius, distance / 2.0);
    const double height = std::sqrt(radius * radius - distance * distance / 4.0) * (large == sweep ? 1.0 : -1.0);
    const Point center{(from.x + to.x) / 2.0 + dy / distance * height, (from.y + to.y) / 2.0 - dx / distance * height};
    const double begin = std::atan2(from.y - center.y, from.x - center.x);
    double end = std::atan2(to.y - center.y, to.x - center.x);
    if (sweep && end < begin) {
        end += 2.0 * std::numbers::pi;
    } else if (!sweep && end > begin) {
        end -= 2.0 * std::numbers::pi;
    }
    for (int i = 1; i <= 16; ++i) {
        const double angle = begin + (end - begin) * i / 16.0;
        points.push_back({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
    }
}

/// The commands M, L, H, V, Q, T, A and Z
std::vector<Line> Path(std::string_view text) {
    std::vector<Line> out;
    Point control{};
    std::size_t at = text.find_first_of("Mm");
    while (at < text.size()) {
        const char command = text[at];
        const auto next = text.find_first_of("MmLlHhVvQqTtAaZz", at + 1);
        const auto n = Numbers(text.substr(at + 1, next == std::string_view::npos ? next : next - at - 1));
        at = next;
        const char kind = static_cast<char>(command & ~0x20);
        const bool relative = command != kind;
        if (kind == 'M' && n.size() >= 2) {
            const Point last = relative && !out.empty() ? out.back().points.back() : Point{};
            out.push_back({{{last.x + n[0], last.y + n[1]}}, false});
        }
        if (out.empty()) {
            return out;
        }
        auto& points = out.back().points;
        if (kind == 'Z') {
            out.back().closed = true;
            continue;
        }
        const std::size_t step = kind == 'A' ? 7 : kind == 'Q' ? 4 : kind == 'H' || kind == 'V' ? 1 : 2;
        for (std::size_t i = kind == 'M' ? 2 : 0; i + step <= n.size(); i += step) {
            const Point last = points.back();
            const Point base = relative ? last : Point{};
            if (kind == 'H') {
                points.push_back({base.x + n[i], last.y});
            } else if (kind == 'V') {
                points.push_back({last.x, base.y + n[i]});
            } else if (kind == 'A') {
                AddArc(points, n[i], n[i + 3] != 0.0, n[i + 4] != 0.0, {base.x + n[i + 5], base.y + n[i + 6]});
            } else if (kind == 'Q' || kind == 'T') {
                control = kind == 'Q' ? Point{base.x + n[i], base.y + n[i + 1]} : Point{2.0 * last.x - control.x, 2.0 * last.y - control.y};
                const Point end{base.x + n[i + step - 2], base.y + n[i + step - 1]};
                for (int k = 1; k <= 8; ++k) {
                    const double t = k / 8.0;
                    const double s = 1.0 - t;
                    points.push_back({s * s * last.x + 2.0 * s * t * control.x + t * t * end.x, s * s * last.y + 2.0 * s * t * control.y + t * t * end.y});
                }
            } else {
                points.push_back({base.x + n[i], base.y + n[i + 1]});
            }
        }
    }
    return out;
}

/// Draws one picture on one page.
class PageWriter {
public:
    explicit PageWriter(HPDF_Doc pdf) : pdf_(pdf), page_(HPDF_AddPage(pdf)) {}

    void Draw(std::string_view svg) {
        std::vector<std::pair<Matrix, Attributes>> groups{{}};
        int hidden = 0; // Within <defs>
        for (std::size_t at = svg.find('<'); at != std::string_view::npos; at = svg.find('<', at + 1)) {
            const auto end = EndOf(svg, at);
            if (end == std::string_view::npos) {
                return;
            }
            std::string_view tag = svg.substr(at + 1, end - at - 1);
            const bool alone = tag.ends_with('/');
            const auto name = tag.substr(0, tag.find_first_of(" \t\r\n/", 1));
            at = end;
            if (name == "defs") {
                hidden += alone ? 0 : 1;
            } else if (name == "/defs") {
                hidden = std::max(0, hidden - 1);
            } else if (name == "/g" && groups.size() > 1) {
                groups.pop_back();
            }
            if (hidden > 0 || name.starts_with('/') || name.starts_with('?') || name.starts_with('!')) {
                continue;
            }
            Attributes own = Read(tag);
            const Matrix place = groups.back().first.Then(Transform(Get(own, "transform")));
            own.erase("transform");
            for (const auto& [key, value] : groups.back().second) {
                own.emplace(key, value);
            }
            if (name == "svg") {
                groups.back().first = Size(own);
            } else if (name == "g" && !alone) {
                own.erase("id");
                groups.emplace_back(place, std::move(own));
            } else if (name == "text") {
                Text(own, place, svg.substr(end + 1, svg.find('<', end) - end - 1));
            } else {
                Shape(name, own, place);
            }
        }
    }

private:
    /// The > that ends a tag. One within quotes does not
    static std::size_t EndOf(std::string_view svg, std::size_t at) {
        char quote = '\0';
        for (; at < svg.size(); ++at) {
            if (quote != '\0') {
                quote = svg[at] == quote ? '\0' : quote;
            } else if (svg[at] == '"' || svg[at] == '\'') {
                quote = svg[at];
            } else if (svg[at] == '>') {
                return at;
            }
        }
        return std::string_view::npos;
    }

    static Attributes Read(std::string_view tag) {
        Attributes out;
        for (std::size_t equals = tag.find('='); equals != std::string_view::npos; equals = tag.find('=')) {
            const auto name = tag.substr(0, equals);
            const char quote = equals + 1 < tag.size() ? tag[equals + 1] : '\0';
            const auto end = tag.find(quote, equals + 2);
            if (end == std::string_view::npos) {
                break;
            }
            const auto start = name.find_last_of(" \t\r\n");
            out[std::string(name.substr(start == std::string_view::npos ? 0 : start + 1))] = std::string(tag.substr(equals + 2, end - equals - 2));
            tag.remove_prefix(end + 1);
        }
        return out;
    }

    /// PDF counts from the bottom, SVG from the top
    Matrix Size(const Attributes& svg) {
        const double width = std::clamp(Number(svg, "width", 1600.0) * kPointsPerPixel, 72.0, 14000.0);
        const double height = std::clamp(Number(svg, "height", 1100.0) * kPointsPerPixel, 72.0, 14000.0);
        pageWidth_ = width / kPointsPerPixel;
        pageHeight_ = height / kPointsPerPixel;
        HPDF_Page_SetWidth(page_, static_cast<HPDF_REAL>(width));
        HPDF_Page_SetHeight(page_, static_cast<HPDF_REAL>(height));
        return {kPointsPerPixel, 0.0, 0.0, -kPointsPerPixel, 0.0, height};
    }

    /// A length can be a share of the page, such as 100%
    static double Length(const Attributes& a, std::string_view key, double page) {
        const double value = Number(a, key);
        return Get(a, key).ends_with('%') ? value / 100.0 * page : value;
    }

    void Shape(std::string_view name, const Attributes& a, const Matrix& place) {
        std::vector<Line> lines;
        if (name == "line") {
            lines.push_back({{{Number(a, "x1"), Number(a, "y1")}, {Number(a, "x2"), Number(a, "y2")}}, false});
        } else if (name == "rect") {
            const Point p{Number(a, "x"), Number(a, "y")};
            const double w = Length(a, "width", pageWidth_);
            const double h = Length(a, "height", pageHeight_);
            lines.push_back({{p, {p.x + w, p.y}, {p.x + w, p.y + h}, {p.x, p.y + h}}, true});
        } else if (name == "circle") {
            lines.push_back(Oval({Number(a, "cx"), Number(a, "cy")}, Number(a, "r"), Number(a, "r")));
        } else if (name == "ellipse") {
            lines.push_back(Oval({Number(a, "cx"), Number(a, "cy")}, Number(a, "rx"), Number(a, "ry")));
        } else if (name == "polygon" || name == "polyline") {
            const auto n = Numbers(Get(a, "points"));
            Line line;
            line.closed = name == "polygon";
            for (std::size_t i = 0; i + 1 < n.size(); i += 2) {
                line.points.push_back({n[i], n[i + 1]});
            }
            lines.push_back(std::move(line));
        } else if (name == "path") {
            lines = Path(Get(a, "d"));
        }
        Paint(lines, a, place, name != "line");
    }

    void Paint(const std::vector<Line>& lines, const Attributes& a, const Matrix& place, bool canFill) {
        const auto fill = canFill ? Color(Get(a, "fill", "black")) : std::nullopt;
        const double width = Number(a, "stroke-width", 1.0) * place.Scale();
        const auto stroke = width > 0.0 ? Color(Get(a, "stroke")) : std::nullopt;
        if (!fill && !stroke) {
            return;
        }
        const double opacity = Number(a, "opacity", 1.0);
        Opacity(opacity * Number(a, "fill-opacity", 1.0), opacity * Number(a, "stroke-opacity", 1.0));
        if (fill) {
            HPDF_Page_SetRGBFill(page_, (*fill)[0], (*fill)[1], (*fill)[2]);
        }
        if (stroke) {
            HPDF_Page_SetRGBStroke(page_, (*stroke)[0], (*stroke)[1], (*stroke)[2]);
            HPDF_Page_SetLineWidth(page_, static_cast<HPDF_REAL>(width));
            Dash(Numbers(Get(a, "stroke-dasharray")), place.Scale());
        }
        bool any = false;
        for (const auto& line : lines) {
            for (std::size_t i = 0; line.points.size() > 1 && i < line.points.size(); ++i) {
                const Point p = place.Apply(line.points[i]);
                (i == 0 ? HPDF_Page_MoveTo : HPDF_Page_LineTo)(page_, static_cast<HPDF_REAL>(p.x), static_cast<HPDF_REAL>(p.y));
                any = true;
            }
            if (line.closed && line.points.size() > 1) {
                HPDF_Page_ClosePath(page_);
            }
        }
        if (any) {
            (fill && stroke ? HPDF_Page_FillStroke : fill ? HPDF_Page_Fill : HPDF_Page_Stroke)(page_);
        }
    }

    void Dash(const std::vector<double>& lengths, double scale) {
        std::array<HPDF_REAL, 8> pattern{};
        std::size_t count = std::min(lengths.size() == 1 ? 2 : lengths.size() / 2 * 2, pattern.size());
        for (std::size_t i = 0; i < count; ++i) {
            pattern[i] = static_cast<HPDF_REAL>(lengths[i % lengths.size()] * scale);
            if (pattern[i] <= 0.0F) {
                count = 0;
            }
        }
        HPDF_Page_SetDash(page_, count > 0 ? pattern.data() : nullptr, static_cast<HPDF_UINT>(count), 0.0F);
    }

    void Opacity(double fill, double stroke) {
        const std::pair wanted{static_cast<int>(std::lround(fill * 100.0)), static_cast<int>(std::lround(stroke * 100.0))};
        auto& state = opacities_[wanted];
        if (state == nullptr) {
            state = HPDF_CreateExtGState(pdf_);
            HPDF_ExtGState_SetAlphaFill(state, static_cast<HPDF_REAL>(std::clamp(fill, 0.0, 1.0)));
            HPDF_ExtGState_SetAlphaStroke(state, static_cast<HPDF_REAL>(std::clamp(stroke, 0.0, 1.0)));
        }
        HPDF_Page_SetExtGState(page_, state);
    }

    void Text(const Attributes& a, const Matrix& place, std::string_view content) {
        const std::string text = PlainText(content);
        const auto fill = Color(Get(a, "fill", "black"));
        const double size = Number(a, "font-size", 16.0);
        if (text.empty() || !fill || size <= 0.0) {
            return;
        }
        const std::string weight = Get(a, "font-weight");
        const bool bold = weight == "bold" || Number(a, "font-weight") >= 600.0;
        const HPDF_Font font = HPDF_GetFont(pdf_, bold ? "Helvetica-Bold" : "Helvetica", "WinAnsiEncoding");
        const double opacity = Number(a, "opacity", 1.0) * Number(a, "fill-opacity", 1.0);
        Opacity(opacity, opacity);
        HPDF_Page_SetRGBFill(page_, (*fill)[0], (*fill)[1], (*fill)[2]);
        HPDF_Page_BeginText(page_);
        HPDF_Page_SetFontAndSize(page_, font, static_cast<HPDF_REAL>(size));
        const std::string anchor = Get(a, "text-anchor");
        const double width = HPDF_Page_TextWidth(page_, text.c_str());
        const double x = Number(a, "x") - (anchor == "middle" ? width / 2.0 : anchor == "end" ? width : 0.0);
        const Matrix m = place.Then({1.0, 0.0, 0.0, -1.0, x, Number(a, "y")});
        HPDF_Page_SetTextMatrix(page_, static_cast<HPDF_REAL>(m.a), static_cast<HPDF_REAL>(m.b), static_cast<HPDF_REAL>(m.c),
                                static_cast<HPDF_REAL>(m.d), static_cast<HPDF_REAL>(m.e), static_cast<HPDF_REAL>(m.f));
        HPDF_Page_ShowText(page_, text.c_str());
        HPDF_Page_EndText(page_);
    }

    HPDF_Doc pdf_;
    HPDF_Page page_;
    double pageWidth_ = 0.0; // In pixels of the picture
    double pageHeight_ = 0.0;
    std::map<std::pair<int, int>, HPDF_ExtGState> opacities_;
};

} // namespace

std::string WriteSvgPagesAsPdf(const std::vector<std::string>& svgPages, const std::string& title, const std::filesystem::path& file) {
    if (svgPages.empty()) {
        return "Choose at least one sheet.";
    }
    const HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (pdf == nullptr) {
        return "The PDF file could not be made.";
    }
    HPDF_SetCompressionMode(pdf, HPDF_COMP_ALL);
    HPDF_SetInfoAttr(pdf, HPDF_INFO_TITLE, PlainText(title).c_str());
    for (const auto& page : svgPages) {
        PageWriter(pdf).Draw(page);
    }
    const HPDF_STATUS status = HPDF_GetError(pdf);
    const bool saved = status == HPDF_OK && io::detail::SavePdf(pdf, file);
    HPDF_Free(pdf);
    if (status != HPDF_OK) {
        return "The sheets could not be drawn as PDF (error " + std::to_string(status) + ").";
    }
    return saved ? "" : "The PDF file could not be written.";
}

} // namespace spark3d::bim_engines
