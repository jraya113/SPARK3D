#include "spark3d/bim/part_form.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <cmath>
#include <sstream>
#include <utility>

namespace spark3d::bim {

namespace {

std::string PointsText(const std::vector<Vec3>& points) {
    std::string out;
    for (const auto& p : points) {
        for (const double value : {p.x, p.y, p.z}) {
            out += (out.empty() ? "" : " ") + NumberText(std::round(value * 1e9) / 1e9);
        }
    }
    return out;
}

/// Nothing when it is not a list of points
std::optional<std::vector<Vec3>> PointsFrom(const std::string& text) {
    std::vector<double> values;
    const char* at = text.data();
    const char* const end = at + text.size();
    for (; at != end; at += *at == ' ' ? 1 : 0) {
        if (*at == ' ') {
            continue;
        }
        double value = 0.0;
        const char* const next = ReadNumber(at, end, value);
        if (!next || next == at || !std::isfinite(value) || std::abs(value) > 1e7) {
            return std::nullopt;
        }
        values.push_back(value);
        at = next;
        if (at == end) {
            break;
        }
    }
    if (values.empty() || values.size() % 3 != 0) {
        return std::nullopt;
    }
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < values.size(); i += 3) {
        out.push_back({values[i], values[i + 1], values[i + 2]});
    }
    return out;
}

} // namespace

std::map<std::string, std::string> TextOf(const PartForm& form) {
    std::map<std::string, std::string> out{{"Height", NumberText(form.height)}};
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
        return ok && std::isfinite(value) ? value : 0.0;
    };
    PartForm form;
    form.width = number("Width");
    form.height = number("Height");
    if (form.height <= 0.0) {
        return std::nullopt;
    }
    if (const auto line = texts.find("Line"); line != texts.end()) {
        const auto points = PointsFrom(line->second);
        if (!points || points->size() != 2 || form.width <= 0.0 ||
            std::hypot((*points)[1].x - (*points)[0].x, (*points)[1].y - (*points)[0].y, (*points)[1].z - (*points)[0].z) < 1e-6) {
            return std::nullopt;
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
    return ProblemOf(form.outline).empty() ? std::optional(form) : std::nullopt;
}

} // namespace spark3d::bim
