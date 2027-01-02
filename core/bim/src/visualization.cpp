#include "spark3d/bim/visualization.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace spark3d::bim {

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;
constexpr double kRadToDeg = 180.0 / std::numbers::pi;

std::string ToLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

double Cross2D(const Point2D& o, const Point2D& a, const Point2D& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

std::vector<Point2D> ConvexHull2D(std::vector<Point2D> pts) {
    if (pts.size() <= 2) return pts;
    std::sort(pts.begin(), pts.end(), [](const Point2D& a, const Point2D& b) {
        if (std::abs(a.x - b.x) > 1e-9) return a.x < b.x;
        return a.y < b.y;
    });
    // Deduplicate near-identical points
    std::vector<Point2D> uniq;
    for (const auto& p : pts) {
        if (uniq.empty() || std::hypot(p.x - uniq.back().x, p.y - uniq.back().y) > 1e-6) {
            uniq.push_back(p);
        }
    }
    if (uniq.size() <= 2) return uniq;

    std::vector<Point2D> lower;
    for (const auto& p : uniq) {
        while (lower.size() >= 2 && Cross2D(lower[lower.size() - 2], lower.back(), p) <= 1e-9) {
            lower.pop_back();
        }
        lower.push_back(p);
    }
    std::vector<Point2D> upper;
    for (auto it = uniq.rbegin(); it != uniq.rend(); ++it) {
        while (upper.size() >= 2 && Cross2D(upper[upper.size() - 2], upper.back(), *it) <= 1e-9) {
            upper.pop_back();
        }
        upper.push_back(*it);
    }
    lower.pop_back();
    upper.pop_back();
    lower.insert(lower.end(), upper.begin(), upper.end());
    return lower;
}

double PolygonArea2D(const std::vector<Point2D>& poly) {
    if (poly.size() < 3) return 0.0;
    double sum = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const auto& a = poly[i];
        const auto& b = poly[(i + 1) % poly.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return 0.5 * std::abs(sum);
}

std::string EscapeXmlSimple(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:   out += c; break;
        }
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// SolarStudyAnalyzer
// ---------------------------------------------------------------------------

SolarPosition SolarStudyAnalyzer::ComputeSolarPosition(
    double latitudeDeg,
    int dayOfYear,
    double solarHour,
    double northOffsetDeg) {
    SolarPosition sp;
    sp.latitudeDeg = std::clamp(latitudeDeg, -89.9, 89.9);
    sp.dayOfYear = std::clamp(dayOfYear, 1, 366);
    sp.solarHour = solarHour;

    // Cooper/NOAA declination approximation
    sp.declinationDeg = 23.44 * std::sin((2.0 * std::numbers::pi / 365.0) * (sp.dayOfYear - 81));
    // Solar hour angle: negative in morning (East), positive in afternoon (West)
    sp.hourAngleDeg = (sp.solarHour - 12.0) * 15.0;

    const double latRad = sp.latitudeDeg * kDegToRad;
    const double decRad = sp.declinationDeg * kDegToRad;
    const double haRad = sp.hourAngleDeg * kDegToRad;

    const double sinAlt = std::clamp(
        std::sin(latRad) * std::sin(decRad) +
        std::cos(latRad) * std::cos(decRad) * std::cos(haRad),
        -1.0, 1.0);
    const double altRad = std::asin(sinAlt);
    sp.altitudeDeg = altRad * kRadToDeg;
    sp.isDaylight = sp.altitudeDeg > 0.5;

    const double cosAlt = std::max(1e-6, std::cos(altRad));
    const double cosAz = std::clamp(
        (std::sin(decRad) - std::sin(latRad) * sinAlt) / (std::cos(latRad) * cosAlt),
        -1.0, 1.0);
    double azDeg = std::acos(cosAz) * kRadToDeg;
    if (sp.hourAngleDeg > 0.0) {
        azDeg = 360.0 - azDeg;
    }
    azDeg = std::fmod(azDeg + northOffsetDeg + 360.0, 360.0);
    sp.azimuthDeg = azDeg;

    // Convert azimuth (0=N=+Y, 90=E=+X) and altitude to unit direction pointing toward sun
    const double azRad = azDeg * kDegToRad;
    sp.sunDirection = {
        std::cos(altRad) * std::sin(azRad),
        std::cos(altRad) * std::cos(azRad),
        std::sin(altRad),
    };
    return sp;
}

ShadowPolygon SolarStudyAnalyzer::ProjectElementShadow(
    const IfcElement& element,
    const SolarPosition& solar,
    double groundZ) {
    ShadowPolygon poly;
    poly.elementGlobalId = element.globalId;
    if (!solar.isDaylight || solar.sunDirection.z <= 1e-4) {
        return poly;
    }
    if (element.bounds.max.z <= groundZ + 1e-6) {
        return poly;
    }

    const std::array<double, 2> xs{element.bounds.min.x, element.bounds.max.x};
    const std::array<double, 2> ys{element.bounds.min.y, element.bounds.max.y};
    const std::array<double, 2> zs{std::max(groundZ, element.bounds.min.z), element.bounds.max.z};

    std::vector<Point2D> projected;
    projected.reserve(8);
    for (double x : xs) {
        for (double y : ys) {
            for (double z : zs) {
                const double t = (z - groundZ) / solar.sunDirection.z;
                projected.push_back({
                    x - t * solar.sunDirection.x,
                    y - t * solar.sunDirection.y,
                });
            }
        }
    }

    poly.vertices = ConvexHull2D(std::move(projected));
    poly.areaM2 = PolygonArea2D(poly.vertices);
    return poly;
}

std::vector<ShadowPolygon> SolarStudyAnalyzer::ComputeDocumentShadows(
    const IfcDocument& doc,
    const SolarPosition& solar,
    double groundZ) {
    std::vector<ShadowPolygon> out;
    if (!solar.isDaylight) return out;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        auto sh = ProjectElementShadow(el, solar, groundZ);
        if (sh.vertices.size() >= 3 && sh.areaM2 > 1e-3) {
            out.push_back(std::move(sh));
        }
    }
    return out;
}

std::vector<DailyShadowSample> SolarStudyAnalyzer::ComputeDailyStudy(
    const IfcDocument& doc,
    double latitudeDeg,
    int dayOfYear,
    double startHour,
    double endHour,
    double stepHours,
    double northOffsetDeg,
    double groundZ) {
    std::vector<DailyShadowSample> samples;
    const double step = std::max(0.25, stepHours);
    for (double h = startHour; h <= endHour + 1e-6; h += step) {
        DailyShadowSample s;
        s.solarHour = h;
        s.solar = ComputeSolarPosition(latitudeDeg, dayOfYear, h, northOffsetDeg);
        if (s.solar.isDaylight) {
            s.shadowLengthMultiplier = 1.0 / std::tan(s.solar.altitudeDeg * kDegToRad);
            const auto polys = ComputeDocumentShadows(doc, s.solar, groundZ);
            s.shadowPolygonCount = polys.size();
            for (const auto& p : polys) {
                s.totalGroundShadowAreaM2 += p.areaM2;
            }
        }
        samples.push_back(std::move(s));
    }
    return samples;
}

namespace {

void DrawCompass(int canvasWidthPx, std::ostringstream& out, const SolarPosition& solar) {
    // Solar compass indicator (top-right)
    const double cx = canvasWidthPx - 76.0;
    const double cy = 76.0;
    const double cr = 34.0;
    out << "<g id=\"solar-compass\">\n";
    out << "<circle cx=\"" << cx << "\" cy=\"" << cy << "\" r=\"" << cr
        << "\" fill=\"#ffffff\" stroke=\"#334155\" stroke-width=\"1.2\"/>\n";
    out << "<text x=\"" << cx << "\" y=\"" << (cy - cr - 5.0)
        << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">N</text>\n";
    if (solar.isDaylight) {
        const double azRad = solar.azimuthDeg * kDegToRad;
        const double sx = cx + std::sin(azRad) * (cr - 4.0);
        const double sy = cy - std::cos(azRad) * (cr - 4.0);
        out << "<line x1=\"" << cx << "\" y1=\"" << cy << "\" x2=\"" << sx << "\" y2=\"" << sy
            << "\" stroke=\"#d97706\" stroke-width=\"2.0\"/>\n";
        out << "<circle cx=\"" << sx << "\" cy=\"" << sy << "\" r=\"5.5\" fill=\"#f59e0b\" stroke=\"#b45309\" stroke-width=\"1.0\"/>\n";
    }
    out << "</g>\n";
}

} // namespace

Result<std::string> SolarStudyAnalyzer::GenerateShadowStudySvg(
    const IfcDocument& doc,
    const SolarPosition& solar,
    int canvasWidthPx,
    int canvasHeightPx,
    double groundZ) {
    if (doc.Elements().empty()) {
        return Result<std::string>::Failure("Cannot generate shadow study: document has no elements.");
    }

    const auto shadows = ComputeDocumentShadows(doc, solar, groundZ);

    double minX = 0.0;
    double maxX = 12.0;
    double minY = 0.0;
    double maxY = 12.0;
    bool any = false;
    auto expand = [&](double x, double y) {
        if (!any) {
            minX = maxX = x;
            minY = maxY = y;
            any = true;
        } else {
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    };
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        expand(el.bounds.min.x, el.bounds.min.y);
        expand(el.bounds.max.x, el.bounds.max.y);
    }
    for (const auto& sh : shadows) {
        for (const auto& pt : sh.vertices) {
            expand(pt.x, pt.y);
        }
    }

    const double padM = 2.0;
    minX -= padM; maxX += padM;
    minY -= padM; maxY += padM;
    const double spanX = std::max(1.0, maxX - minX);
    const double spanY = std::max(1.0, maxY - minY);
    const double margin = 72.0;
    const double scale = std::min(
        (canvasWidthPx - 2.0 * margin) / spanX,
        (canvasHeightPx - 2.0 * margin - 40.0) / spanY);
    const double offX = (canvasWidthPx - spanX * scale) * 0.5;
    const double offY = margin + 20.0 + (canvasHeightPx - 2.0 * margin - 40.0 - spanY * scale) * 0.5;
    auto mx = [&](double x) { return offX + (x - minX) * scale; };
    auto my = [&](double y) { return offY + (maxY - y) * scale; };

    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << canvasWidthPx
        << "\" height=\"" << canvasHeightPx << "\" viewBox=\"0 0 "
        << canvasWidthPx << " " << canvasHeightPx << "\">\n";
    out << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n";
    out << "<text x=\"28\" y=\"36\" font-family=\"sans-serif\" font-size=\"18\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSimple(doc.ProjectName()) << " — Solar Shadow Study</text>\n";
    out << "<text x=\"28\" y=\"56\" font-family=\"sans-serif\" font-size=\"12\" fill=\"#475569\">"
        << "Lat " << solar.latitudeDeg << "&#176; | Day " << solar.dayOfYear
        << " | Hour " << solar.solarHour << " | Alt " << solar.altitudeDeg
        << "&#176; | Az " << solar.azimuthDeg << "&#176;</text>\n";

    // Ground shadows layer
    out << "<g id=\"ground-shadows\">\n";
    for (const auto& sh : shadows) {
        out << "<polygon points=\"";
        for (std::size_t i = 0; i < sh.vertices.size(); ++i) {
            if (i > 0) out << " ";
            out << mx(sh.vertices[i].x) << "," << my(sh.vertices[i].y);
        }
        out << "\" fill=\"#0f172a\" fill-opacity=\"0.20\" stroke=\"none\"/>\n";
    }
    out << "</g>\n";

    // Building footprint layer
    out << "<g id=\"building-footprint\">\n";
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const double x = mx(el.bounds.min.x);
        const double y = my(el.bounds.max.y);
        const double w = std::max(1.5, el.bounds.SizeX() * scale);
        const double h = std::max(1.5, el.bounds.SizeY() * scale);
        out << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"#e2e8f0\" stroke=\"#1e293b\" stroke-width=\"1.0\"/>\n";
    }
    out << "</g>\n";

    DrawCompass(canvasWidthPx, out, solar);

    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

// ---------------------------------------------------------------------------
// MaterialPresetLibrary
// ---------------------------------------------------------------------------

std::vector<PbrMaterialPreset> MaterialPresetLibrary::AllPresets() {
    return {
        {"concrete", "Cast-in-Place Concrete", {0.72f, 0.72f, 0.70f}, 0.0f, 0.85f, 1.0f, 0.20f, 0.76f, 0.12f, 10.0f, {0.0f, 0.0f, 0.0f}},
        {"steel", "Structural Steel", {0.52f, 0.56f, 0.62f}, 0.90f, 0.32f, 1.0f, 0.15f, 0.62f, 0.70f, 48.0f, {0.0f, 0.0f, 0.0f}},
        {"aluminum", "Anodized Aluminum", {0.78f, 0.80f, 0.83f}, 0.88f, 0.28f, 1.0f, 0.16f, 0.66f, 0.75f, 56.0f, {0.0f, 0.0f, 0.0f}},
        {"glass", "Architectural Glazing", {0.62f, 0.82f, 0.94f}, 0.05f, 0.06f, 0.36f, 0.18f, 0.50f, 0.92f, 96.0f, {0.0f, 0.0f, 0.0f}},
        {"masonry", "Brick Masonry", {0.66f, 0.34f, 0.24f}, 0.0f, 0.88f, 1.0f, 0.20f, 0.78f, 0.08f, 8.0f, {0.0f, 0.0f, 0.0f}},
        {"wood", "Architectural Timber", {0.62f, 0.44f, 0.26f}, 0.0f, 0.68f, 1.0f, 0.20f, 0.78f, 0.18f, 14.0f, {0.0f, 0.0f, 0.0f}},
        {"gypsum", "Gypsum Drywall", {0.92f, 0.91f, 0.89f}, 0.0f, 0.90f, 1.0f, 0.24f, 0.76f, 0.06f, 6.0f, {0.0f, 0.0f, 0.0f}},
        {"insulation", "Thermal Insulation", {0.95f, 0.85f, 0.42f}, 0.0f, 0.95f, 1.0f, 0.22f, 0.78f, 0.05f, 4.0f, {0.0f, 0.0f, 0.0f}},
        {"copper", "Copper Pipe", {0.78f, 0.45f, 0.28f}, 0.95f, 0.26f, 1.0f, 0.16f, 0.64f, 0.80f, 60.0f, {0.0f, 0.0f, 0.0f}},
        {"duct", "Galvanized HVAC Duct", {0.66f, 0.72f, 0.76f}, 0.82f, 0.38f, 1.0f, 0.18f, 0.68f, 0.58f, 36.0f, {0.0f, 0.0f, 0.0f}},
        {"roof", "Roofing Membrane", {0.32f, 0.34f, 0.36f}, 0.0f, 0.92f, 1.0f, 0.18f, 0.75f, 0.08f, 6.0f, {0.0f, 0.0f, 0.0f}},
        {"default", "Default BIM Material", {0.78f, 0.80f, 0.82f}, 0.0f, 0.65f, 1.0f, 0.20f, 0.76f, 0.20f, 16.0f, {0.0f, 0.0f, 0.0f}},
    };
}

PbrMaterialPreset MaterialPresetLibrary::Lookup(std::string_view materialName) {
    const std::string lower = ToLower(materialName);
    const auto all = AllPresets();
    auto byId = [&](std::string_view id) -> PbrMaterialPreset {
        for (const auto& p : all) {
            if (p.id == id) return p;
        }
        return all.back();
    };

    if (lower.find("glass") != std::string::npos || lower.find("glaz") != std::string::npos) return byId("glass");
    if (lower.find("conc") != std::string::npos || lower.find("cmu") != std::string::npos) return byId("concrete");
    if (lower.find("steel") != std::string::npos || lower.find("iron") != std::string::npos) return byId("steel");
    if (lower.find("alum") != std::string::npos) return byId("aluminum");
    if (lower.find("brick") != std::string::npos || lower.find("mason") != std::string::npos) return byId("masonry");
    if (lower.find("wood") != std::string::npos || lower.find("timber") != std::string::npos ||
        lower.find("oak") != std::string::npos || lower.find("ply") != std::string::npos) return byId("wood");
    if (lower.find("gyps") != std::string::npos || lower.find("drywall") != std::string::npos) return byId("gypsum");
    if (lower.find("insul") != std::string::npos || lower.find("foam") != std::string::npos) return byId("insulation");
    if (lower.find("copper") != std::string::npos) return byId("copper");
    if (lower.find("duct") != std::string::npos || lower.find("galv") != std::string::npos) return byId("duct");
    if (lower.find("roof") != std::string::npos || lower.find("asphalt") != std::string::npos ||
        lower.find("epdm") != std::string::npos) return byId("roof");
    return byId("default");
}

// ---------------------------------------------------------------------------
// SectionCapGenerator
// ---------------------------------------------------------------------------

RenderMeshNode SectionCapMesh::ToRenderMeshNode() const {
    RenderMeshNode node;
    node.globalId = std::string("SECTION_CAP_") + cutAxis;
    node.name = std::string("Section Cap ") + cutAxis;
    node.type = IfcElementType::Generic;
    node.discipline = IfcDiscipline::Architecture;
    node.color = {0.18f, 0.22f, 0.28f, 1.0f};
    node.vertices.reserve(quads.size() * 4);
    node.indices.reserve(quads.size() * 6);
    for (const auto& q : quads) {
        const auto base = static_cast<std::uint32_t>(node.vertices.size());
        for (const auto& v : q.vertices) {
            node.vertices.push_back(v);
        }
        for (std::uint32_t idx : q.indices) {
            node.indices.push_back(base + idx);
        }
    }
    return node;
}

SectionCapMesh SectionCapGenerator::BuildCapMesh(
    const IfcDocument& doc,
    char cutAxis,
    double cutPositionM,
    bool positiveNormal) {
    const char axis = static_cast<char>(std::toupper(static_cast<unsigned char>(cutAxis)));
    SectionCapMesh mesh;
    mesh.cutAxis = (axis == 'X' || axis == 'Y' || axis == 'Z') ? axis : 'Z';
    mesh.cutPositionM = cutPositionM;
    const double sgn = positiveNormal ? 1.0 : -1.0;

    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const auto& b = el.bounds;

        bool hits = false;
        SectionCapQuad q;
        q.elementGlobalId = el.globalId;
        q.materialName = el.materialName;

        if (mesh.cutAxis == 'Z' && cutPositionM > b.min.z && cutPositionM < b.max.z) {
            hits = true;
            q.normal = {0.0, 0.0, sgn};
            q.areaM2 = b.SizeX() * b.SizeY();
            if (positiveNormal) {
                q.vertices = {{
                    {{b.min.x, b.min.y, cutPositionM}, q.normal},
                    {{b.max.x, b.min.y, cutPositionM}, q.normal},
                    {{b.max.x, b.max.y, cutPositionM}, q.normal},
                    {{b.min.x, b.max.y, cutPositionM}, q.normal},
                }};
            } else {
                q.vertices = {{
                    {{b.min.x, b.max.y, cutPositionM}, q.normal},
                    {{b.max.x, b.max.y, cutPositionM}, q.normal},
                    {{b.max.x, b.min.y, cutPositionM}, q.normal},
                    {{b.min.x, b.min.y, cutPositionM}, q.normal},
                }};
            }
        } else if (mesh.cutAxis == 'X' && cutPositionM > b.min.x && cutPositionM < b.max.x) {
            hits = true;
            q.normal = {sgn, 0.0, 0.0};
            q.areaM2 = b.SizeY() * b.SizeZ();
            if (positiveNormal) {
                q.vertices = {{
                    {{cutPositionM, b.min.y, b.min.z}, q.normal},
                    {{cutPositionM, b.max.y, b.min.z}, q.normal},
                    {{cutPositionM, b.max.y, b.max.z}, q.normal},
                    {{cutPositionM, b.min.y, b.max.z}, q.normal},
                }};
            } else {
                q.vertices = {{
                    {{cutPositionM, b.min.y, b.max.z}, q.normal},
                    {{cutPositionM, b.max.y, b.max.z}, q.normal},
                    {{cutPositionM, b.max.y, b.min.z}, q.normal},
                    {{cutPositionM, b.min.y, b.min.z}, q.normal},
                }};
            }
        } else if (mesh.cutAxis == 'Y' && cutPositionM > b.min.y && cutPositionM < b.max.y) {
            hits = true;
            q.normal = {0.0, sgn, 0.0};
            q.areaM2 = b.SizeX() * b.SizeZ();
            if (positiveNormal) {
                q.vertices = {{
                    {{b.max.x, cutPositionM, b.min.z}, q.normal},
                    {{b.min.x, cutPositionM, b.min.z}, q.normal},
                    {{b.min.x, cutPositionM, b.max.z}, q.normal},
                    {{b.max.x, cutPositionM, b.max.z}, q.normal},
                }};
            } else {
                q.vertices = {{
                    {{b.min.x, cutPositionM, b.min.z}, q.normal},
                    {{b.max.x, cutPositionM, b.min.z}, q.normal},
                    {{b.max.x, cutPositionM, b.max.z}, q.normal},
                    {{b.min.x, cutPositionM, b.max.z}, q.normal},
                }};
            }
        }

        if (hits && q.areaM2 > 1e-6) {
            mesh.totalCutAreaM2 += q.areaM2;
            mesh.quads.push_back(std::move(q));
        }
    }
    return mesh;
}

} // namespace spark3d::bim
