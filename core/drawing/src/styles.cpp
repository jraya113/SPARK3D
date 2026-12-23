#include "spark3d/drawing/styles.hpp"

#include <algorithm>

namespace spark3d::drawing {

const PenStyle& StyleOf(Pen pen) {
    static const std::array<PenStyle, kPens.size()> kStyles{
        PenStyle{"VISIBLE", 0.5, {}},
        PenStyle{"TANGENT", 0.25, {}},
        PenStyle{"HIDDEN", 0.25, {3.0, 1.5}},
        PenStyle{"CENTER", 0.18, {8.0, 1.5, 1.0, 1.5}},
        PenStyle{"THIN", 0.18, {}},
        PenStyle{"CUT", 0.7, {}},
        PenStyle{"FRAME", 0.5, {}},
        PenStyle{"PHANTOM", 0.25, {12.0, 1.5, 1.0, 1.5, 1.0, 1.5}},
        PenStyle{"TEXT", 0.18, {}},
    };
    return kStyles[static_cast<std::size_t>(pen)];
}

namespace {

template <typename Style>
const Style& Find(const std::vector<Style>& styles, int id) {
    const auto it = std::find_if(styles.begin(), styles.end(), [id](const Style& each) { return each.id == id; });
    return it == styles.end() ? styles.front() : *it;
}

std::vector<double> PatternOf(LinePattern pattern, Pen pen) {
    switch (pattern) {
    case LinePattern::Usual: return StyleOf(pen).pattern;
    case LinePattern::Solid: return {};
    case LinePattern::Dashed: return StyleOf(Pen::Hidden).pattern;
    case LinePattern::Dotted: return {0.5, 1.0};
    case LinePattern::Center: return StyleOf(Pen::Center).pattern;
    case LinePattern::Phantom: return StyleOf(Pen::Phantom).pattern;
    }
    return {};
}

} // namespace

const DimensionStyle& DimensionStyleOf(const Styles& styles, int id) { return Find(styles.dimensions, id); }
const TextStyle& TextStyleOf(const Styles& styles, int id) { return Find(styles.texts, id); }

const Layer* FindLayer(const Styles& styles, int id) {
    const auto it = std::find_if(styles.layers.begin(), styles.layers.end(), [id](const Layer& each) { return each.id == id; });
    return it == styles.layers.end() ? nullptr : &*it;
}

int NextStyleId(const Styles& styles) {
    int most = 0;
    const auto look = [&most](const auto& all) {
        for (const auto& each : all) {
            most = std::max(most, each.id);
        }
    };
    look(styles.dimensions);
    look(styles.texts);
    look(styles.layers);
    return most + 1;
}

std::string FreeStyleName(const std::vector<std::string>& taken, const std::string& wanted) {
    std::string name = wanted;
    for (int number = 2; std::find(taken.begin(), taken.end(), name) != taken.end(); ++number) {
        name = wanted + " " + std::to_string(number);
    }
    return name;
}

LineLook LookOf(const Styles& styles, Pen pen, int layer) {
    LineLook out{StyleOf(pen).width, StyleOf(pen).pattern, std::nullopt, true};
    const auto apply = [&](const LayerLook& look) {
        out.width = look.width > 0.0 ? look.width : out.width;
        out.pattern = look.pattern == LinePattern::Usual ? out.pattern : PatternOf(look.pattern, pen);
        out.color = look.color ? look.color : out.color;
        out.isShown = out.isShown && look.isShown;
    };
    if (const Layer* own = FindLayer(styles, layer)) { // It takes the place of the usual layer.
        apply(own->look);
    } else if (const auto it = styles.pens.find(pen); it != styles.pens.end()) {
        apply(it->second);
    }
    return out;
}

} // namespace spark3d::drawing
