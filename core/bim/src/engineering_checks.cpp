#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

namespace {

std::string CsvEscape(std::string_view s) {
    if (s.find_first_of(",\"\n\r") == std::string_view::npos) {
        return std::string(s);
    }
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += '"';
    return out;
}

double ParseDoubleOr(const std::map<std::string, std::string>& props, const std::string& key, double fallback) {
    const auto it = props.find(key);
    if (it == props.end()) return fallback;
    try {
        return std::stod(it->second);
    } catch (...) {
        return fallback;
    }
}

} // namespace

std::string BimEngineeringTools::ExportQtoScheduleCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "Entity,Level,Material,Count,TotalVolume_m3,TotalFootprint_m2\n";
    for (const auto& r : doc.BuildSchedule()) {
        out << CsvEscape(ToIfcEntityName(r.type)) << ','
            << CsvEscape(r.levelName) << ','
            << CsvEscape(r.materialName) << ','
            << r.count << ','
            << r.totalVolumeM3 << ','
            << r.totalFootprintM2 << '\n';
    }
    return out.str();
}

std::string BimEngineeringTools::ExportDoorWindowScheduleCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "GlobalId,Entity,Name,Level,HostWall,Material,Width_m,Height_m\n";
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Door && el.type != IfcElementType::Window) continue;
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const double width = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        out << CsvEscape(el.globalId) << ','
            << CsvEscape(ToIfcEntityName(el.type)) << ','
            << CsvEscape(el.name) << ','
            << CsvEscape(lvl ? lvl->name : "Unassigned") << ','
            << CsvEscape(el.hostGlobalId) << ','
            << CsvEscape(el.materialName) << ','
            << width << ','
            << el.bounds.SizeZ() << '\n';
    }
    return out.str();
}

std::string BimEngineeringTools::ExportRoomAreaScheduleCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "GlobalId,Name,Level,Area_m2,Height_m,Volume_m3,Occupancy\n";
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) continue;
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const double area = el.bounds.SizeX() * el.bounds.SizeY();
        const auto occIt = el.properties.find("Occupancy");
        out << CsvEscape(el.globalId) << ','
            << CsvEscape(el.name) << ','
            << CsvEscape(lvl ? lvl->name : "Unassigned") << ','
            << area << ','
            << el.bounds.SizeZ() << ','
            << SolidVolume(el) << ','
            << CsvEscape(occIt != el.properties.end() ? occIt->second : "") << '\n';
    }
    return out.str();
}

std::string BimEngineeringTools::ExportStructuralMemberScheduleCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "GlobalId,Entity,Name,Level,Material,Length_m,Volume_m3\n";
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Column && el.type != IfcElementType::Beam &&
            el.type != IfcElementType::Footing) {
            continue;
        }
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const double length = std::max({el.bounds.SizeX(), el.bounds.SizeY(), el.bounds.SizeZ()});
        out << CsvEscape(el.globalId) << ','
            << CsvEscape(ToIfcEntityName(el.type)) << ','
            << CsvEscape(el.name) << ','
            << CsvEscape(lvl ? lvl->name : "Unassigned") << ','
            << CsvEscape(el.materialName) << ','
            << length << ','
            << SolidVolume(el) << '\n';
    }
    return out.str();
}

std::vector<BeamCheckResult> BimEngineeringTools::CheckBeams(
    const IfcDocument& doc,
    double uniformLoadNPerM,
    double youngModulusPa,
    double inertiaM4,
    double sectionModulusM3,
    double yieldStrengthMPa) {
    std::vector<BeamCheckResult> results;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Beam) continue;
        const double span = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        if (span <= 0.1 || youngModulusPa <= 0.0 || inertiaM4 <= 0.0 || sectionModulusM3 <= 0.0) {
            continue;
        }
        // Simply supported uniform load formulas:
        // delta_max = 5 * w * L^4 / (384 * E * I)
        // M_max     = w * L^2 / 8
        // sigma_max = M_max / S
        const double delta = (5.0 * uniformLoadNPerM * std::pow(span, 4)) /
                             (384.0 * youngModulusPa * inertiaM4);
        const double allowDelta = span / 360.0;
        const double moment = (uniformLoadNPerM * span * span) / 8.0;
        const double stressMPa = (moment / sectionModulusM3) * 1.0e-6;

        BeamCheckResult r;
        r.globalId = el.globalId;
        r.name = el.name;
        r.spanMeters = span;
        r.maxDeflectionMeters = delta;
        r.allowableDeflectionMeters = allowDelta;
        r.maxBendingStressMPa = stressMPa;
        r.yieldStrengthMPa = yieldStrengthMPa;
        r.deflectionPass = (delta <= allowDelta);
        r.stressPass = (stressMPa <= yieldStrengthMPa);
        r.overallPass = r.deflectionPass && r.stressPass;
        results.push_back(std::move(r));
    }
    return results;
}

std::vector<DuctSizingResult> BimEngineeringTools::CheckDuctVelocities(
    const IfcDocument& doc,
    double defaultAirflowCfm,
    double maxRecommendedFpm) {
    constexpr double kM2ToFt2 = 10.7639104;
    std::vector<DuctSizingResult> results;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Duct) continue;
        // Cross-section perpendicular to longest axis
        const double dx = el.bounds.SizeX();
        const double dy = el.bounds.SizeY();
        const double dz = el.bounds.SizeZ();
        const double width = (dx >= dy) ? dy : dx;
        const double areaM2 = std::max(1e-6, width * dz);
        const double areaFt2 = areaM2 * kM2ToFt2;
        const double cfm = ParseDoubleOr(el.properties, "AirflowCFM", defaultAirflowCfm);
        const double fpm = cfm / areaFt2;
        const double lengthM = std::max(dx, dy);
        const double dh = (2.0 * width * dz) / std::max(1e-6, width + dz); // Hydraulic diameter
        const double velMs = fpm * 0.00508;                                // FPM -> m/s
        const double rhoAir = 1.2;                                         // kg/m^3
        const double frictionF = 0.02;                                     // Galvanized duct approx
        const double dpPerM = frictionF * (1.0 / std::max(1e-4, dh)) * (0.5 * rhoAir * velMs * velMs);

        DuctSizingResult r;
        r.globalId = el.globalId;
        r.name = el.name;
        r.crossSectionAreaM2 = areaM2;
        r.airflowCfm = cfm;
        r.velocityFpm = fpm;
        r.maxRecommendedFpm = maxRecommendedFpm;
        r.hydraulicDiameterM = dh;
        r.frictionLossPaPerM = dpPerM;
        r.totalPressureDropPa = dpPerM * lengthM;
        r.velocityPass = (fpm <= maxRecommendedFpm);
        results.push_back(std::move(r));
    }
    return results;
}

std::vector<MepFitting> BimEngineeringTools::DetectMepFittings(
    const IfcDocument& doc,
    double toleranceM) {
    std::vector<MepFitting> fittings;
    const auto& els = doc.Elements();
    for (std::size_t i = 0; i < els.size(); ++i) {
        const auto& a = els[i];
        if (a.type != IfcElementType::Duct && a.type != IfcElementType::Pipe) continue;
        for (std::size_t j = i + 1; j < els.size(); ++j) {
            const auto& b = els[j];
            if (b.type != a.type) continue;
            if (!a.bounds.Intersects(b.bounds, toleranceM)) continue;
            const bool aAlongX = a.bounds.SizeX() >= a.bounds.SizeY();
            const bool bAlongX = b.bounds.SizeX() >= b.bounds.SizeY();
            const std::string kind = (aAlongX != bAlongX) ? "Elbow 90" : "Coupling / Reducer";
            const Vec3 junc{
                (std::max(a.bounds.min.x, b.bounds.min.x) + std::min(a.bounds.max.x, b.bounds.max.x)) * 0.5,
                (std::max(a.bounds.min.y, b.bounds.min.y) + std::min(a.bounds.max.y, b.bounds.max.y)) * 0.5,
                (std::max(a.bounds.min.z, b.bounds.min.z) + std::min(a.bounds.max.z, b.bounds.max.z)) * 0.5,
            };
            fittings.push_back({a.globalId, b.globalId, kind, junc});
        }
    }
    return fittings;
}

std::vector<ColumnFootingLoadResult> BimEngineeringTools::CheckColumnFootingLoads(
    const IfcDocument& doc,
    double slabGravityKPa,
    double allowableBearingKPa) {
    std::vector<const IfcElement*> cols;
    std::vector<const IfcElement*> ftgs;
    double totalSlabAreaM2 = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Column) cols.push_back(&el);
        else if (el.type == IfcElementType::Footing) ftgs.push_back(&el);
        else if (el.type == IfcElementType::Slab) {
            totalSlabAreaM2 += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    std::vector<ColumnFootingLoadResult> results;
    if (cols.empty() || ftgs.empty()) return results;
    const double tribAreaPerCol = totalSlabAreaM2 / static_cast<double>(cols.size());
    const double loadKN = tribAreaPerCol * slabGravityKPa;

    for (const auto* ftg : ftgs) {
        const auto fc = ftg->bounds.Center();
        std::string bestCol;
        double bestDist = 1e9;
        for (const auto* col : cols) {
            const auto cc = col->bounds.Center();
            const double d = std::hypot(cc.x - fc.x, cc.y - fc.y);
            if (d < bestDist) { bestDist = d; bestCol = col->globalId; }
        }
        const double area = std::max(1e-4, ftg->bounds.SizeX() * ftg->bounds.SizeY());
        const double allow = ParseDoubleOr(ftg->properties, "BearingPSF", 0.0) > 0.0
                                 ? ParseDoubleOr(ftg->properties, "BearingPSF", 3000.0) * 0.0478803
                                 : allowableBearingKPa;
        const double pressure = loadKN / area;
        ColumnFootingLoadResult r;
        r.footingGlobalId = ftg->globalId;
        r.columnGlobalId = bestCol;
        r.tributaryAreaM2 = tribAreaPerCol;
        r.factoredLoadKN = loadKN;
        r.footingAreaM2 = area;
        r.bearingPressureKPa = pressure;
        r.allowableBearingKPa = allow;
        r.recommendedSideM = std::sqrt(std::max(0.25, loadKN / std::max(1.0, allow)));
        r.bearingPass = (pressure <= allow);
        results.push_back(std::move(r));
    }
    return results;
}

EnvelopeMetrics BimEngineeringTools::ComputeEnvelopeMetrics(
    const IfcDocument& doc,
    double concreteUnitWeightKNPerM3) {
    EnvelopeMetrics m;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Wall) {
            const double len = std::max(el.bounds.SizeX(), el.bounds.SizeY());
            m.grossWallAreaM2 += std::max(0.0, len * el.bounds.SizeZ());
        } else if (el.type == IfcElementType::Window) {
            const double len = std::max(el.bounds.SizeX(), el.bounds.SizeY());
            m.grossWindowAreaM2 += std::max(0.0, len * el.bounds.SizeZ());
        } else if (el.type == IfcElementType::Slab) {
            m.slabDeadLoadKN += SolidVolume(el) * concreteUnitWeightKNPerM3;
        }
    }
    if (m.grossWallAreaM2 > 1e-6) {
        m.windowToWallRatioPct = (m.grossWindowAreaM2 / m.grossWallAreaM2) * 100.0;
    }
    m.ashraeWwrPass = (m.windowToWallRatioPct <= m.maxAllowedWwrPct);
    // Rough commercial cooling estimate: ~300 BTU/hr per m^2 slab area + solar gain factor from WWR
    double slabAreaM2 = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Slab) {
            slabAreaM2 += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    m.estCoolingLoadBtuHr = slabAreaM2 * 300.0 + m.grossWindowAreaM2 * 450.0;
    return m;
}

LateralLoadCheckResult BimEngineeringTools::CheckLateralBaseShear(
    const IfcDocument& doc,
    double seismicCs,
    double windPressureKPa) {
    LateralLoadCheckResult r;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9, maxZ = 0.0;
    double slabWeightKN = 0.0;
    for (const auto& el : doc.Elements()) {
        minX = std::min(minX, el.bounds.min.x);
        maxX = std::max(maxX, el.bounds.max.x);
        minY = std::min(minY, el.bounds.min.y);
        maxY = std::max(maxY, el.bounds.max.y);
        maxZ = std::max(maxZ, el.bounds.max.z);
        if (el.type == IfcElementType::Slab) {
            slabWeightKN += SolidVolume(el) * 24.0;
        } else if (el.type == IfcElementType::Wall) {
            ++r.shearWallCount;
        } else if (el.type == IfcElementType::Column) {
            ++r.columnCount;
        }
    }
    const double facadeWidth = (maxX > minX) ? std::max(maxX - minX, maxY - minY) : 12.0;
    r.buildingHeightM = std::max(3.0, maxZ);
    r.seismicWeightKN = slabWeightKN * 1.15; // Include ~15% superimposed dead/partition load
    r.seismicBaseShearKN = r.seismicWeightKN * seismicCs;
    r.windBaseShearKN = facadeWidth * r.buildingHeightM * windPressureKPa;
    r.governingBaseShearKN = std::max(r.seismicBaseShearKN, r.windBaseShearKN);
    // Rough lateral resistance capacity heuristic (shear walls + moment columns)
    r.estimatedCapacityKN = r.shearWallCount * 140.0 + r.columnCount * 45.0;
    r.adequate = (r.estimatedCapacityKN >= r.governingBaseShearKN);
    return r;
}

std::string BimEngineeringTools::ExportEscalatedCostCsv(
    const IfcDocument& doc,
    double laborFactor,
    double overheadPct,
    double contingencyPct) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "Entity,Level,Material,Count,VolumeM3,MaterialUSD,LaborUSD,OverheadUSD,ContingencyUSD,TotalUSD\n";
    double grandMat = 0.0, grandLab = 0.0, grandOH = 0.0, grandCont = 0.0, grandTot = 0.0;
    for (const auto& r : doc.BuildSchedule()) {
        const double mat = r.estimatedCost;
        const double lab = mat * laborFactor;
        const double sub = mat + lab;
        const double oh = sub * overheadPct;
        const double cont = (sub + oh) * contingencyPct;
        const double tot = sub + oh + cont;
        grandMat += mat; grandLab += lab; grandOH += oh; grandCont += cont; grandTot += tot;
        out << ToIfcEntityName(r.type) << ","
            << r.levelName << ","
            << r.materialName << ","
            << r.count << ","
            << r.totalVolumeM3 << ","
            << mat << "," << lab << "," << oh << "," << cont << "," << tot << "\n";
    }
    out << "TOTAL,ALL,ALL,0,0.00,"
        << grandMat << "," << grandLab << "," << grandOH << "," << grandCont << "," << grandTot << "\n";
    return out.str();
}

std::vector<ColumnAxialCheckResult> BimEngineeringTools::CheckColumnAxial(
    const IfcDocument& doc,
    double slabGravityKPa,
    double sectionAreaM2,
    double radiusOfGyrationM) {
    std::vector<const IfcElement*> cols;
    double totalSlabArea = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Column) cols.push_back(&el);
        else if (el.type == IfcElementType::Slab) {
            totalSlabArea += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    std::vector<ColumnAxialCheckResult> out;
    if (cols.empty()) return out;
    const double loadKN = (totalSlabArea / static_cast<double>(cols.size())) * slabGravityKPa;
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kE = 200.0e9;   // Pa (steel)
    constexpr double kFy = 345.0e6;  // Pa (A992)

    for (const auto* col : cols) {
        const double h = std::max(1.0, col->bounds.SizeZ());
        const double klr = h / std::max(0.005, radiusOfGyrationM);
        const double fe = (kPi * kPi * kE) / std::max(1.0, klr * klr);
        // Simple AISC Fcr transition
        const double fcr = (klr <= 113.0)
            ? std::pow(0.658, kFy / fe) * kFy
            : (0.877 * fe);
        const double capKN = (0.90 * fcr * sectionAreaM2) / 1000.0;
        ColumnAxialCheckResult r;
        r.globalId = col->globalId;
        r.name = col->name;
        r.heightM = h;
        r.slendernessKLr = klr;
        r.factoredLoadKN = loadKN;
        r.capacityKN = capKN;
        r.utilization = (capKN > 1e-6) ? (loadKN / capKN) : 99.0;
        r.pass = (r.utilization <= 1.0);
        out.push_back(std::move(r));
    }
    return out;
}

FanPowerSummary BimEngineeringTools::ComputeFanPowerSummary(
    const IfcDocument& doc,
    double fanEfficiency) {
    FanPowerSummary s;
    for (const auto& d : CheckDuctVelocities(doc)) {
        s.totalAirflowCfm += d.airflowCfm;
        s.worstPressureDropPa = std::max(s.worstPressureDropPa, d.totalPressureDropPa);
    }
    s.worstPressureDropInWg = s.worstPressureDropPa / 249.089;
    // P(kW) = (Q_m3/s * dP_Pa) / (1000 * eff)
    const double qM3s = s.totalAirflowCfm * 0.000471947;
    s.estimatedFanPowerKW = (qM3s * s.worstPressureDropPa) / std::max(1.0, 1000.0 * fanEfficiency);
    s.estimatedFanPowerHp = s.estimatedFanPowerKW * 1.34102;
    return s;
}

FacadeWwrBreakdown BimEngineeringTools::ComputeFacadeWwrBreakdown(const IfcDocument& doc) {
    FacadeWwrBreakdown b;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Wall || el.type == IfcElementType::Window) {
            minX = std::min(minX, el.bounds.min.x);
            maxX = std::max(maxX, el.bounds.max.x);
            minY = std::min(minY, el.bounds.min.y);
            maxY = std::max(maxY, el.bounds.max.y);
        }
    }
    if (maxX <= minX || maxY <= minY) return b;
    const double cx = (minX + maxX) * 0.5;
    const double cy = (minY + maxY) * 0.5;

    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Wall && el.type != IfcElementType::Window) continue;
        const bool isWin = (el.type == IfcElementType::Window);
        const bool alongX = el.bounds.SizeX() >= el.bounds.SizeY();
        const double area = std::max(0.0, (alongX ? el.bounds.SizeX() : el.bounds.SizeY()) * el.bounds.SizeZ());
        const auto c = el.bounds.Center();
        if (alongX) {
            if (c.y <= cy) (isWin ? b.southWindowM2 : b.southWallM2) += area;
            else           (isWin ? b.northWindowM2 : b.northWallM2) += area;
        } else {
            if (c.x <= cx) (isWin ? b.westWindowM2 : b.westWallM2) += area;
            else           (isWin ? b.eastWindowM2 : b.eastWallM2) += area;
        }
    }
    auto pct = [](double win, double wall) {
        return (wall > 1e-6) ? (win / wall * 100.0) : 0.0;
    };
    b.southWwrPct = pct(b.southWindowM2, b.southWallM2);
    b.northWwrPct = pct(b.northWindowM2, b.northWallM2);
    b.eastWwrPct  = pct(b.eastWindowM2,  b.eastWallM2);
    b.westWwrPct  = pct(b.westWindowM2,  b.westWallM2);
    return b;
}

std::vector<EgressCheckResult> BimEngineeringTools::CheckEgressDistances(
    const IfcDocument& doc,
    double maxAllowedM) {
    std::vector<const IfcElement*> doors;
    std::vector<const IfcElement*> spaces;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Door) doors.push_back(&el);
        else if (el.type == IfcElementType::Space) spaces.push_back(&el);
    }
    std::vector<EgressCheckResult> out;
    for (const auto* sp : spaces) {
        const auto sc = sp->bounds.Center();
        double bestDist = 1e9;
        std::string bestDoor = "NONE";
        for (const auto* dr : doors) {
            const auto dc = dr->bounds.Center();
            const double d = std::hypot(dc.x - sc.x, dc.y - sc.y);
            if (d < bestDist) {
                bestDist = d;
                bestDoor = dr->globalId;
            }
        }
        EgressCheckResult r;
        r.spaceGlobalId = sp->globalId;
        r.spaceName = sp->name;
        r.nearestDoorId = bestDoor;
        r.travelDistanceM = doors.empty() ? 999.0 : bestDist;
        r.maxAllowedM = maxAllowedM;
        r.pass = (!doors.empty() && r.travelDistanceM <= maxAllowedM);
        out.push_back(std::move(r));
    }
    return out;
}

PipeSizingResult BimEngineeringTools::ComputePipeSizing(const IfcDocument& doc) {
    PipeSizingResult p;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) {
            p.occupantLoad += static_cast<int>(ParseDoubleOr(el.properties, "Occupancy", 10.0));
        }
    }
    if (p.occupantLoad <= 0) p.occupantLoad = 20;
    // IPC-style commercial heuristic: ~0.4 WSFU and ~0.6 DFU per occupant
    p.wsfuEstimate = p.occupantLoad * 0.4;
    p.dfuEstimate = p.occupantLoad * 0.6;
    p.peakGpm = std::max(8.0, 2.5 * std::sqrt(p.wsfuEstimate));
    if (p.peakGpm <= 15.0) p.recommendedSupplyDiaMm = 25.0;
    else if (p.peakGpm <= 30.0) p.recommendedSupplyDiaMm = 38.0;
    else if (p.peakGpm <= 60.0) p.recommendedSupplyDiaMm = 50.0;
    else p.recommendedSupplyDiaMm = 65.0;
    p.recommendedDrainDiaMm = (p.dfuEstimate <= 20.0) ? 75.0 : ((p.dfuEstimate <= 160.0) ? 100.0 : 150.0);
    return p;
}

std::vector<DaylightWfrResult> BimEngineeringTools::CheckDaylightWfr(
    const IfcDocument& doc,
    double minRequiredPct) {
    std::vector<DaylightWfrResult> out;
    for (const auto& lvl : doc.Levels()) {
        double floorArea = 0.0;
        double glazingArea = 0.0;
        for (const auto& el : doc.Elements()) {
            if (el.levelGlobalId != lvl.globalId) continue;
            if (el.type == IfcElementType::Slab) {
                floorArea += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
            } else if (el.type == IfcElementType::Window) {
                const double w = std::max(el.bounds.SizeX(), el.bounds.SizeY());
                glazingArea += std::max(0.0, w * el.bounds.SizeZ());
            }
        }
        if (floorArea <= 1e-4) continue;
        DaylightWfrResult r;
        r.levelGlobalId = lvl.globalId;
        r.levelName = lvl.name;
        r.floorAreaM2 = floorArea;
        r.glazingAreaM2 = glazingArea;
        r.wfrPct = (glazingArea / floorArea) * 100.0;
        r.minRequiredPct = minRequiredPct;
        r.pass = (r.wfrPct >= minRequiredPct);
        out.push_back(std::move(r));
    }
    return out;
}

Result<bool> BimEngineeringTools::WriteCsvFile(
    const std::string& csvContent,
    const std::filesystem::path& outputPath) {
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open CSV output file: " + outputPath.string());
    }
    ofs << csvContent;
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
