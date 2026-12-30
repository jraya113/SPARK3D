#include "spark3d/bim/part_form.hpp"

#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kFarthest = 1e7; // Meters. National grids stay below.

std::string PointsText(const std::vector<Vec3>& points) {
    std::string out;
    for (const auto& p : points) {
        for (const double value : {p.x, p.y, p.z}) {
            out += (out.empty() ? "" : " ") + NumberText(std::round(value * 1e9) / 1e9);
        }
    }
    return out;
}

/// Nothing when it is not a list of numbers
std::optional<std::vector<double>> NumbersFrom(const std::string& text) {
    std::vector<double> values;
    const char* at = text.data();
    const char* const end = at + text.size();
    for (; at != end; at += *at == ' ' ? 1 : 0) {
        if (*at == ' ') {
            continue;
        }
        double value = 0.0;
        const char* const next = ReadNumber(at, end, value);
        if (!next || next == at || !(std::abs(value) <= kFarthest)) {
            return std::nullopt;
        }
        values.push_back(value);
        at = next;
        if (at == end) {
            break;
        }
    }
    return values;
}

/// Nothing when it is not a list of points
std::optional<std::vector<Vec3>> PointsFrom(const std::string& text) {
    const auto numbers = NumbersFrom(text);
    if (!numbers || numbers->empty() || numbers->size() % 3 != 0) {
        return std::nullopt;
    }
    const auto& values = *numbers;
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < values.size(); i += 3) {
        out.push_back({values[i], values[i + 1], values[i + 2]});
    }
    return out;
}

} // namespace

std::map<std::string, std::string> TextOf(const SteelSection& section) {
    if (section.IsEmpty()) {
        return {};
    }
    std::string edges;
    for (const auto& loop : section.edges) {
        edges += edges.empty() ? "" : ";";
        for (const auto& p : loop) {
            edges += " " + NumberText(std::round(p.x * 1e6) / 1e6) + " " + NumberText(std::round(p.y * 1e6) / 1e6);
        }
    }
    return {{"Profile", section.name}, {"Section", edges.substr(1)}};
}

SteelSection SectionFrom(const std::map<std::string, std::string>& texts) {
    const auto name = texts.find("Profile");
    const auto edges = texts.find("Section");
    if (name == texts.end() || edges == texts.end()) {
        return {};
    }
    SteelSection section{name->second, {}};
    std::istringstream in(edges->second);
    for (std::string text; std::getline(in, text, ';');) {
        const auto values = NumbersFrom(text);
        if (!values || values->size() % 2 != 0) {
            return {};
        }
        auto& loop = section.edges.emplace_back();
        for (std::size_t i = 0; i < values->size(); i += 2) {
            loop.push_back({(*values)[i], (*values)[i + 1], 0.0});
        }
    }
    return ProblemOf(section).empty() ? section : SteelSection{};
}

std::map<std::string, std::string> TextOf(const PartForm& form) {
    std::map<std::string, std::string> out{{"Height", NumberText(form.height)}};
    for (const auto& [key, value] : {std::pair{"Frame", form.frame}, std::pair{"Across", form.across}, std::pair{"Up", form.up}, std::pair{"Steps", static_cast<double>(form.steps)}}) {
        if (value != 0.0) {
            out[key] = NumberText(value);
        }
    }
    for (const double slope : form.slopes) {
        auto& text = out["Slopes"];
        text += (text.empty() ? "" : " ") + NumberText(slope);
    }
    if (!form.section.IsEmpty()) {
        out.merge(TextOf(form.section));
        if (form.turn != 0.0) {
            out["Turn"] = NumberText(form.turn);
        }
    }
    if (form.isRound) {
        out["Round"] = "1";
    }
    if (!form.line.empty()) {
        out["Line"] = PointsText(form.line);
        out["Width"] = NumberText(form.width);
        return out;
    }
    for (const auto& loop : form.outline) {
        auto& text = out["Outline"];
        text += (text.empty() ? "" : "; ") + PointsText(loop);
    }
    return out;
}

std::optional<PartForm> FormFrom(const std::map<std::string, std::string>& texts) {
    const auto number = [&](const char* key) {
        const auto found = texts.find(key);
        double value = 0.0;
        const bool ok = found != texts.end() && ReadNumber(found->second.data(), found->second.data() + found->second.size(), value);
        return ok && std::abs(value) <= kFarthest ? value : 0.0; // Also false for what is no number
    };
    PartForm form;
    form.width = number("Width");
    form.height = number("Height");
    form.frame = std::max(0.0, number("Frame"));
    form.across = std::max(0.0, number("Across"));
    form.up = std::max(0.0, number("Up"));
    form.section = SectionFrom(texts);
    form.turn = form.section.IsEmpty() ? 0.0 : number("Turn");
    form.isRound = number("Round") != 0.0;
    form.steps = static_cast<int>(std::clamp(number("Steps"), 0.0, 200.0));
    if (form.height <= 0.0) {
        return std::nullopt;
    }
    if (const auto line = texts.find("Line"); line != texts.end()) {
        const auto points = PointsFrom(line->second);
        if (!points || points->size() < 2 || points->size() > 200 || (form.width <= 0.0 && form.frame <= 0.0)) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i + 1 < points->size(); ++i) {
            if (std::hypot((*points)[i + 1].x - (*points)[i].x, (*points)[i + 1].y - (*points)[i].y, (*points)[i + 1].z - (*points)[i].z) < 1e-6) {
                return std::nullopt;
            }
        }
        form.line = *points;
        return form;
    }
    const auto outline = texts.find("Outline");
    if (outline == texts.end()) {
        return std::nullopt;
    }
    std::istringstream in(outline->second);
    for (std::string text; std::getline(in, text, ';');) {
        const auto points = PointsFrom(text);
        if (!points) {
            return std::nullopt;
        }
        form.outline.push_back(*points);
    }
    if (const auto slopes = texts.find("Slopes"); slopes != texts.end()) {
        const auto values = NumbersFrom(slopes->second);
        if (!values || form.outline.empty() || values->size() != form.outline.front().size()) {
            return std::nullopt;
        }
        form.slopes = *values;
    }
    return ProblemOf(form.outline).empty() ? std::optional(form) : std::nullopt;
}

} // namespace spark3d::bim
