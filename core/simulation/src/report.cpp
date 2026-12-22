#include "spark3d/simulation/report.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::simulation {

namespace {

std::string Escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

/// Plain tables and few styles, because the PDF is made from the same text.
class Page {
public:
    void Heading(const std::string& text) { html += "<h2>" + Escaped(text) + "</h2>\n"; }
    void Text(const std::string& text) { html += "<p>" + Escaped(text) + "</p>\n"; }
    void Table(const std::vector<std::vector<std::string>>& rows, bool header) {
        html += "<table border=\"1\" cellspacing=\"0\" cellpadding=\"5\" width=\"100%\">\n";
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const std::string tag = header && r == 0 ? "th" : "td";
            html += "<tr>";
            for (const auto& cell : rows[r]) {
                html += "<" + tag + " align=\"left\">" + Escaped(cell) + "</" + tag + ">";
            }
            html += "</tr>\n";
        }
        html += "</table>\n";
    }

    std::string html;
};

std::string WithUnit(double value, const char* unit) {
    const std::string text = NumberText(value);
    return *unit == '\0' ? text : text + " " + unit;
}

void AddMaterial(Page& page, const Study& study) {
    const auto& m = study.material;
    page.Heading("Material");
    std::vector<std::vector<std::string>> rows{{"Name", m.name}};
    const auto add = [&rows](const char* name, double value, const char* unit) {
        if (value != 0.0) {
            rows.push_back({name, WithUnit(value, unit)});
        }
    };
    if (study.kind != StudyKind::Heat) {
        add("Stiffness (Young's modulus)", m.youngMPa, "MPa");
        add("Poisson's ratio", m.poisson, "");
        add("Strength (yield)", m.yieldMPa, "MPa");
    }
    add("Density", m.densityKgM3, "kg/m\u00B3");
    if (study.kind != StudyKind::Vibration && study.kind != StudyKind::Buckling) {
        add("Thermal conductivity", m.conductivityWmK, "W/(m K)");
        add("Thermal expansion", m.expansionPerK, "1/K");
    }
    page.Table(rows, false);
}

void AddSetup(Page& page, const Study& study) {
    std::vector<std::vector<std::string>> supports{{"Support", "Kind", "Details"}};
    for (const auto& s : study.supports) {
        if (Accepts(study.kind, s.kind)) {
            supports.push_back({s.name, TitleOf(s.kind), Describe(s)});
        }
    }
    if (supports.size() > 1) {
        page.Heading("Supports");
        page.Table(supports, true);
    }
    std::vector<std::vector<std::string>> loads{{"Load", "Kind", "Details"}};
    for (const auto& l : study.loads) {
        if (Accepts(study.kind, l.kind)) {
            loads.push_back({l.name, TitleOf(l.kind), Describe(l)});
        }
    }
    if (loads.size() > 1) {
        page.Heading("Loads");
        page.Table(loads, true);
    }
}

void AddResults(Page& page, const StudyResult& result) {
    const auto& study = result.study;
    page.Heading("Results");
    if (study.kind == StudyKind::Vibration || study.kind == StudyKind::Buckling) {
        const bool vibration = study.kind == StudyKind::Vibration;
        std::vector<std::vector<std::string>> rows{{"Shape", vibration ? "Natural frequency" : "Load factor"}};
        for (std::size_t i = 0; i < result.steps.size(); ++i) {
            rows.push_back({std::to_string(i + 1), WithUnit(result.steps[i].value, vibration ? "Hz" : "")});
        }
        page.Table(rows, true);
        page.Text(vibration ? "The part can start to shake strongly when something moves it at one of these frequencies."
                            : "The part buckles when all loads grow by the smallest factor. Below 1, it buckles under the "
                              "loads of this study.");
        return;
    }
    std::vector<std::vector<std::string>> rows{{"Result", "Lowest", "Highest"}};
    for (const auto q : QuantitiesOf(result, 0)) {
        const auto range = RangeOf(ValuesOf(result, 0, q));
        const bool capped = q == Quantity::Safety && range.high.value >= kMaxSafety;
        rows.push_back({TitleOf(q), WithUnit(range.low.value, UnitOf(q)),
                        (capped ? "more than " : "") + WithUnit(range.high.value, UnitOf(q))});
    }
    page.Table(rows, true);
}

void AddReactions(Page& page, const StudyResult& result) {
    if (result.reactions.empty()) {
        return;
    }
    page.Heading("Forces at the supports");
    std::vector<std::vector<std::string>> rows{{"Support", "X", "Y", "Z", "Total"}};
    // Tiny numbers that only come from rounding would look like results.
    double largest = 0.0;
    for (const auto& r : result.reactions) {
        largest = std::max(largest, Length(r.force));
    }
    const auto newton = [largest](double v) { return WithUnit(std::abs(v) < 1.0e-5 * largest ? 0.0 : v, "N"); };
    for (const auto& r : result.reactions) {
        const auto it = std::find_if(result.study.supports.begin(), result.study.supports.end(),
                                     [&r](const Support& s) { return s.id == r.supportId; });
        rows.push_back({it == result.study.supports.end() ? "" : it->name, newton(r.force.x), newton(r.force.y),
                        newton(r.force.z), newton(Length(r.force))});
    }
    page.Table(rows, true);
}

} // namespace

std::string WriteReport(const StudyResult& result, const std::vector<ReportPicture>& pictures) {
    const auto& study = result.study;
    Page page;
    page.html = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>" + Escaped(study.name) +
                "</title>\n<style>body{font-family:sans-serif;max-width:50em;margin:2em auto;padding:0 1em;color:#222}"
                "table{border-collapse:collapse}th{background:#eee}img{width:100%;max-width:640px}</style></head><body>\n";
    page.html += "<h1>" + Escaped(study.name) + "</h1>\n";
    page.Text(std::string(TitleOf(study.kind)) + " study of a body with " + WithUnit(result.massKg, "kg") + ", solved with " +
              std::to_string(result.mesh.elements.size()) + " elements and " + std::to_string(result.mesh.nodes.size()) +
              " nodes.");
    for (const auto& warning : result.warnings) {
        page.html += "<p><b>Warning:</b> " + Escaped(warning) + ".</p>\n";
    }
    AddResults(page, result);
    for (const auto& picture : pictures) {
        page.html += "<p><b>" + Escaped(picture.title) + "</b></p>\n<p><img width=\"520\" alt=\"" + Escaped(picture.title) +
                     "\" src=\"data:image/png;base64," + picture.pngBase64 + "\"></p>\n";
    }
    AddReactions(page, result);
    AddMaterial(page, study);
    AddSetup(page, study);
    page.Text("Made with SPARK3D and CalculiX. A simulation is only as good as its loads, supports and material. Check "
              "important parts by hand or with a test.");
    page.html += "</body></html>\n";
    return page.html;
}

} // namespace spark3d::simulation
