#include "spark3d/io/io_pipeline.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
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
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>

#include "text_parsing.hpp"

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
#include <map>
#include <optional>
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

/// PDF user space is 1/72 inch, so this factor prints one model millimetre as one millimetre.
constexpr double kPdfPointsPerMm = 72.0 / 25.4;

/// Detail view geometry is already magnified by ProjectDetailView, so drawing it with the
/// view scale as well would enlarge it twice.
double SheetScale(const DrawingView& view) {
    return view.type == DrawingViewType::Detail ? 1.0 : view.scale;
}

std::string EscapeXml(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

/// DXF header stating that one drawing unit is one millimetre ($INSUNITS = 4).
constexpr const char* kDxfMillimetreHeader =
    "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n";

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

using SvgAttributes = std::map<std::string_view, std::string_view>;

/// Parses the attributes of a tag, starting just after the tag name and leaving `pos` after
/// the closing '>'. Returns nothing when the tag is malformed.
std::optional<SvgAttributes> ParseSvgAttributes(std::string_view xml, std::size_t& pos) {
    SvgAttributes attributes;
    while (true) {
        pos = xml.find_first_not_of(detail::kWhitespace, pos);
        if (pos == std::string_view::npos) {
            return std::nullopt;
        }
        if (xml[pos] == '>') {
            ++pos;
            return attributes;
        }
        if (xml[pos] == '/') {
            ++pos;
            continue;
        }
        const auto equals = xml.find_first_of("=>", pos);
        if (equals == std::string_view::npos || xml[equals] != '=') {
            return std::nullopt;
        }
        const auto name = detail::Trim(xml.substr(pos, equals - pos));
        const auto open = xml.find_first_not_of(detail::kWhitespace, equals + 1);
        if (open == std::string_view::npos || (xml[open] != '"' && xml[open] != '\'')) {
            return std::nullopt;
        }
        const auto close = xml.find(xml[open], open + 1);
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        attributes[name] = xml.substr(open + 1, close - open - 1);
        pos = close + 1;
    }
}

/// Parses an SVG coordinate in user units or pixels. A missing attribute is 0, as in the SVG standard.
/// "mm" is read as one user unit, because SPARK3D drawings use millimetres.
std::optional<double> ParseSvgCoordinate(const SvgAttributes& attributes, std::string_view name) {
    const auto it = attributes.find(name);
    if (it == attributes.end()) {
        return 0.0;
    }
    std::string_view text = detail::Trim(it->second);
    if (text.ends_with("px") || text.ends_with("mm")) {
        text.remove_suffix(2);
    }
    return detail::ParseDouble(text);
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
        << "  <title>" << EscapeXml(title) << "</title>\n";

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
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return kernel::Result<Sketch2DData>::Failure("ImportSvg: unable to open file");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string text = oss.str();
    const std::string_view xml(text);
    const auto fail = [](const char* what) {
        return kernel::Result<Sketch2DData>::Failure(std::string("ImportSvg: ") + what);
    };

    // Collects <line> and <polyline> elements with a plain scan. (std::regex can overflow
    // the stack on long input.)
    Sketch2DData out;
    std::size_t pos = 0;
    while ((pos = xml.find('<', pos)) != std::string_view::npos) {
        if (xml.substr(pos).starts_with("<!--")) {
            const auto end = xml.find("-->", pos + 4);
            if (end == std::string_view::npos) {
                return fail("unterminated comment");
            }
            pos = end + 3;
            continue;
        }
        ++pos;
        const auto nameEnd = xml.find_first_of(" \t\r\n\f\v/>", pos);
        const std::string_view name = xml.substr(pos, nameEnd == std::string_view::npos ? nameEnd : nameEnd - pos);
        if (name != "line" && name != "polyline") {
            continue;
        }
        if (nameEnd == std::string_view::npos) {
            return fail("unterminated element");
        }
        pos = nameEnd;
        const auto attributes = ParseSvgAttributes(xml, pos);
        if (!attributes) {
            return fail("malformed line or polyline element");
        }
        if (name == "line") {
            const auto x1 = ParseSvgCoordinate(*attributes, "x1");
            const auto y1 = ParseSvgCoordinate(*attributes, "y1");
            const auto x2 = ParseSvgCoordinate(*attributes, "x2");
            const auto y2 = ParseSvgCoordinate(*attributes, "y2");
            if (!x1 || !y1 || !x2 || !y2) {
                return fail("line has an invalid coordinate");
            }
            out.segments.push_back({{*x1, *y1}, {*x2, *y2}, "svg"});
            continue;
        }
        const auto points = attributes->find("points");
        if (points == attributes->end()) {
            continue;
        }
        const auto fields = detail::SplitFields(points->second, ", \t\r\n\f\v");
        if (fields.size() % 2 != 0) {
            return fail("polyline has an odd number of coordinates");
        }
        Polyline2D poly;
        poly.points.reserve(fields.size() / 2);
        for (std::size_t i = 0; i < fields.size(); i += 2) {
            const auto x = detail::ParseDouble(fields[i]);
            const auto y = detail::ParseDouble(fields[i + 1]);
            if (!x || !y) {
                return fail("polyline has an invalid coordinate");
            }
            poly.points.push_back({*x, *y});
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
    ofs << kDxfMillimetreHeader << "0\nSECTION\n2\nENTITIES\n";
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
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return kernel::Result<Sketch2DData>::Failure("ImportDxf: unable to open file");
    }
    Sketch2DData out;
    std::string codeLine;
    std::string valueLine;
    std::size_t lineNo = 0;
    bool inLine = false;
    Sketch2DSegment cur{};

    while (std::getline(ifs, codeLine) && std::getline(ifs, valueLine)) {
        lineNo += 2;
        // Group codes are often right-aligned, so trim both sides.
        const std::string_view code = detail::Trim(codeLine);
        const std::string_view value = detail::Trim(valueLine);
        if (code == "0") {
            if (inLine) {
                out.segments.push_back(cur);
            }
            inLine = (value == "LINE");
            cur = Sketch2DSegment{};
        } else if (inLine && code == "8") {
            cur.layer = value;
        } else if (inLine && (code == "10" || code == "20" || code == "11" || code == "21")) {
            const auto number = detail::ParseDouble(value);
            if (!number) {
                return kernel::Result<Sketch2DData>::Failure(
                    "ImportDxf: invalid coordinate at line " + std::to_string(lineNo));
            }
            kernel::Vec2& point = code[1] == '0' ? cur.start : cur.end;
            (code[0] == '1' ? point.u : point.v) = *number;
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

kernel::Result<Drawing2D> IoPipeline::ProjectSectionView(
    const kernel::Shape& shape,
    const kernel::Plane3& sectionPlane,
    int edgeSamples) {
    const TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<Drawing2D>::Failure("ProjectSectionView: shape is null");
    }
    try {
        const gp_Pln pln(
            gp_Pnt(sectionPlane.origin.x, sectionPlane.origin.y, sectionPlane.origin.z),
            gp_Dir(sectionPlane.normal.x, sectionPlane.normal.y, sectionPlane.normal.z));
        BRepAlgoAPI_Section sec(occt, pln, false);
        sec.Approximation(true);
        sec.Build();
        if (!sec.IsDone()) {
            return kernel::Result<Drawing2D>::Failure("ProjectSectionView: section cut failed");
        }
        opencascade::handle<HLRBRep_Algo> hlr = new HLRBRep_Algo();
        hlr->Add(sec.Shape());
        hlr->Projector(HLRAlgo_Projector(gp_Ax2(pln.Location(), pln.Axis().Direction())));
        hlr->Update();
        hlr->Hide();

        HLRBRep_HLRToShape extractor(hlr);
        Drawing2D dwg;
        double minX = std::numeric_limits<double>::max();
        double minY = std::numeric_limits<double>::max();
        double maxX = std::numeric_limits<double>::lowest();
        double maxY = std::numeric_limits<double>::lowest();
        ExtractCompound(extractor.VCompound(), dwg.visibleSharp, edgeSamples, minX, minY, maxX, maxY);
        ExtractCompound(extractor.OutLineVCompound(), dwg.visibleOutline, edgeSamples, minX, minY, maxX, maxY);
        if (minX <= maxX && minY <= maxY) {
            dwg.minPt = {minX, minY};
            dwg.maxPt = {maxX, maxY};
        }
        return kernel::Result<Drawing2D>::Success(std::move(dwg));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<Drawing2D>::Failure(
            std::string("ProjectSectionView failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<Drawing2D> IoPipeline::ProjectDetailView(
    const Drawing2D& parentView,
    const kernel::Vec2& center,
    double radius,
    double magnification) {
    if (radius <= 0.0 || magnification <= 0.0) {
        return kernel::Result<Drawing2D>::Failure("ProjectDetailView: radius and magnification must be positive");
    }
    const double r2 = radius * radius;
    Drawing2D out;
    double minX = std::numeric_limits<double>::max();
    double minY = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = std::numeric_limits<double>::lowest();

    auto filterAndScale = [&](const std::vector<Polyline2D>& src, std::vector<Polyline2D>& dst) {
        for (const auto& poly : src) {
            Polyline2D cur;
            for (const auto& pt : poly.points) {
                const double du = pt.u - center.u;
                const double dv = pt.v - center.v;
                if (du * du + dv * dv <= r2) {
                    const kernel::Vec2 sp{center.u + du * magnification, center.v + dv * magnification};
                    cur.points.push_back(sp);
                    minX = std::min(minX, sp.u);
                    minY = std::min(minY, sp.v);
                    maxX = std::max(maxX, sp.u);
                    maxY = std::max(maxY, sp.v);
                } else if (cur.points.size() >= 2) {
                    dst.push_back(std::move(cur));
                    cur = Polyline2D{};
                } else {
                    cur.points.clear();
                }
            }
            if (cur.points.size() >= 2) {
                dst.push_back(std::move(cur));
            }
        }
    };

    filterAndScale(parentView.visibleSharp, out.visibleSharp);
    filterAndScale(parentView.visibleSmooth, out.visibleSmooth);
    filterAndScale(parentView.visibleOutline, out.visibleOutline);
    filterAndScale(parentView.hiddenSharp, out.hiddenSharp);
    filterAndScale(parentView.hiddenSmooth, out.hiddenSmooth);
    filterAndScale(parentView.hiddenOutline, out.hiddenOutline);

    if (minX <= maxX && minY <= maxY) {
        out.minPt = {minX, minY};
        out.maxPt = {maxX, maxY};
    }
    return kernel::Result<Drawing2D>::Success(std::move(out));
}

std::vector<Centerline2D> IoPipeline::BuildCenterlines(const Drawing2D& view) {
    const double cx = 0.5 * (view.minPt.u + view.maxPt.u);
    const double cy = 0.5 * (view.minPt.v + view.maxPt.v);
    const double pad = 4.0;
    return {
        {{view.minPt.u - pad, cy}, {view.maxPt.u + pad, cy}},
        {{cx, view.minPt.v - pad}, {cx, view.maxPt.v + pad}},
    };
}

kernel::Result<bool> IoPipeline::UpdateDrawingDocument(
    DrawingDocument& doc,
    const kernel::Shape& updatedModel,
    int edgeSamples) {
    if (updatedModel.IsNull()) {
        return kernel::Result<bool>::Failure("UpdateDrawingDocument: updated model is null");
    }

    auto refreshDims = [](DrawingView& v) {
        // Detail geometry is magnified, but its dimensions state the real size of the part.
        const double toModel = v.type == DrawingViewType::Detail ? 1.0 / v.scale : 1.0;
        const double w = (v.geometry.maxPt.u - v.geometry.minPt.u) * toModel;
        const double h = (v.geometry.maxPt.v - v.geometry.minPt.v) * toModel;
        for (auto& d : v.dimensions) {
            if (d.binding == "bbox_width") {
                d.p1 = {v.geometry.minPt.u, v.geometry.maxPt.v};
                d.p2 = {v.geometry.maxPt.u, v.geometry.maxPt.v};
                d.textPos = {0.5 * (d.p1.u + d.p2.u), d.p1.v + 6.0};
                d.value = w;
                d.unit = "mm";
            } else if (d.binding == "bbox_height") {
                d.p1 = {v.geometry.maxPt.u, v.geometry.minPt.v};
                d.p2 = {v.geometry.maxPt.u, v.geometry.maxPt.v};
                d.textPos = {d.p1.u + 6.0, 0.5 * (d.p1.v + d.p2.v)};
                d.value = h;
                d.unit = "mm";
            } else if (d.binding == "bbox_radius") {
                d.value = 0.5 * std::min(w, h);
                d.unit = "mm";
            } else if (d.type == DimensionType::LinearAligned) {
                d.value = std::hypot(d.p2.u - d.p1.u, d.p2.v - d.p1.v) * toModel;
                d.unit = "mm";
            }
            std::ostringstream oss;
            oss.setf(std::ios::fixed);
            oss.precision(2);
            oss << d.value << " " << d.unit;
            d.label = oss.str();
        }
    };

    for (auto& sheet : doc.sheets) {
        for (auto& view : sheet.views) {
            if (view.type == DrawingViewType::Orthographic) {
                auto proj = ProjectOrthographic(updatedModel, view.orthoView, edgeSamples);
                if (!proj) return kernel::Result<bool>::Failure(proj.error);
                view.geometry = std::move(proj.value);
            } else if (view.type == DrawingViewType::Section) {
                auto proj = ProjectSectionView(updatedModel, view.sectionPlane, edgeSamples);
                if (!proj) return kernel::Result<bool>::Failure(proj.error);
                view.geometry = std::move(proj.value);
            }
        }
        // Second pass for Detail views referencing updated parent views.
        for (auto& view : sheet.views) {
            if (view.type == DrawingViewType::Detail) {
                for (const auto& parent : sheet.views) {
                    if (parent.id == view.parentViewId) {
                        auto det = ProjectDetailView(
                            parent.geometry, view.detailCenter, view.detailRadius, view.scale);
                        if (!det) return kernel::Result<bool>::Failure(det.error);
                        view.geometry = std::move(det.value);
                        break;
                    }
                }
            }
            view.centerlines = BuildCenterlines(view.geometry);
            refreshDims(view);
        }
    }
    return kernel::Result<bool>::Success(true);
}

kernel::Result<bool> IoPipeline::ExportMultiSheetPdf2D(
    const DrawingDocument& doc,
    const std::filesystem::path& path) {
    if (doc.sheets.empty()) {
        return kernel::Result<bool>::Failure("ExportMultiSheetPdf2D: document has no sheets");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    for (const auto& sheet : doc.sheets) {
        // PDF pages must measure between 3 and 14400 points (about 1 mm to 5 m).
        const auto fits = [](double mm) {
            return mm * kPdfPointsPerMm >= 3.0 && mm * kPdfPointsPerMm <= 14400.0;
        };
        if (!fits(sheet.widthMm) || !fits(sheet.heightMm)) {
            return kernel::Result<bool>::Failure("ExportMultiSheetPdf2D: sheet size is out of range");
        }
    }
    HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (!pdf) {
        return kernel::Result<bool>::Failure("ExportMultiSheetPdf2D: HPDF_New failed");
    }
    HPDF_Font bold = HPDF_GetFont(pdf, "Helvetica-Bold", nullptr);
    HPDF_Font regular = HPDF_GetFont(pdf, "Helvetica", nullptr);

    for (std::size_t sIdx = 0; sIdx < doc.sheets.size(); ++sIdx) {
        const auto& sheet = doc.sheets[sIdx];
        HPDF_Page page = HPDF_AddPage(pdf);
        HPDF_Page_SetWidth(page, static_cast<HPDF_REAL>(sheet.widthMm * kPdfPointsPerMm));
        HPDF_Page_SetHeight(page, static_cast<HPDF_REAL>(sheet.heightMm * kPdfPointsPerMm));
        const float pw = HPDF_Page_GetWidth(page);
        const float ph = HPDF_Page_GetHeight(page);

        // Border frame
        HPDF_Page_SetLineWidth(page, 1.0f);
        HPDF_Page_SetRGBStroke(page, 0.1f, 0.1f, 0.15f);
        HPDF_Page_Rectangle(page, 20.0f, 20.0f, pw - 40.0f, ph - 40.0f);
        HPDF_Page_Stroke(page);

        // Title block bottom-right
        const float tbW = 240.0f;
        const float tbH = 68.0f;
        const float tbX = pw - 20.0f - tbW;
        const float tbY = 20.0f;
        HPDF_Page_Rectangle(page, tbX, tbY, tbW, tbH);
        HPDF_Page_Stroke(page);
        HPDF_Page_BeginText(page);
        HPDF_Page_SetFontAndSize(page, bold, 11);
        HPDF_Page_TextOut(page, tbX + 8.0f, tbY + 50.0f, sheet.titleBlock.title.c_str());
        HPDF_Page_SetFontAndSize(page, regular, 8);
        const std::string line2 = "PN: " + sheet.titleBlock.partNumber +
                                  "  Rev: " + sheet.titleBlock.revision +
                                  "  Scale: " + sheet.titleBlock.scale;
        HPDF_Page_TextOut(page, tbX + 8.0f, tbY + 34.0f, line2.c_str());
        const std::string line3 = "Mat: " + sheet.titleBlock.material +
                                  "  Sheet " + std::to_string(sIdx + 1) +
                                  "/" + std::to_string(doc.sheets.size());
        HPDF_Page_TextOut(page, tbX + 8.0f, tbY + 18.0f, line3.c_str());
        HPDF_Page_EndText(page);

        // Draw views
        for (const auto& v : sheet.views) {
            const float ox = static_cast<float>(v.sheetPosition.u * kPdfPointsPerMm);
            const float oy = static_cast<float>(v.sheetPosition.v * kPdfPointsPerMm);
            const float sc = static_cast<float>(SheetScale(v) * kPdfPointsPerMm);
            auto drawPolys = [&](const std::vector<Polyline2D>& polys, float lw, bool dashed) {
                HPDF_Page_SetLineWidth(page, lw);
                if (dashed) {
                    const HPDF_REAL pat[2] = {3.0f, 2.0f};
                    HPDF_Page_SetDash(page, pat, 2, 0.0f);
                } else {
                    HPDF_Page_SetDash(page, nullptr, 0, 0.0f);
                }
                for (const auto& p : polys) {
                    if (p.points.size() < 2) continue;
                    HPDF_Page_MoveTo(page, ox + static_cast<float>(p.points[0].u) * sc,
                                     oy + static_cast<float>(p.points[0].v) * sc);
                    for (std::size_t i = 1; i < p.points.size(); ++i) {
                        HPDF_Page_LineTo(page, ox + static_cast<float>(p.points[i].u) * sc,
                                         oy + static_cast<float>(p.points[i].v) * sc);
                    }
                    HPDF_Page_Stroke(page);
                }
            };
            drawPolys(v.geometry.hiddenSharp, 0.4f, true);
            drawPolys(v.geometry.visibleSharp, 0.9f, false);
            drawPolys(v.geometry.visibleOutline, 1.0f, false);

            HPDF_Page_SetDash(page, nullptr, 0, 0.0f);
            HPDF_Page_BeginText(page);
            HPDF_Page_SetFontAndSize(page, bold, 9);
            HPDF_Page_TextOut(page, ox, oy - 14.0f, v.label.c_str());
            for (const auto& d : v.dimensions) {
                HPDF_Page_SetFontAndSize(page, regular, 8);
                HPDF_Page_TextOut(page, ox + static_cast<float>(d.textPos.u) * sc,
                                  oy + static_cast<float>(d.textPos.v) * sc,
                                  d.label.c_str());
            }
            HPDF_Page_EndText(page);
        }
    }

    const HPDF_STATUS st = HPDF_SaveToFile(pdf, path.string().c_str());
    HPDF_Free(pdf);
    return (st == HPDF_OK)
               ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportMultiSheetPdf2D: HPDF_SaveToFile failed");
}

kernel::Result<bool> IoPipeline::ExportDrawingSheetSvg(
    const DrawingSheet& sheet,
    const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportDrawingSheetSvg: unable to open output file");
    }
    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << sheet.widthMm << "mm\" height=\""
        << sheet.heightMm << "mm\" viewBox=\"0 0 "
        << sheet.widthMm << ' ' << sheet.heightMm << "\">\n"
        << "  <rect x=\"5\" y=\"5\" width=\"" << (sheet.widthMm - 10.0)
        << "\" height=\"" << (sheet.heightMm - 10.0) << "\" fill=\"none\" stroke=\"#0f172a\" stroke-width=\"0.6\"/>\n";

    // Sheet and view coordinates have Y pointing up; SVG has Y pointing down. The Y values
    // are negated one by one, because a mirrored group would also mirror the text.
    for (const auto& v : sheet.views) {
        ofs << "  <g transform=\"translate(" << v.sheetPosition.u << ',' << (sheet.heightMm - v.sheetPosition.v)
            << ") scale(" << SheetScale(v) << ")\">\n";
        for (const auto& p : v.geometry.visibleSharp) {
            if (p.points.size() < 2) continue;
            ofs << "    <polyline fill=\"none\" stroke=\"#000\" stroke-width=\"0.4\" points=\"";
            for (const auto& pt : p.points) ofs << pt.u << ',' << -pt.v << ' ';
            ofs << "\"/>\n";
        }
        for (const auto& cl : v.centerlines) {
            ofs << "    <line x1=\"" << cl.start.u << "\" y1=\"" << -cl.start.v
                << "\" x2=\"" << cl.end.u << "\" y2=\"" << -cl.end.v
                << "\" stroke=\"#dc2626\" stroke-width=\"0.25\" stroke-dasharray=\"4,1.5,0.8,1.5\"/>\n";
        }
        for (const auto& d : v.dimensions) {
            ofs << "    <text x=\"" << d.textPos.u << "\" y=\"" << -d.textPos.v
                << "\" font-size=\"4\" fill=\"#1d4ed8\">" << EscapeXml(d.label) << "</text>\n";
        }
        ofs << "  </g>\n";
    }
    ofs << "  <text x=\"" << (sheet.widthMm - 110.0) << "\" y=\"" << (sheet.heightMm - 12.0)
        << "\" font-size=\"5\" fill=\"#0f172a\">" << EscapeXml(sheet.titleBlock.title)
        << " | Rev " << EscapeXml(sheet.titleBlock.revision) << "</text>\n"
        << "</svg>\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<bool> IoPipeline::ExportDrawingSheetDxf(
    const DrawingSheet& sheet,
    const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportDrawingSheetDxf: unable to open output file");
    }
    ofs << kDxfMillimetreHeader << "0\nSECTION\n2\nENTITIES\n";
    for (const auto& v : sheet.views) {
        const auto ox = v.sheetPosition.u;
        const auto oy = v.sheetPosition.v;
        const auto sc = SheetScale(v);
        auto writePolys = [&](const char* layer, const std::vector<Polyline2D>& polys) {
            for (const auto& p : polys) {
                for (std::size_t i = 0; i + 1 < p.points.size(); ++i) {
                    ofs << "0\nLINE\n8\n" << layer << '\n'
                        << "10\n" << (ox + p.points[i].u * sc) << "\n20\n" << (oy + p.points[i].v * sc) << "\n30\n0.0\n"
                        << "11\n" << (ox + p.points[i + 1].u * sc) << "\n21\n" << (oy + p.points[i + 1].v * sc) << "\n31\n0.0\n";
                }
            }
        };
        writePolys("VISIBLE", v.geometry.visibleSharp);
        writePolys("HIDDEN", v.geometry.hiddenSharp);
        for (const auto& cl : v.centerlines) {
            ofs << "0\nLINE\n8\nCENTERLINE\n"
                << "10\n" << (ox + cl.start.u * sc) << "\n20\n" << (oy + cl.start.v * sc) << "\n30\n0.0\n"
                << "11\n" << (ox + cl.end.u * sc) << "\n21\n" << (oy + cl.end.v * sc) << "\n31\n0.0\n";
        }
        for (const auto& d : v.dimensions) {
            ofs << "0\nTEXT\n8\nDIMENSION\n"
                << "10\n" << (ox + d.textPos.u * sc) << "\n20\n" << (oy + d.textPos.v * sc) << "\n30\n0.0\n"
                << "40\n3.5\n1\n" << d.label << '\n';
        }
    }
    ofs << "0\nENDSEC\n0\nEOF\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

} // namespace spark3d::io
