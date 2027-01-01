// Work instructions as a web page, a PDF and a video.
#include "spark3d/presentation/presentation_engine.hpp"

#include "embedded_model.hpp"
#include "presentation_json.hpp"
#include "spark3d/io/detail/pdf_file.hpp"
#include "spark3d/process/process_runner.hpp"

#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <random>
#include <string>
#include <vector>

namespace spark3d::presentation {

using json = nlohmann::json;

namespace {

std::string EscapeHtml(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

/// Serializes JSON so that it can sit inside an HTML <script> element. '<' only ever
/// occurs inside JSON strings, so escaping it keeps the data identical while making
/// "</script>" and "<!--" impossible. Invalid UTF-8 is replaced instead of throwing.
std::string JsonForScript(const json& j) {
    const std::string text = j.dump(-1, ' ', false, json::error_handler_t::replace);
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '<') {
            out += "\\u003c";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

/// Random value that ties the page's own script to its Content-Security-Policy.
std::string MakeCspNonce() {
    static constexpr char kHex[] = "0123456789abcdef";
    std::random_device rd;
    std::string out;
    out.reserve(32);
    for (int word = 0; word < 4; ++word) {
        const std::uint32_t bits = static_cast<std::uint32_t>(rd());
        for (int nibble = 0; nibble < 8; ++nibble) {
            out.push_back(kHex[(bits >> (nibble * 4)) & 0xFU]);
        }
    }
    return out;
}

} // namespace

kernel::Result<bool> PresentationEngine::ExportInteractiveHtml(
    const PresentationDocument& doc,
    const io::AssemblyDocument& assembly,
    const std::filesystem::path& path,
    double linearDeflection) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }

    const auto model = EmbeddedModel(assembly, linearDeflection);
    if (!model) {
        return kernel::Result<bool>::Failure(model.error);
    }
    const std::string& glbB64 = model.value;

    const auto mbom = GenerateMbom(doc);
    const auto bop = GenerateBop(doc);
    const json docJson = DocToJson(doc);
    const std::string nonce = MakeCspNonce();

    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportInteractiveHtml: failed to open output file");
    }

    ofs << "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"UTF-8\">\n"
        << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        << "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; "
        << "style-src 'unsafe-inline'; script-src 'nonce-" << nonce
        << "'; base-uri 'none'; form-action 'none'\">\n"
        << "<title>" << EscapeHtml(doc.title) << "</title>\n"
        << "<style>body{font-family:system-ui,sans-serif;margin:0;background:#0f172a;color:#f8fafc;}"
        << "header{padding:14px 20px;background:#1e293b;display:flex;justify-content:space-between;align-items:center;}"
        << "main{padding:16px;max-width:1200px;margin:auto;}"
        << ".card{background:#1e293b;border-radius:10px;padding:16px;margin-bottom:14px;}"
        << "button{background:#2563eb;color:#fff;border:0;border-radius:8px;padding:10px 16px;margin-right:8px;font-weight:600;cursor:pointer;}"
        << "table{width:100%;border-collapse:collapse;font-size:13px;}th,td{padding:8px;border-bottom:1px solid #334155;text-align:left;}</style>\n"
        << "</head><body>\n"
        << "<header><div><strong>" << EscapeHtml(doc.title) << "</strong> (Rev " << EscapeHtml(doc.revision) << ")</div>"
        << "<div>Model data (GLB): " << (glbB64.empty() ? "none" : "embedded, not displayed") << "</div></header>\n"
        << "<main>\n"
        << "<div class=\"card\"><h3>Step-by-Step Instructions</h3>"
        << "<div id=\"stepView\"></div><div style=\"margin-top:12px;\">"
        << "<button id=\"prevBtn\">Prev</button>"
        << "<button id=\"nextBtn\">Next</button>"
        << "<span id=\"stepCounter\"></span></div></div>\n";

    ofs << "<div class=\"card\"><h3>MBOM</h3><table><tr><th>#</th><th>Part ID</th><th>Name</th><th>Material</th><th>Qty</th><th>First Step</th></tr>";
    for (const auto& r : mbom) {
        ofs << "<tr><td>" << r.itemNo << "</td><td>" << EscapeHtml(r.partId)
            << "</td><td>" << EscapeHtml(r.name) << "</td><td>" << EscapeHtml(r.material)
            << "</td><td>" << r.quantity << "</td><td>" << EscapeHtml(r.firstStepId) << "</td></tr>";
    }
    ofs << "</table></div>\n";

    ofs << "<div class=\"card\"><h3>Bill of Process (BOP)</h3><table><tr><th>Step</th><th>Title</th><th>Tools/Fixtures</th><th>Torque</th><th>Consumables</th></tr>";
    for (const auto& r : bop) {
        ofs << "<tr><td>" << r.stepNumber << "</td><td>" << EscapeHtml(r.title)
            << "</td><td>" << EscapeHtml(r.toolsAndFixtures) << "</td><td>" << EscapeHtml(r.torqueSpecs)
            << "</td><td>" << EscapeHtml(r.consumables) << "</td></tr>";
    }
    ofs << "</table></div>\n</main>\n"
        << "<script nonce=\"" << nonce << "\">\n"
        << "const SPARK3D_PRESENTATION = " << JsonForScript(docJson) << ";\n"
        << "const SPARK3D_GLB_BASE64 = \"" << glbB64 << "\";\n"
        << "let idx = 0;\n"
        << "function renderStep(){const s=SPARK3D_PRESENTATION.steps;const el=document.getElementById('stepView');"
        << "if(!s.length){el.textContent='No steps.';return;}const c=s[idx];"
        << "const h=document.createElement('h4');h.textContent=c.title;"
        << "const p=document.createElement('p');p.textContent=c.instructionText;"
        << "el.replaceChildren(h,p);"
        << "document.getElementById('stepCounter').textContent=(idx+1)+' / '+s.length;}\n"
        << "function nextStep(){if(idx+1<SPARK3D_PRESENTATION.steps.length){idx++;renderStep();}}\n"
        << "function prevStep(){if(idx>0){idx--;renderStep();}}\n"
        << "document.getElementById('prevBtn').addEventListener('click',prevStep);\n"
        << "document.getElementById('nextBtn').addEventListener('click',nextStep);\n"
        << "renderStep();\n</script></body></html>\n";
    ofs.close();
    return ofs ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportInteractiveHtml: the file could not be written completely");
}

kernel::Result<bool> PresentationEngine::ExportWorkInstructionPdf(
    const PresentationDocument& doc,
    const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (!pdf) {
        return kernel::Result<bool>::Failure("ExportWorkInstructionPdf: HPDF_New failed");
    }
    HPDF_Font bold = HPDF_GetFont(pdf, "Helvetica-Bold", nullptr);
    HPDF_Font regular = HPDF_GetFont(pdf, "Helvetica", nullptr);

    auto addHeader = [&](HPDF_Page page, const std::string& heading) {
        const float ph = HPDF_Page_GetHeight(page);
        HPDF_Page_BeginText(page);
        HPDF_Page_SetFontAndSize(page, bold, 16);
        HPDF_Page_SetRGBFill(page, 0.08f, 0.14f, 0.24f);
        HPDF_Page_TextOut(page, 40.0f, ph - 48.0f, heading.c_str());
        HPDF_Page_SetFontAndSize(page, regular, 10);
        HPDF_Page_TextOut(page, 40.0f, ph - 66.0f, ("Rev " + doc.revision).c_str());
        HPDF_Page_EndText(page);
    };

    // Cover + MBOM page
    HPDF_Page cover = HPDF_AddPage(pdf);
    HPDF_Page_SetSize(cover, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
    addHeader(cover, doc.title + " - MBOM");

    float y = HPDF_Page_GetHeight(cover) - 100.0f;
    HPDF_Page_BeginText(cover);
    HPDF_Page_SetFontAndSize(cover, regular, 10);
    for (const auto& row : GenerateMbom(doc)) {
        const std::string line =
            std::to_string(row.itemNo) + ". " + row.name + " [" + row.partId + "]  Qty: " +
            std::to_string(row.quantity) + "  Mat: " + row.material;
        HPDF_Page_TextOut(cover, 40.0f, y, line.c_str());
        y -= 16.0f;
        if (y < 60.0f) {
            break;
        }
    }
    HPDF_Page_EndText(cover);

    // One page per build step
    for (const auto& bop : GenerateBop(doc)) {
        HPDF_Page page = HPDF_AddPage(pdf);
        HPDF_Page_SetSize(page, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
        addHeader(page, "Step " + std::to_string(bop.stepNumber) + ": " + bop.title);

        float sy = HPDF_Page_GetHeight(page) - 104.0f;
        HPDF_Page_BeginText(page);
        HPDF_Page_SetFontAndSize(page, regular, 11);
        HPDF_Page_TextOut(page, 40.0f, sy, ("Action: " + bop.instruction).c_str());
        sy -= 22.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Tools / Fixtures: " + (bop.toolsAndFixtures.empty() ? "None" : bop.toolsAndFixtures)).c_str());
        sy -= 18.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Torque Specs: " + (bop.torqueSpecs.empty() ? "None" : bop.torqueSpecs)).c_str());
        sy -= 18.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Consumables: " + (bop.consumables.empty() ? "None" : bop.consumables)).c_str());
        HPDF_Page_EndText(page);
    }

    const bool saved = io::detail::SavePdf(pdf, path);
    HPDF_Free(pdf);
    return saved
               ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportWorkInstructionPdf: failed to write file");
}

kernel::Result<bool> PresentationEngine::ExportStepVideo(
    const PresentationDocument&,
    const std::filesystem::path& framesDir,
    const std::filesystem::path& outputPath,
    const VideoExportOptions& options) {
    if (!std::filesystem::exists(framesDir)) {
        return kernel::Result<bool>::Failure("ExportStepVideo: frames directory not found");
    }
    const std::string exe = options.ffmpegExe.empty() ? "ffmpeg" : process::PathToUtf8(options.ffmpegExe);
    const std::string codec = (options.format == "webm") ? "libvpx-vp9" : "libx264";
    const std::string pattern = process::PathToUtf8(framesDir / "frame_%04d.png");
    const std::vector<std::string> argv{
        exe,
        "-y",
        "-framerate", std::to_string(options.fps),
        "-i", pattern,
        "-vf", "scale=" + std::to_string(options.width) + ":" + std::to_string(options.height),
        "-c:v", codec,
        "-pix_fmt", "yuv420p",
        process::PathToUtf8(outputPath),
    };
    const int rc = process::RunProcess(argv);
    if (rc != 0) {
        return kernel::Result<bool>::Failure(
            "ExportStepVideo: ffmpeg exited with code " + std::to_string(rc) +
            " (ensure ffmpeg is installed on PATH)");
    }
    return kernel::Result<bool>::Success(true);
}

} // namespace spark3d::presentation
