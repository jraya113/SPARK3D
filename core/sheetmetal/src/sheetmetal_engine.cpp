#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace spark3d::sheetmetal {

namespace {

constexpr double DegToRad(double deg) noexcept {
    return deg * std::numbers::pi / 180.0;
}

constexpr double kEps = 1.0e-9;
constexpr double kHemAngleDeg = 180.0;

/// Bend values that the 3D part and the flat pattern must agree on.
struct ResolvedBend {
    double angleDeg = 90.0;
    double radiusMm = 0.0;
    double kFactor = 0.44;
    double straightLegMm = 0.0; // flat length beyond the bend
};

kernel::Result<ResolvedBend> ResolveBend(const FlangeSpec& flange, const SheetMetalRule& rule) {
    ResolvedBend bend;
    bend.angleDeg = flange.isHem ? kHemAngleDeg : flange.bendAngleDeg;
    if (flange.bendRadiusMm >= 0.0) {
        bend.radiusMm = flange.bendRadiusMm;
    } else if (flange.isHem) {
        bend.radiusMm = std::max(0.5 * flange.hemGapMm, rule.thicknessMm * 0.25);
    } else {
        bend.radiusMm = rule.bendRadiusMm;
    }
    bend.kFactor = (flange.kFactor >= 0.0) ? flange.kFactor : rule.kFactor;

    if (bend.angleDeg <= 0.0 || bend.angleDeg > kHemAngleDeg || bend.radiusMm < 0.0 ||
        flange.flangeLengthMm <= 0.0) {
        return kernel::Result<ResolvedBend>::Failure(
            "flange length must be positive, bend angle in (0, 180] and bend radius not negative");
    }
    const double setback =
        SheetMetalEngine::ComputeOutsideSetback(bend.radiusMm, rule.thicknessMm, bend.angleDeg);
    bend.straightLegMm = flange.flangeLengthMm - setback;
    if (bend.straightLegMm <= kEps) {
        std::ostringstream oss;
        oss << "flange length " << flange.flangeLengthMm << " mm is too short for this bend, "
            << "which needs more than " << setback << " mm";
        return kernel::Result<ResolvedBend>::Failure(oss.str());
    }
    return kernel::Result<ResolvedBend>::Success(bend);
}

bool HasBendRelief(const FlangeSpec& flange, const SheetMetalRule& rule, double baseWidthMm) {
    return flange.reliefType != BendReliefType::None && rule.reliefWidthMm > 0.0 &&
           rule.reliefDepthMm > 0.0 && rule.reliefWidthMm < baseWidthMm * 0.25;
}

/// Outline points of the relief notch at Y=0 whose bend starts at `bendStartX`, in order of
/// increasing X. Matches the cuts that AddEdgeFlange makes.
std::vector<kernel::Vec2> ReliefNotch(
    const FlangeSpec& flange,
    const SheetMetalRule& rule,
    double bendStartX) {
    const double halfWidth = rule.reliefWidthMm * 0.5;
    if (flange.reliefType != BendReliefType::Round) {
        return {
            {bendStartX - rule.reliefDepthMm, 0.0},
            {bendStartX - rule.reliefDepthMm, halfWidth},
            {bendStartX, halfWidth},
            {bendStartX, 0.0},
        };
    }
    constexpr int kArcSegments = 16;
    std::vector<kernel::Vec2> points;
    for (int i = 0; i <= kArcSegments; ++i) {
        const double a = std::numbers::pi * 0.5 * i / kArcSegments;
        points.push_back({bendStartX - halfWidth * std::cos(a), halfWidth * std::sin(a)});
    }
    points.push_back({bendStartX, 0.0});
    return points;
}

TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

kernel::Shape FromOcct(const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return {};
    }
    std::ostringstream oss;
    BRepTools::Write(shape, oss);
    auto res = kernel::KernelAdapter::DeserializeBrep(oss.str());
    return res ? res.value : kernel::Shape{};
}

int RunHelperProcess(const std::vector<std::string>& argv) {
    if (argv.empty()) {
        return -1;
    }
#ifdef _WIN32
    std::wstring cmd;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) cmd.push_back(L' ');
        const std::wstring w(argv[i].begin(), argv[i].end());
        if (!w.empty() && w.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
            cmd += w;
        } else {
            cmd.push_back(L'"');
            for (wchar_t ch : w) {
                if (ch == L'"') cmd.push_back(L'\\');
                cmd.push_back(ch);
            }
            cmd.push_back(L'"');
        }
    }
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
#else
    const pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        std::vector<char*> cArgs;
        cArgs.reserve(argv.size() + 1);
        for (const auto& a : argv) cArgs.push_back(const_cast<char*>(a.c_str()));
        cArgs.push_back(nullptr);
        execvp(cArgs[0], cArgs.data());
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

} // namespace

double SheetMetalEngine::ComputeBendAllowance(
    double bendRadiusMm,
    double thicknessMm,
    double bendAngleDeg,
    double kFactor) noexcept {
    const double angleRad = DegToRad(std::abs(bendAngleDeg));
    return angleRad * (bendRadiusMm + kFactor * thicknessMm);
}

double SheetMetalEngine::ComputeOutsideSetback(
    double bendRadiusMm,
    double thicknessMm,
    double bendAngleDeg) noexcept {
    if (std::abs(bendAngleDeg) >= kHemAngleDeg - 1.0e-6) {
        // The outer faces of a hem are parallel and never meet, so measure to the
        // outermost point of the fold instead.
        return bendRadiusMm + thicknessMm;
    }
    const double halfRad = DegToRad(std::abs(bendAngleDeg)) * 0.5;
    return std::tan(halfRad) * (bendRadiusMm + thicknessMm);
}

double SheetMetalEngine::ComputeBendDeduction(
    double bendRadiusMm,
    double thicknessMm,
    double bendAngleDeg,
    double kFactor) noexcept {
    const double ossb = ComputeOutsideSetback(bendRadiusMm, thicknessMm, bendAngleDeg);
    const double ba = ComputeBendAllowance(bendRadiusMm, thicknessMm, bendAngleDeg, kFactor);
    return 2.0 * ossb - ba;
}

kernel::Result<kernel::Shape> SheetMetalEngine::MakeBaseFace(
    double widthMm,
    double lengthMm,
    const SheetMetalRule& rule) {
    if (widthMm <= 0.0 || lengthMm <= 0.0 || rule.thicknessMm <= 0.0) {
        return kernel::Result<kernel::Shape>::Failure(
            "MakeBaseFace: width, length, and thickness must be positive");
    }
    return kernel::KernelAdapter::MakeBox(lengthMm, widthMm, rule.thicknessMm);
}

kernel::Result<kernel::Shape> SheetMetalEngine::ApplyBendRelief(
    const kernel::Shape& sheetShape,
    double xMm,
    double yMm,
    double widthMm,
    double depthMm,
    double thicknessMm,
    bool roundRelief) {
    const TopoDS_Shape base = ToOcct(sheetShape);
    if (base.IsNull()) {
        return kernel::Result<kernel::Shape>::Failure("ApplyBendRelief: base shape is null");
    }
    if (widthMm <= 0.0 || depthMm <= 0.0 || thicknessMm <= 0.0) {
        return kernel::Result<kernel::Shape>::Failure(
            "ApplyBendRelief: relief dimensions must be positive");
    }
    try {
        TopoDS_Shape cutter;
        if (roundRelief) {
            const double r = widthMm * 0.5;
            gp_Ax2 ax(gp_Pnt(xMm, yMm, -thicknessMm), gp_Dir(0.0, 0.0, 1.0));
            cutter = BRepPrimAPI_MakeCylinder(ax, r, thicknessMm * 3.0).Shape();
        } else {
            cutter = BRepPrimAPI_MakeBox(
                gp_Pnt(xMm - depthMm, yMm - widthMm * 0.5, -thicknessMm),
                gp_Pnt(xMm + 1.0, yMm + widthMm * 0.5, thicknessMm * 2.0)).Shape();
        }
        BRepAlgoAPI_Cut cut(base, cutter);
        cut.Build();
        if (!cut.IsDone()) {
            return kernel::Result<kernel::Shape>::Failure("ApplyBendRelief: boolean cut failed");
        }
        return kernel::Result<kernel::Shape>::Success(FromOcct(cut.Shape()));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<kernel::Shape>::Failure(
            std::string("ApplyBendRelief failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<kernel::Shape> SheetMetalEngine::AddEdgeFlange(
    double baseWidthMm,
    double baseLengthMm,
    const FlangeSpec& flange,
    const SheetMetalRule& rule) {
    const double t = rule.thicknessMm;
    if (baseWidthMm <= 0.0 || baseLengthMm <= 0.0 || t <= 0.0) {
        return kernel::Result<kernel::Shape>::Failure(
            "AddEdgeFlange: base dimensions and thickness must be positive");
    }
    const auto bend = ResolveBend(flange, rule);
    if (!bend) {
        return kernel::Result<kernel::Shape>::Failure("AddEdgeFlange: " + bend.error);
    }
    const double r = bend.value.radiusMm;
    const double angleRad = DegToRad(bend.value.angleDeg);

    try {
        // 1. Base plate: [0, baseLength] x [0, baseWidth] x [0, t]
        TopoDS_Shape base = BRepPrimAPI_MakeBox(baseLengthMm, baseWidthMm, t).Shape();

        // Optional bend reliefs at Y=0 and Y=baseWidth near bend start X=baseLength.
        if (HasBendRelief(flange, rule, baseWidthMm)) {
            const bool isRound = (flange.reliefType == BendReliefType::Round);
            auto kBase = FromOcct(base);
            auto r1 = ApplyBendRelief(kBase, baseLengthMm, 0.0,
                                      rule.reliefWidthMm, rule.reliefDepthMm, t, isRound);
            if (r1) {
                auto r2 = ApplyBendRelief(r1.value, baseLengthMm, baseWidthMm,
                                          rule.reliefWidthMm, rule.reliefDepthMm, t, isRound);
                if (r2) {
                    base = ToOcct(r2.value);
                }
            }
        }

        // 2. Bend: revolve the end face of the plate around the bend axis, which runs along Y
        // above the plate at (baseLength, t + r).
        const double bendCenterX = baseLengthMm;
        const gp_Ax1 bendAxis(gp_Pnt(bendCenterX, 0.0, t + r), gp_Dir(0.0, -1.0, 0.0));
        BRepBuilderAPI_MakePolygon endProfile;
        endProfile.Add(gp_Pnt(bendCenterX, 0.0, 0.0));
        endProfile.Add(gp_Pnt(bendCenterX, baseWidthMm, 0.0));
        endProfile.Add(gp_Pnt(bendCenterX, baseWidthMm, t));
        endProfile.Add(gp_Pnt(bendCenterX, 0.0, t));
        endProfile.Close();
        const TopoDS_Shape endFace = BRepBuilderAPI_MakeFace(endProfile.Wire(), true).Shape();
        const TopoDS_Shape bendSolid = BRepPrimAPI_MakeRevol(endFace, bendAxis, angleRad).Shape();

        // 3. Flange leg rotated around bendAxis by `angleRad`
        TopoDS_Shape leg = BRepPrimAPI_MakeBox(
            gp_Pnt(bendCenterX, 0.0, 0.0),
            gp_Pnt(bendCenterX + bend.value.straightLegMm, baseWidthMm, t)).Shape();
        gp_Trsf rotLeg;
        rotLeg.SetRotation(bendAxis, angleRad);
        leg = BRepBuilderAPI_Transform(leg, rotLeg, true).Shape();

        // Fuse base + bendSolid + leg
        BRepAlgoAPI_Fuse f1(base, bendSolid);
        f1.Build();
        if (!f1.IsDone()) {
            return kernel::Result<kernel::Shape>::Failure("AddEdgeFlange: failed to join the bend");
        }
        BRepAlgoAPI_Fuse f2(f1.Shape(), leg);
        f2.Build();
        if (!f2.IsDone()) {
            return kernel::Result<kernel::Shape>::Failure("AddEdgeFlange: failed to join the flange");
        }
        const TopoDS_Shape result = f2.Shape();
        return kernel::Result<kernel::Shape>::Success(FromOcct(result));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<kernel::Shape>::Failure(
            std::string("AddEdgeFlange failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<kernel::Shape> SheetMetalEngine::AddHem(
    double baseWidthMm,
    double baseLengthMm,
    double hemLengthMm,
    double hemGapMm,
    const SheetMetalRule& rule) {
    FlangeSpec hem;
    hem.id = "hem_1";
    hem.flangeLengthMm = hemLengthMm;
    hem.bendAngleDeg = kHemAngleDeg;
    hem.isHem = true;
    hem.hemGapMm = hemGapMm;
    hem.reliefType = BendReliefType::None;
    return AddEdgeFlange(baseWidthMm, baseLengthMm, hem, rule);
}

kernel::Result<FlatPattern2D> SheetMetalEngine::UnfoldFlatPattern(
    double baseWidthMm,
    double baseLengthMm,
    const std::vector<FlangeSpec>& flanges,
    const SheetMetalRule& rule) {
    if (baseWidthMm <= 0.0 || baseLengthMm <= 0.0 || rule.thicknessMm <= 0.0) {
        return kernel::Result<FlatPattern2D>::Failure(
            "UnfoldFlatPattern: base dimensions and thickness must be positive");
    }

    FlatPattern2D fp;
    fp.widthMm = baseWidthMm;
    fp.thicknessMm = rule.thicknessMm;
    fp.bendRadiusMm = rule.bendRadiusMm;
    fp.kFactor = rule.kFactor;

    double cursorX = baseLengthMm;
    std::vector<kernel::Vec2> lowerEdge{{0.0, 0.0}}; // outline along Y=0, relief notches included
    for (std::size_t i = 0; i < flanges.size(); ++i) {
        const auto& f = flanges[i];
        const std::string label = f.id.empty() ? std::to_string(i + 1) : f.id;
        const auto bend = ResolveBend(f, rule);
        if (!bend) {
            return kernel::Result<FlatPattern2D>::Failure(
                "UnfoldFlatPattern: flange '" + label + "': " + bend.error);
        }
        const double r = bend.value.radiusMm;
        const double k = bend.value.kFactor;
        const double angleDeg = bend.value.angleDeg;
        const double ba = ComputeBendAllowance(r, rule.thicknessMm, angleDeg, k);
        const double bd = ComputeBendDeduction(r, rule.thicknessMm, angleDeg, k);

        if (HasBendRelief(f, rule, baseWidthMm)) {
            const auto notch = ReliefNotch(f, rule, cursorX);
            lowerEdge.insert(lowerEdge.end(), notch.begin(), notch.end());
        }

        const std::string bendId = f.id.empty() ? ("bend_" + std::to_string(i + 1)) : f.id;

        // Bend line center sits at cursorX + BA/2.
        const double bendCenterX = cursorX + ba * 0.5;
        BendLine2D bl;
        bl.bendId = bendId;
        bl.start = {bendCenterX, 0.0};
        bl.end = {bendCenterX, baseWidthMm};
        bl.angleDeg = angleDeg;
        bl.direction = f.direction.empty() ? "UP" : f.direction;
        fp.bendLines.push_back(std::move(bl));

        BendTableRow row;
        row.bendId = bendId;
        row.angleDeg = angleDeg;
        row.radiusMm = r;
        row.kFactor = k;
        row.bendAllowanceMm = ba;
        row.bendDeductionMm = bd;
        row.direction = f.direction.empty() ? "UP" : f.direction;
        fp.bendTable.push_back(std::move(row));

        cursorX += ba + bend.value.straightLegMm;
    }

    fp.developedLengthMm = cursorX;
    FlatPolyline2D outer;
    outer.closed = true;
    lowerEdge.push_back({fp.developedLengthMm, 0.0});
    outer.points = lowerEdge;
    for (auto it = lowerEdge.rbegin(); it != lowerEdge.rend(); ++it) {
        outer.points.push_back({it->u, baseWidthMm - it->v}); // both edges are alike
    }
    outer.points.push_back(lowerEdge.front());
    fp.outerContours.push_back(std::move(outer));
    return kernel::Result<FlatPattern2D>::Success(std::move(fp));
}

kernel::Result<bool> SheetMetalEngine::ExportFlatPatternDxf(
    const FlatPattern2D& pattern,
    const std::filesystem::path& outputPath) {
    if (!outputPath.parent_path().empty()) {
        std::filesystem::create_directories(outputPath.parent_path());
    }
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportFlatPatternDxf: unable to open output file");
    }

    // $INSUNITS = 4 states that one drawing unit is one millimetre.
    ofs << "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n"
        << "0\nSECTION\n2\nTABLES\n0\nTABLE\n2\nLAYER\n"
        << "0\nLAYER\n2\nOUTLINE\n70\n0\n62\n7\n6\nCONTINUOUS\n"
        << "0\nLAYER\n2\nBEND_UP\n70\n0\n62\n1\n6\nDASHED\n"
        << "0\nLAYER\n2\nBEND_DOWN\n70\n0\n62\n5\n6\nDASHED\n"
        << "0\nENDTAB\n0\nENDSEC\n"
        << "0\nSECTION\n2\nENTITIES\n";

    for (const auto& loop : pattern.outerContours) {
        for (std::size_t i = 0; i + 1 < loop.points.size(); ++i) {
            ofs << "0\nLINE\n8\nOUTLINE\n"
                << "10\n" << loop.points[i].u << "\n20\n" << loop.points[i].v << "\n30\n0.0\n"
                << "11\n" << loop.points[i + 1].u << "\n21\n" << loop.points[i + 1].v << "\n31\n0.0\n";
        }
    }
    for (const auto& bl : pattern.bendLines) {
        const char* layer = (bl.direction == "DOWN") ? "BEND_DOWN" : "BEND_UP";
        ofs << "0\nLINE\n8\n" << layer << '\n'
            << "10\n" << bl.start.u << "\n20\n" << bl.start.v << "\n30\n0.0\n"
            << "11\n" << bl.end.u << "\n21\n" << bl.end.v << "\n31\n0.0\n";
    }
    ofs << "0\nENDSEC\n0\nEOF\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<bool> SheetMetalEngine::ExportFlatPatternDxfViaHelper(
    const FlatPattern2D& pattern,
    const std::filesystem::path& outputPath,
    const std::filesystem::path& libdxfrwHelperExe) {
    const std::filesystem::path tempDxf = outputPath.parent_path() / (outputPath.stem().string() + "_raw.dxf");
    const auto raw = ExportFlatPatternDxf(pattern, tempDxf);
    if (!raw) {
        return raw;
    }
    if (libdxfrwHelperExe.empty()) {
        std::error_code ec;
        std::filesystem::rename(tempDxf, outputPath, ec);
        return kernel::Result<bool>::Success(!ec);
    }
    const int rc = RunHelperProcess({libdxfrwHelperExe.string(), tempDxf.string(), "-o", outputPath.string()});
    std::error_code ec;
    std::filesystem::remove(tempDxf, ec);
    if (rc != 0 || !std::filesystem::exists(outputPath)) {
        return kernel::Result<bool>::Failure(
            "ExportFlatPatternDxfViaHelper: libdxfrw helper exited with code " + std::to_string(rc));
    }
    return kernel::Result<bool>::Success(true);
}

} // namespace spark3d::sheetmetal
