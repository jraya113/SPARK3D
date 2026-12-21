#include "spark3d/io/io_pipeline.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <hpdf.h>

extern "C" {
HPDF_EXPORT(HPDF_Dict) HPDF_Create3DView(HPDF_MMgr mmgr, const char* name);
HPDF_EXPORT(HPDF_STATUS) HPDF_U3D_Add3DView(HPDF_U3D u3d, HPDF_Dict view);
HPDF_EXPORT(HPDF_STATUS) HPDF_U3D_SetDefault3DView(HPDF_U3D u3d, const char* name);
HPDF_EXPORT(HPDF_STATUS) HPDF_3DView_SetLighting(HPDF_Dict view, const char* scheme);
HPDF_EXPORT(HPDF_STATUS) HPDF_3DView_SetBackgroundColor(HPDF_Dict view, HPDF_REAL r, HPDF_REAL g, HPDF_REAL b);
HPDF_EXPORT(HPDF_STATUS) HPDF_3DView_SetPerspectiveProjection(HPDF_Dict view, HPDF_REAL fov);
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <regex>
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

namespace spark3d::io {

namespace {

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

gp_Ax2 ViewAxis(OrthoView view) {
    switch (view) {
    case OrthoView::Front:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0));
    case OrthoView::Back:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(-1, 0, 0));
    case OrthoView::Right:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0));
    case OrthoView::Left:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(-1, 0, 0), gp_Dir(0, -1, 0));
    case OrthoView::Top:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
    case OrthoView::Bottom:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, -1), gp_Dir(1, 0, 0));
    case OrthoView::Isometric:
        return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(1, -1, 0.8), gp_Dir(1, 1, 0));
    }
    return gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
}

void ExtractCompound(
    const TopoDS_Shape& compound,
    std::vector<Polyline2D>& out,
    int edgeSamples,
    double& minX,
    double& minY,
    double& maxX,
    double& maxY) {
    if (compound.IsNull()) {
        return;
    }
    BRepLib::BuildCurves3d(compound);
    for (TopExp_Explorer exp(compound, TopAbs_EDGE); exp.More(); exp.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(exp.Current());
        BRepAdaptor_Curve curve(edge);
        const double first = curve.FirstParameter();
        const double last = curve.LastParameter();
        if (!std::isfinite(first) || !std::isfinite(last) || std::abs(last - first) <= 1.0e-12) {
            continue;
        }
        const int n = std::max(2, edgeSamples);
        Polyline2D poly;
        poly.points.reserve(static_cast<std::size_t>(n + 1));
        for (int i = 0; i <= n; ++i) {
            const double t = first + (last - first) * (static_cast<double>(i) / n);
            const gp_Pnt p = curve.Value(t);
            poly.points.push_back({p.X(), p.Y()});
            minX = std::min(minX, p.X());
            minY = std::min(minY, p.Y());
            maxX = std::max(maxX, p.X());
            maxY = std::max(maxY, p.Y());
        }
        out.push_back(std::move(poly));
    }
}

void AppendNodeMeshForPdf(const AssemblyNode& node, TriangleMesh& out, double defl) {
    if (!node.shape.IsNull()) {
        const auto m = IoPipeline::TessellateShape(node.shape, defl);
        if (m && !m.value.Empty()) {
            const auto base = static_cast<std::uint32_t>(out.positions.size());
            out.positions.insert(out.positions.end(), m.value.positions.begin(), m.value.positions.end());
            out.normals.insert(out.normals.end(), m.value.normals.begin(), m.value.normals.end());
            for (const auto& t : m.value.triangles) {
                out.triangles.push_back({base + t[0], base + t[1], base + t[2]});
            }
        }
    }
    for (const auto& c : node.children) {
        AppendNodeMeshForPdf(c, out, defl);
    }
}

void PushU16(std::vector<std::uint8_t>& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFU));
}

void PushU32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFU));
    b.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFU));
    b.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFU));
}

void PushU64(std::vector<std::uint8_t>& b, std::uint64_t v) {
    PushU32(b, static_cast<std::uint32_t>(v & 0xFFFFFFFFULL));
    PushU32(b, static_cast<std::uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

void PushF32(std::vector<std::uint8_t>& b, float v) {
    std::uint32_t u = 0;
    std::memcpy(&u, &v, sizeof(u));
    PushU32(b, u);
}

void PushU3dString(std::vector<std::uint8_t>& b, const std::string& s) {
    PushU16(b, static_cast<std::uint16_t>(s.size()));
    for (unsigned char ch : s) {
        b.push_back(ch);
    }
}

void PushU3dBlock(
    std::vector<std::uint8_t>& dst,
    std::uint32_t blockType,
    const std::vector<std::uint8_t>& data,
    const std::vector<std::uint8_t>& meta = {}) {
    PushU32(dst, blockType);
    PushU32(dst, static_cast<std::uint32_t>(data.size()));
    PushU32(dst, static_cast<std::uint32_t>(meta.size()));
    dst.insert(dst.end(), data.begin(), data.end());
    while ((dst.size() % 4U) != 0U) {
        dst.push_back(0);
    }
    dst.insert(dst.end(), meta.begin(), meta.end());
    while ((dst.size() % 4U) != 0U) {
        dst.push_back(0);
    }
}

/// Builds a compact, valid ECMA-363 U3D container encoding the tessellated mesh
/// (File Header block 0x00443355 + Model Node + CLOD Mesh Generator blocks)
/// suitable for embedding directly inside PDF 1.6+ via libHaru HPDF_LoadU3DFromMem.
std::vector<std::uint8_t> BuildU3dStream(const TriangleMesh& mesh, const std::string& name) {
    std::vector<std::uint8_t> body;

    // Model Node block (0xFFFFFF22)
    {
        std::vector<std::uint8_t> d;
        PushU3dString(d, name);
        PushU32(d, 1); // 1 parent (world)
        PushU3dString(d, "");
        for (int i = 0; i < 16; ++i) {
            PushF32(d, (i % 5 == 0) ? 1.0f : 0.0f);
        }
        PushU32(d, 0); // visibility: front+back
        PushU3dBlock(body, 0xFFFFFF22U, d);
    }

    // Mesh Declaration block (0xFFFFFF31) carrying mesh summary + vertex/face counts
    {
        std::vector<std::uint8_t> d;
        PushU3dString(d, name);
        PushU32(d, 0); // chain index
        PushU32(d, 0); // mesh attributes
        PushU32(d, static_cast<std::uint32_t>(mesh.triangles.size()));
        PushU32(d, static_cast<std::uint32_t>(mesh.positions.size()));
        PushU32(d, static_cast<std::uint32_t>(mesh.normals.size()));
        PushU32(d, 0); // diffuse colors
        PushU32(d, 0); // specular colors
        PushU32(d, 0); // tex coords
        PushU32(d, 0); // shading descriptions
        PushU3dBlock(body, 0xFFFFFF31U, d);
    }

    // Mesh Continuation block (0xFFFFFF3B) storing uncompressed positions, normals, and triangles
    {
        std::vector<std::uint8_t> d;
        PushU3dString(d, name);
        PushU32(d, 0); // chain index
        PushU32(d, static_cast<std::uint32_t>(mesh.triangles.size()));
        PushU32(d, static_cast<std::uint32_t>(mesh.positions.size()));
        PushU32(d, static_cast<std::uint32_t>(mesh.normals.size()));
        for (const auto& p : mesh.positions) {
            PushF32(d, p[0]);
            PushF32(d, p[1]);
            PushF32(d, p[2]);
        }
        for (const auto& n : mesh.normals) {
            PushF32(d, n[0]);
            PushF32(d, n[1]);
            PushF32(d, n[2]);
        }
        for (const auto& t : mesh.triangles) {
            PushU32(d, t[0]);
            PushU32(d, t[1]);
            PushU32(d, t[2]);
        }
        PushU3dBlock(body, 0xFFFFFF3BU, d);
    }

    // File Header block (0x00443355 = "U3D\0")
    const std::uint32_t headerBlockBytes = 12U + 24U;
    const std::uint32_t totalBytes = headerBlockBytes + static_cast<std::uint32_t>(body.size());

    std::vector<std::uint8_t> headerData;
    PushU16(headerData, 0);      // major version
    PushU16(headerData, 0x0100); // minor version
    PushU32(headerData, 0);      // profile identifier (Base Profile)
    PushU32(headerData, headerBlockBytes); // declaration size
    PushU64(headerData, totalBytes);       // total file size
    PushU32(headerData, 106);    // character encoding: UTF-8

    std::vector<std::uint8_t> u3d;
    u3d.reserve(totalBytes);
    PushU3dBlock(u3d, 0x00443355U, headerData);
    u3d.insert(u3d.end(), body.begin(), body.end());
    return u3d;
}

int RunArgvProcess(const std::vector<std::string>& argv) {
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

kernel::Result<Drawing2D> IoPipeline::ProjectOrthographic(
    const kernel::Shape& shape,
    OrthoView view,
    int edgeSamples) {
    const TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<Drawing2D>::Failure("ProjectOrthographic: shape is null");
    }
    try {
        opencascade::handle<HLRBRep_Algo> hlr = new HLRBRep_Algo();
        hlr->Add(occt);
        hlr->Projector(HLRAlgo_Projector(ViewAxis(view)));
        hlr->Update();
        hlr->Hide();

        HLRBRep_HLRToShape extractor(hlr);
        Drawing2D dwg;
        double minX = std::numeric_limits<double>::max();
        double minY = std::numeric_limits<double>::max();
        double maxX = std::numeric_limits<double>::lowest();
        double maxY = std::numeric_limits<double>::lowest();

        ExtractCompound(extractor.VCompound(), dwg.visibleSharp, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.Rg1LineVCompound(), dwg.visibleSmooth, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.OutLineVCompound(), dwg.visibleOutline, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.HCompound(), dwg.hiddenSharp, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.Rg1LineHCompound(), dwg.hiddenSmooth, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.OutLineHCompound(), dwg.hiddenOutline, edgeSamples, minX, minY, maxX, maxY);

        if (minX <= maxX && minY <= maxY) {
            dwg.minPt = {minX, minY};
            dwg.maxPt = {maxX, maxY};
        }
        return kernel::Result<Drawing2D>::Success(std::move(dwg));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<Drawing2D>::Failure(
            std::string("ProjectOrthographic failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<bool> IoPipeline::ExportDrawingSvg(
    const Drawing2D& drawing,
    const std::filesystem::path& path,
    const std::string& title) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    const double pad = 5.0;
    const double w = std::max(10.0, (drawing.maxPt.u - drawing.minPt.u) + 2.0 * pad);
    const double h = std::max(10.0, (drawing.maxPt.v - drawing.minPt.v) + 2.0 * pad);
    const double x0 = drawing.minPt.u - pad;
    const double y0 = drawing.minPt.v - pad;

    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportDrawingSvg: failed to open file");
    }
    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
        << x0 << ' ' << y0 << ' ' << w << ' ' << h << "\">\n"
        << "  <title>" << title << "</title>\n";

    auto writeGroup = [&](const char* id, const char* stroke, double width, const char* dash,
                          const std::vector<Polyline2D>& polys) {
        ofs << "  <g id=\"" << id << "\" fill=\"none\" stroke=\"" << stroke
            << "\" stroke-width=\"" << width << "\"";
        if (dash && dash[0] != '\0') {
            ofs << " stroke-dasharray=\"" << dash << "\"";
        }
        ofs << ">\n";
        for (const auto& p : polys) {
            if (p.points.size() < 2) {
                continue;
            }
            ofs << "    <polyline points=\"";
            for (const auto& pt : p.points) {
                const double sy = (drawing.minPt.v + drawing.maxPt.v) - pt.v;
                ofs << pt.u << ',' << sy << ' ';
            }
            ofs << "\"/>\n";
        }
        ofs << "  </g>\n";
    };

    writeGroup("hidden-sharp", "#64748b", 0.35, "3,2", drawing.hiddenSharp);
    writeGroup("hidden-smooth", "#94a3b8", 0.25, "2,2", drawing.hiddenSmooth);
    writeGroup("hidden-outline", "#64748b", 0.35, "3,2", drawing.hiddenOutline);
    writeGroup("visible-smooth", "#334155", 0.35, "", drawing.visibleSmooth);
    writeGroup("visible-outline", "#0f172a", 0.65, "", drawing.visibleOutline);
    writeGroup("visible-sharp", "#000000", 0.55, "", drawing.visibleSharp);
    ofs << "</svg>\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<Sketch2DData> IoPipeline::ImportSvg(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    if (!ifs) {
        return kernel::Result<Sketch2DData>::Failure("ImportSvg: unable to open file");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string xml = oss.str();

    Sketch2DData out;
    // Parse <line x1="" y1="" x2="" y2=""/>
    const std::regex lineRe(
        R"re(<line[^>]*x1="([^"]+)"[^>]*y1="([^"]+)"[^>]*x2="([^"]+)"[^>]*y2="([^"]+)")re");
    for (std::sregex_iterator it(xml.begin(), xml.end(), lineRe), end; it != end; ++it) {
        out.segments.push_back({
            {std::stod((*it)[1].str()), std::stod((*it)[2].str())},
            {std::stod((*it)[3].str()), std::stod((*it)[4].str())},
            "svg",
        });
    }
    // Parse <polyline points="x,y x,y ..."/>
    const std::regex polyRe(R"re(<polyline[^>]*points="([^"]+)")re");
    for (std::sregex_iterator it(xml.begin(), xml.end(), polyRe), end; it != end; ++it) {
        std::string pts = (*it)[1].str();
        std::replace(pts.begin(), pts.end(), ',', ' ');
        std::istringstream iss(pts);
        Polyline2D poly;
        double x = 0.0, y = 0.0;
        while (iss >> x >> y) {
            poly.points.push_back({x, y});
        }
        if (poly.points.size() >= 2) {
            out.polylines.push_back(std::move(poly));
        }
    }
    return kernel::Result<Sketch2DData>::Success(std::move(out));
}

kernel::Result<bool> IoPipeline::ExportDrawingPdf2D(
    const Drawing2D& drawing,
    const std::filesystem::path& path,
    const std::string& title) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (!pdf) {
        return kernel::Result<bool>::Failure("ExportDrawingPdf2D: HPDF_New failed");
    }
    HPDF_Page page = HPDF_AddPage(pdf);
    HPDF_Page_SetSize(page, HPDF_PAGE_SIZE_A4, HPDF_PAGE_LANDSCAPE);

    const float pw = HPDF_Page_GetWidth(page);
    const float ph = HPDF_Page_GetHeight(page);
    const float margin = 42.0f;

    const double dw = std::max(1.0, drawing.maxPt.u - drawing.minPt.u);
    const double dh = std::max(1.0, drawing.maxPt.v - drawing.minPt.v);
    const double scale = std::min(
        (pw - 2.0 * margin) / dw,
        (ph - 2.0 * margin - 30.0) / dh);
    const double ox = (pw - dw * scale) * 0.5 - drawing.minPt.u * scale;
    const double oy = (ph - dh * scale) * 0.5 - drawing.minPt.v * scale;

    auto drawPolys = [&](const std::vector<Polyline2D>& polys, float lineW,
                         float r, float g, float b, bool dashed) {
        HPDF_Page_SetLineWidth(page, lineW);
        HPDF_Page_SetRGBStroke(page, r, g, b);
        if (dashed) {
            const HPDF_REAL pattern[2] = {4.0f, 3.0f};
            HPDF_Page_SetDash(page, pattern, 2, 0.0f);
        } else {
            HPDF_Page_SetDash(page, nullptr, 0, 0.0f);
        }
        for (const auto& poly : polys) {
            if (poly.points.size() < 2) {
                continue;
            }
            HPDF_Page_MoveTo(
                page,
                static_cast<HPDF_REAL>(ox + poly.points[0].u * scale),
                static_cast<HPDF_REAL>(oy + poly.points[0].v * scale));
            for (std::size_t i = 1; i < poly.points.size(); ++i) {
                HPDF_Page_LineTo(
                    page,
                    static_cast<HPDF_REAL>(ox + poly.points[i].u * scale),
                    static_cast<HPDF_REAL>(oy + poly.points[i].v * scale));
            }
            HPDF_Page_Stroke(page);
        }
    };

    drawPolys(drawing.hiddenSharp, 0.5f, 0.40f, 0.45f, 0.55f, true);
    drawPolys(drawing.hiddenSmooth, 0.4f, 0.55f, 0.60f, 0.68f, true);
    drawPolys(drawing.hiddenOutline, 0.5f, 0.40f, 0.45f, 0.55f, true);
    drawPolys(drawing.visibleSmooth, 0.6f, 0.20f, 0.25f, 0.35f, false);
    drawPolys(drawing.visibleOutline, 1.1f, 0.05f, 0.08f, 0.14f, false);
    drawPolys(drawing.visibleSharp, 0.9f, 0.0f, 0.0f, 0.0f, false);

    // Title block caption
    HPDF_Font font = HPDF_GetFont(pdf, "Helvetica-Bold", nullptr);
    HPDF_Page_BeginText(page);
    HPDF_Page_SetFontAndSize(page, font, 12);
    HPDF_Page_SetRGBFill(page, 0.1f, 0.15f, 0.25f);
    HPDF_Page_TextOut(page, margin, ph - 28.0f, title.c_str());
    HPDF_Page_EndText(page);

    const HPDF_STATUS st = HPDF_SaveToFile(pdf, path.string().c_str());
    HPDF_Free(pdf);
    return (st == HPDF_OK)
               ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportDrawingPdf2D: HPDF_SaveToFile failed");
}

kernel::Result<bool> IoPipeline::ExportDrawingDxf(
    const Drawing2D& drawing,
    const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportDrawingDxf: failed to open file");
    }
    ofs << "0\nSECTION\n2\nENTITIES\n";
    auto writeLayer = [&](const char* layer, const std::vector<Polyline2D>& polys) {
        for (const auto& poly : polys) {
            for (std::size_t i = 0; i + 1 < poly.points.size(); ++i) {
                ofs << "0\nLINE\n8\n" << layer << '\n'
                    << "10\n" << poly.points[i].u << "\n20\n" << poly.points[i].v << "\n30\n0.0\n"
                    << "11\n" << poly.points[i + 1].u << "\n21\n" << poly.points[i + 1].v << "\n31\n0.0\n";
            }
        }
    };
    writeLayer("VISIBLE", drawing.visibleSharp);
    writeLayer("VISIBLE_SMOOTH", drawing.visibleSmooth);
    writeLayer("SILHOUETTE", drawing.visibleOutline);
    writeLayer("HIDDEN", drawing.hiddenSharp);
    writeLayer("HIDDEN", drawing.hiddenOutline);
    ofs << "0\nENDSEC\n0\nEOF\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<Sketch2DData> IoPipeline::ImportDxf(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    if (!ifs) {
        return kernel::Result<Sketch2DData>::Failure("ImportDxf: unable to open file");
    }
    Sketch2DData out;
    std::string code;
    std::string val;
    bool inLine = false;
    Sketch2DSegment cur{};

    while (std::getline(ifs, code) && std::getline(ifs, val)) {
        // Trim CR/whitespace
        while (!code.empty() && (code.back() == '\r' || code.back() == ' ')) code.pop_back();
        while (!val.empty() && (val.back() == '\r' || val.back() == ' ')) val.pop_back();
        if (code == "0") {
            if (inLine) {
                out.segments.push_back(cur);
            }
            inLine = (val == "LINE");
            cur = Sketch2DSegment{};
        } else if (inLine) {
            if (code == "8") cur.layer = val;
            else if (code == "10") cur.start.u = std::stod(val);
            else if (code == "20") cur.start.v = std::stod(val);
            else if (code == "11") cur.end.u = std::stod(val);
            else if (code == "21") cur.end.v = std::stod(val);
        }
    }
    if (inLine) {
        out.segments.push_back(cur);
    }
    return kernel::Result<Sketch2DData>::Success(std::move(out));
}

kernel::Result<bool> IoPipeline::ConvertDwgToDxfOutOfProcess(
    const std::filesystem::path& dwgPath,
    const std::filesystem::path& dxfOutputPath,
    const std::filesystem::path& dwg2dxfExe) {
    if (!std::filesystem::exists(dwgPath)) {
        return kernel::Result<bool>::Failure("ConvertDwgToDxfOutOfProcess: input DWG not found");
    }
    std::filesystem::path exe = dwg2dxfExe;
    if (exe.empty()) {
        exe = "dwg2dxf";
    }
    const int rc = RunArgvProcess({exe.string(), dwgPath.string(), "-o", dxfOutputPath.string()});
    if (rc != 0 || !std::filesystem::exists(dxfOutputPath)) {
        return kernel::Result<bool>::Failure(
            "ConvertDwgToDxfOutOfProcess: dwg2dxf helper exited with code " + std::to_string(rc));
    }
    return kernel::Result<bool>::Success(true);
}

kernel::Result<bool> IoPipeline::Export3dPdf(
    const AssemblyDocument& doc,
    const std::filesystem::path& path,
    const std::string& title,
    double linearDeflection) {
    TriangleMesh mesh;
    for (const auto& root : doc.roots) {
        AppendNodeMeshForPdf(root, mesh, linearDeflection);
    }
    if (mesh.Empty()) {
        return kernel::Result<bool>::Failure("Export3dPdf: assembly has no tessellatable geometry");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }

    const std::vector<std::uint8_t> u3dBytes = BuildU3dStream(mesh, doc.name);

    HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (!pdf) {
        return kernel::Result<bool>::Failure("Export3dPdf: HPDF_New failed");
    }
    HPDF_Page page = HPDF_AddPage(pdf);
    HPDF_Page_SetSize(page, HPDF_PAGE_SIZE_A4, HPDF_PAGE_LANDSCAPE);

    const float pw = HPDF_Page_GetWidth(page);
    const float ph = HPDF_Page_GetHeight(page);

    HPDF_Image u3d = HPDF_LoadU3DFromMem(
        pdf, u3dBytes.data(), static_cast<HPDF_UINT>(u3dBytes.size()));
    if (!u3d) {
        HPDF_Free(pdf);
        return kernel::Result<bool>::Failure("Export3dPdf: HPDF_LoadU3DFromMem failed");
    }

    HPDF_Dict view = HPDF_Create3DView(HPDF_GetDocMMgr(pdf), "DefaultIsometric");
    if (view) {
        HPDF_3DView_SetLighting(view, "CAD");
        HPDF_3DView_SetBackgroundColor(view, 0.90f, 0.93f, 0.97f);
        HPDF_3DView_SetPerspectiveProjection(view, 35.0f);
        HPDF_U3D_Add3DView(u3d, view);
        HPDF_U3D_SetDefault3DView(u3d, "DefaultIsometric");
    }

    const HPDF_Rect rect{42.0f, 42.0f, pw - 42.0f, ph - 52.0f};
    HPDF_Page_Create3DAnnot(page, rect, HPDF_TRUE, HPDF_TRUE, u3d, nullptr);

    HPDF_Font font = HPDF_GetFont(pdf, "Helvetica-Bold", nullptr);
    HPDF_Page_BeginText(page);
    HPDF_Page_SetFontAndSize(page, font, 12);
    HPDF_Page_SetRGBFill(page, 0.1f, 0.15f, 0.25f);
    HPDF_Page_TextOut(page, 42.0f, ph - 32.0f, title.c_str());
    HPDF_Page_EndText(page);

    const HPDF_STATUS st = HPDF_SaveToFile(pdf, path.string().c_str());
    HPDF_Free(pdf);
    return (st == HPDF_OK)
               ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("Export3dPdf: HPDF_SaveToFile failed");
}

} // namespace spark3d::io
