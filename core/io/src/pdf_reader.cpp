#include "spark3d/io/io_pipeline.hpp"

#include "pdf_parts.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Reads the lines and curves of a page of a PDF file. The file can come from anywhere, so nothing in it is trusted.
namespace spark3d::io::pdf {

using kernel::SketchCurveKind;

namespace {

constexpr std::size_t kMostCurves = 200000;

double Distance(const Vec2& a, const Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v); }

/// A piece of a circle, which PDF files can only write as a free curve.
struct Round {
    Vec2 center;
    double radius = 0.0;
    double from = 0.0;
    double sweep = 0.0; // Counterclockwise when it is positive, in radians
};

std::optional<Round> RoundOf(const std::array<Vec2, 4>& p) {
    const Vec2 a{p[1].u - p[0].u, p[1].v - p[0].v};
    const Vec2 b{p[3].u - p[2].u, p[3].v - p[2].v};
    const double cross = a.u * b.v - a.v * b.u;
    const double chord = Distance(p[0], p[3]);
    if (chord < 1.0e-9 || std::abs(cross) < 1.0e-4 * std::hypot(a.u, a.v) * std::hypot(b.u, b.v)) {
        return std::nullopt;
    }
    // The center lies across both ends.
    const double t = ((p[3].u - p[0].u) * b.u + (p[3].v - p[0].v) * b.v) / -cross;
    const Vec2 center{p[0].u + a.v * t, p[0].v - a.u * t};
    const double radius = Distance(center, p[0]);
    if (!std::isfinite(radius) || radius > 1.0e4 * chord) {
        return std::nullopt;
    }
    for (int i = 1; i <= 8; ++i) {
        const double s = i / 8.0;
        const double r = 1.0 - s;
        const std::array<double, 4> w{r * r * r, 3 * r * r * s, 3 * r * s * s, s * s * s};
        Vec2 at;
        for (std::size_t k = 0; k < 4; ++k) {
            at = {at.u + w[k] * p[k].u, at.v + w[k] * p[k].v};
        }
        if (std::abs(Distance(center, at) - radius) > 6.0e-4 * radius) {
            return std::nullopt;
        }
    }
    Round out{center, radius, std::atan2(p[0].v - center.v, p[0].u - center.u), 0.0};
    out.sweep = std::remainder(std::atan2(p[3].v - center.v, p[3].u - center.u) - out.from, 2.0 * std::numbers::pi);
    return (out.sweep > 0.0) == (cross > 0.0) ? std::optional(out) : std::nullopt;
}

} // namespace

std::string Drawer::Draw(const std::string& content, const Value& resources, const FlatMove& move, int depth, const std::string& layer) {
    struct State {
        FlatMove move;
        bool paintsWhite = false;
    };
    std::vector<State> saved;
    State now{move, false};
    std::vector<std::string> layers{layer};
    std::vector<Value> operands;
    Scanner scanner(content);
    while (!scanner.AtEnd()) {
        Value next = scanner.Next(false);
        if (!next.Is(Kind::Word)) {
            if (operands.size() < 256) {
                operands.push_back(std::move(next));
            }
            continue;
        }
        const std::string& op = next.text;
        const auto n = [&](std::size_t i) { return i < operands.size() ? operands[i].number : 0.0; };
        const auto at = [&](std::size_t i) { return now.move(Vec2{n(i), n(i + 1)}); };
        const std::size_t count = operands.size();
        if (op == "q" && saved.size() < 1000) {
            saved.push_back(now);
        } else if (op == "Q" && !saved.empty()) {
            now = saved.back();
            saved.pop_back();
        } else if (op == "cm" && count == 6) {
            now.move = now.move.After({n(0), n(1), n(2), n(3), n(4), n(5)});
        } else if (op == "m" && count == 2) {
            start_ = pen_ = at(0);
        } else if (op == "l" && count == 2) {
            LineTo(at(0));
        } else if (op == "c" && count == 6) {
            CurveTo(at(0), at(2), at(4));
        } else if (op == "v" && count == 4) {
            CurveTo(pen_, at(0), at(2));
        } else if (op == "y" && count == 4) {
            CurveTo(at(0), at(2), at(2));
        } else if (op == "h") {
            LineTo(start_);
            Break();
        } else if (op == "re" && count == 4) {
            Break();
            const Vec2 corner{n(0), n(1)};
            start_ = pen_ = now.move(corner);
            LineTo(now.move({corner.u + n(2), corner.v}));
            LineTo(now.move({corner.u + n(2), corner.v + n(3)}));
            LineTo(now.move({corner.u, corner.v + n(3)}));
            LineTo(start_);
            Break();
        } else if (op == "S" || op == "B" || op == "B*") {
            Paint(layers.back());
        } else if (op == "s" || op == "b" || op == "b*") {
            LineTo(start_);
            Paint(layers.back());
        } else if (op == "f" || op == "F" || op == "f*") {
            LineTo(start_);
            now.paintsWhite ? path_.clear() : Paint(layers.back()); // White areas only cover something.
        } else if (op == "n") {
            path_.clear();
        } else if (op == "g") {
            now.paintsWhite = n(0) >= 1.0;
        } else if (op == "rg" || ((op == "sc" || op == "scn") && count == 3)) {
            now.paintsWhite = n(0) >= 1.0 && n(1) >= 1.0 && n(2) >= 1.0;
        } else if (op == "k" || ((op == "sc" || op == "scn") && count == 4)) {
            now.paintsWhite = n(0) + n(1) + n(2) + n(3) <= 0.0;
        } else if (op == "sc" || op == "scn") {
            now.paintsWhite = count == 1 && operands[0].Is(Kind::Number) && n(0) >= 1.0;
        } else if (op == "cs") {
            now.paintsWhite = false;
        } else if (op == "BMC" || op == "BDC") {
            std::string name = layers.back();
            if (op == "BDC" && count == 2 && operands[0].text == "OC") {
                const Value& group = file_.Entry(file_.Entry(resources, "Properties"), operands[1].text);
                name = Plain(file_.Entry(group, "Name").text);
            }
            if (layers.size() < 1000) {
                layers.push_back(name);
            }
        } else if (op == "EMC" && layers.size() > 1) {
            layers.pop_back();
        } else if (op == "Do" && count == 1) {
            if (auto error = Place(operands[0].text, resources, now.move, depth, layers.back()); !error.empty()) {
                return error;
            }
        } else if (op == "BI") {
            ++out_.skipped["IMAGE"];
            SkipImage(content, scanner);
        } else if (op == "Tj" || op == "TJ" || op == "'" || op == "\"") {
            ++out_.skipped["TEXT"];
        }
        operands.clear();
        if (out_.curves.size() + out_.segments.size() + path_.size() > kMostCurves) {
            return "The page has too many lines for a sketch";
        }
    }
    return {};
}

std::string Drawer::Place(const std::string& name, const Value& resources, const FlatMove& move, int depth, const std::string& layer) {
    const Value& all = file_.Entry(resources, "XObject");
    const auto found = all.entries.find(name);
    if (found == all.entries.end()) {
        return {};
    }
    const Value& what = file_.Meaning(found->second);
    if (file_.Entry(what, "Subtype").text != "Form") {
        ++out_.skipped["IMAGE"];
        return {};
    }
    if (depth > 12 || ++placed_ > 20000) {
        return "The drawings in the PDF file contain each other too often";
    }
    const auto content = file_.Stream(found->second);
    if (!content) {
        return {};
    }
    FlatMove own;
    if (const Value& m = file_.Entry(what, "Matrix"); m.list.size() == 6) {
        own = {m.list[0].number, m.list[1].number, m.list[2].number, m.list[3].number, m.list[4].number, m.list[5].number};
    }
    const Value& its = file_.Entry(what, "Resources");
    const auto before = std::exchange(path_, {});
    const auto error = Draw(*content, its.Is(Kind::Dictionary) ? its : resources, move.After(own), depth + 1, layer);
    path_ = before;
    return error;
}

void Drawer::SkipImage(const std::string& content, Scanner& scanner) {
    for (auto at = content.find("EI", scanner.At()); at != std::string::npos; at = content.find("EI", at + 2)) {
        if (at > 0 && IsBlank(content[at - 1]) && (at + 2 >= content.size() || IsBlank(content[at + 2]))) {
            scanner.MoveTo(at + 2);
            return;
        }
    }
    scanner.MoveTo(content.size());
}

std::string Drawer::Plain(const std::string& text) {
    if (!text.starts_with("\xFE\xFF")) {
        std::string out;
        std::copy_if(text.begin(), text.end(), std::back_inserter(out), [](char c) { return c >= ' ' && c <= '~'; });
        return out;
    }
    std::string out;
    for (std::size_t i = 2; i + 1 < text.size(); i += 2) {
        out += text[i] == '\0' && text[i + 1] >= ' ' ? text[i + 1] : '?';
    }
    return out;
}

void Drawer::LineTo(const Vec2& to) {
    if (Distance(pen_, to) > 1.0e-7) {
        path_.push_back({{pen_, to}});
    }
    pen_ = to;
}

void Drawer::CurveTo(const Vec2& a, const Vec2& b, const Vec2& to) {
    path_.push_back({{pen_, a, b, to}});
    pen_ = to;
}

void Drawer::Paint(const std::string& layer) {
    std::optional<Round> round;
    const auto finish = [&]() {
        if (!round) {
            return;
        }
        const auto at = [&](double angle) {
            return Vec2{round->center.u + round->radius * std::cos(angle), round->center.v + round->radius * std::sin(angle)};
        };
        if (std::abs(round->sweep) > 2.0 * std::numbers::pi - 1.0e-3) {
            out_.curves.push_back({{SketchCurveKind::Circle, {round->center}, round->radius}, layer});
        } else {
            const Vec2 from = at(round->from);
            const Vec2 to = at(round->from + round->sweep);
            out_.curves.push_back({{SketchCurveKind::Arc, {round->center, round->sweep > 0.0 ? from : to, round->sweep > 0.0 ? to : from}, 0.0}, layer});
        }
        round.reset();
    };
    for (const auto& piece : path_) {
        const bool isFinite = std::all_of(piece.points.begin(), piece.points.end(),
                                          [](const Vec2& p) { return std::abs(p.u) < 1.0e9 && std::abs(p.v) < 1.0e9; });
        if (piece.points.size() != 4 || !isFinite) {
            finish();
            if (piece.points.size() == 2 && isFinite) {
                out_.segments.push_back({piece.points[0], piece.points[1], layer});
            }
            continue;
        }
        const std::array<Vec2, 4> p{piece.points[0], piece.points[1], piece.points[2], piece.points[3]};
        if (const auto next = RoundOf(p)) {
            const double near = 1.0e-3 * next->radius;
            if (round && Distance(round->center, next->center) < near && std::abs(round->radius - next->radius) < near &&
                (round->sweep > 0.0) == (next->sweep > 0.0) &&
                std::abs(std::remainder(round->from + round->sweep - next->from, 2.0 * std::numbers::pi)) < 1.0e-3 &&
                std::abs(round->sweep) < 2.0 * std::numbers::pi - 1.0e-3) {
                round->sweep += next->sweep;
            } else {
                finish();
                round = next;
            }
            continue;
        }
        finish();
        if (const auto length = Distance(p[0], p[1]) + Distance(p[1], p[2]) + Distance(p[2], p[3]); length > 1.0e-7) {
            if (length - Distance(p[0], p[3]) < 1.0e-6 * length) {
                out_.segments.push_back({p[0], p[3], layer});
            } else {
                out_.curves.push_back({detail::Sound({SketchCurveKind::ControlSpline, piece.points, 0.0}), layer});
            }
        }
    }
    finish();
    path_.clear();
}

} // namespace spark3d::io::pdf

namespace spark3d::io {

using namespace pdf;
using detail::FlatMove;
using kernel::SketchCurveKind;
using kernel::Vec2;

kernel::Result<int> IoPipeline::CountPdfPages(const std::filesystem::path& path) {
    const auto file = Open(path);
    return file ? kernel::Result<int>::Success(static_cast<int>(file.value->Pages().size())) : kernel::Result<int>::Failure(file.error);
}

kernel::Result<Sketch2DData> IoPipeline::ImportPdf(const std::filesystem::path& path, int page) {
    using Out = kernel::Result<Sketch2DData>;
    auto opened = Open(path);
    if (!opened) {
        return Out::Failure(opened.error);
    }
    File& file = *opened.value;
    if (page < 1 || page > static_cast<int>(file.Pages().size())) {
        return Out::Failure("The PDF file has no page " + std::to_string(page));
    }
    const Value& sheet = file.Pages()[static_cast<std::size_t>(page - 1)];
    std::string content;
    const auto contents = sheet.entries.find("Contents");
    if (contents != sheet.entries.end()) {
        const Value& what = file.Meaning(contents->second);
        const std::vector<Value> parts = what.Is(Kind::List) ? what.list : std::vector<Value>{contents->second};
        for (const auto& part : parts) {
            const auto text = file.Stream(part);
            if (!text) {
                return Out::Failure("The page is packed in a way that cannot be read");
            }
            content += *text + "\n";
        }
    }
    Sketch2DData out;
    const Value& unit = file.Entry(sheet, "UserUnit");
    out.millimetersPerUnit = 25.4 / 72.0 * (unit.number > 0.0 && unit.number < 1.0e6 ? unit.number : 1.0);
    const double turn = -std::remainder(file.Entry(sheet, "Rotate").number, 360.0) * std::numbers::pi / 180.0;
    const FlatMove upright{std::round(std::cos(turn)), std::round(std::sin(turn)), -std::round(std::sin(turn)), std::round(std::cos(turn)), 0.0, 0.0};
    Drawer drawer(file, out);
    if (auto error = drawer.Draw(content, file.Entry(sheet, "Resources"), upright, 0, {}); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::io
