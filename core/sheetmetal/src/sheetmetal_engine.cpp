#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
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
    const double r = (flange.bendRadiusMm >= 0.0) ? flange.bendRadiusMm : rule.bendRadiusMm;
    const double angleDeg = flange.isHem ? 180.0 : flange.bendAngleDeg;
    const double angleRad = DegToRad(angleDeg);

    if (baseWidthMm <= 0.0 || baseLengthMm <= 0.0 || t <= 0.0 ||
        flange.flangeLengthMm <= 0.0 || angleDeg <= 0.0) {
        return kernel::Result<kernel::Shape>::Failure(
            "AddEdgeFlange: invalid sheet metal dimensions");
    }

    try {
        // 1. Base plate: [0, baseLength] x [0, baseWidth] x [0, t]
        TopoDS_Shape base = BRepPrimAPI_MakeBox(baseLengthMm, baseWidthMm, t).Shape();

        // Optional bend reliefs at Y=0 and Y=baseWidth near bend start X=baseLength.
        if (flange.reliefType != BendReliefType::None &&
            rule.reliefWidthMm > 0.0 && rule.reliefDepthMm > 0.0 &&
            rule.reliefWidthMm < baseWidthMm * 0.25) {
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

        // 2. Curved bend transition revolved around axis at (baseLength, 0, t + r) along +Y.
        const double bendCenterX = baseLengthMm;
        const double bendCenterZ = t + r;
        const TopoDS_Shape crossSection = BRepPrimAPI_MakeBox(
            gp_Pnt(bendCenterX - 1.0e-4, 0.0, 0.0),
            gp_Pnt(bendCenterX + 1.0e-4, baseWidthMm, t)).Shape();
        // Actually revolve the end face of the plate by creating a thin face-like slab or using
        // a 2D face: simpler & watertight using a Box face along X=baseLength.
        BRepPrimAPI_MakeBox slabMaker(
            gp_Pnt(bendCenterX, 0.0, 0.0),
            gp_Pnt(bendCenterX + t, baseWidthMm, t));
        (void)crossSection;
        // Take the -X face (at X=bendCenterX) via revolution of a rectangle box? Better: build exact solid sector.
        gp_Ax1 bendAxis(gp_Pnt(bendCenterX, 0.0, bendCenterZ), gp_Dir(0.0, -1.0, 0.0));
        const double outerR = r + t;
        gp_Ax2 cylAx(gp_Pnt(bendCenterX, 0.0, bendCenterZ), gp_Dir(0.0, 1.0, 0.0));
        TopoDS_Shape outerCyl = BRepPrimAPI_MakeCylinder(cylAx, outerR, baseWidthMm, angleRad).Shape();
        TopoDS_Shape innerCyl = BRepPrimAPI_MakeCylinder(cylAx, r, baseWidthMm, angleRad).Shape();
        // Rotate cylinder so sector starts at -Z (pointing straight down into the base plate end).
        gp_Trsf rotStart;
        rotStart.SetRotation(gp_Ax1(gp_Pnt(bendCenterX, 0.0, bendCenterZ), gp_Dir(0.0, -1.0, 0.0)),
                             std::numbers::pi * 0.5);
        TopoDS_Shape bendSolid = BRepAlgoAPI_Cut(outerCyl, innerCyl).Shape();
        bendSolid = BRepBuilderAPI_Transform(bendSolid, rotStart, true).Shape();

        // 3. Flange leg rotated around bendAxis by `angleRad`
        const double straightLen = std::max(1.0, flange.flangeLengthMm);
        TopoDS_Shape leg = BRepPrimAPI_MakeBox(
            gp_Pnt(bendCenterX, 0.0, 0.0),
            gp_Pnt(bendCenterX + straightLen, baseWidthMm, t)).Shape();
        gp_Trsf rotLeg;
        rotLeg.SetRotation(bendAxis, angleRad);
        leg = BRepBuilderAPI_Transform(leg, rotLeg, true).Shape();

        // Fuse base + bendSolid + leg
        BRepAlgoAPI_Fuse f1(base, bendSolid);
        f1.Build();
        TopoDS_Shape result = f1.IsDone() ? f1.Shape() : base;
        BRepAlgoAPI_Fuse f2(result, leg);
        f2.Build();
        if (f2.IsDone()) {
            result = f2.Shape();
        }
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
    hem.bendAngleDeg = 180.0;
    hem.bendRadiusMm = std::max(0.5 * hemGapMm, rule.thicknessMm * 0.25);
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
    for (std::size_t i = 0; i < flanges.size(); ++i) {
        const auto& f = flanges[i];
        const double r = (f.bendRadiusMm >= 0.0) ? f.bendRadiusMm : rule.bendRadiusMm;
        const double k = (f.kFactor >= 0.0) ? f.kFactor : rule.kFactor;
        const double angleDeg = f.isHem ? 180.0 : f.bendAngleDeg;
        const double ba = ComputeBendAllowance(r, rule.thicknessMm, angleDeg, k);
        const double bd = ComputeBendDeduction(r, rule.thicknessMm, angleDeg, k);
        const double ossb = ComputeOutsideSetback(r, rule.thicknessMm, angleDeg);

        // Flat leg contribution excluding the setback (for 90 deg, straight flat = outside leg - OSSB).
        const double flatLeg = std::max(0.0, f.flangeLengthMm - ossb);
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

        cursorX += ba + flatLeg;
    }

    fp.developedLengthMm = cursorX;
    FlatPolyline2D outer;
    outer.closed = true;
    outer.points = {
        {0.0, 0.0},
        {fp.developedLengthMm, 0.0},
        {fp.developedLengthMm, baseWidthMm},
        {0.0, baseWidthMm},
        {0.0, 0.0},
    };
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
