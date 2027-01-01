#include "text_shape.hpp"

#include <vtkCellArray.h>
#include <vtkContourTriangulator.h>
#include <vtkIdList.h>
#include <vtkNew.h>
#include <vtkPath.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkTextProperty.h>
#include <vtkTextRenderer.h>
#include <vtkVectorText.h>

#include <algorithm>

namespace spark3d::viewport {

using kernel::Vec2;

namespace {

constexpr int kDotsPerInch = 72;    // A font size in points is then one in units.
constexpr int kPiecesOfCurve = 5;   // Each bend of a letter has several curves.
constexpr double kHeightOfH = 0.72; // Of a capital letter, as a share of the font size

using Loop = std::vector<Vec2>;

/// The closed lines around the letters and around the holes in them.
std::vector<Loop> LoopsOf(vtkPath* outline) {
    std::vector<Loop> loops;
    auto* points = outline->GetPoints();
    auto* codes = outline->GetCodes();
    const vtkIdType count = points ? points->GetNumberOfPoints() : 0;
    const auto at = [&](vtkIdType i) {
        std::array<double, 3> p{};
        points->GetPoint(i, p.data());
        return Vec2{p[0], p[1]};
    };
    const auto curve = [&](const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
        for (int i = 1; i <= kPiecesOfCurve; ++i) {
            const double t = static_cast<double>(i) / kPiecesOfCurve;
            const double s = 1.0 - t;
            const auto mix = [&](double p, double q, double r, double e) { return s * s * s * p + 3.0 * s * s * t * q + 3.0 * s * t * t * r + t * t * t * e; };
            loops.back().push_back({mix(a.u, b.u, c.u, d.u), mix(a.v, b.v, c.v, d.v)});
        }
    };
    for (vtkIdType i = 0; i < count;) {
        const auto code = static_cast<int>(codes->GetValue(i));
        if (code == vtkPath::MOVE_TO || loops.empty()) {
            loops.push_back({at(i)});
            ++i;
            continue;
        }
        const Vec2 from = loops.back().back();
        if (code == vtkPath::CONIC_CURVE && i + 1 < count) {
            const Vec2 pull = at(i);
            const Vec2 to = at(i + 1);
            const auto toward = [&](const Vec2& end) { return Vec2{(end.u + 2.0 * pull.u) / 3.0, (end.v + 2.0 * pull.v) / 3.0}; };
            curve(from, toward(from), toward(to), to);
            i += 2;
        } else if (code == vtkPath::CUBIC_CURVE && i + 2 < count) {
            curve(from, at(i), at(i + 1), at(i + 2));
            i += 3;
        } else {
            loops.back().push_back(at(i));
            ++i;
        }
    }
    return loops;
}

/// Adds the triangles of `mesh`, with its points made larger by `scale`.
void Append(TextShape& shape, vtkPolyData* mesh, double scale) {
    const auto first = static_cast<int>(shape.points.size());
    for (vtkIdType i = 0; i < mesh->GetNumberOfPoints(); ++i) {
        std::array<double, 3> p{};
        mesh->GetPoint(i, p.data());
        shape.points.push_back({p[0] * scale, p[1] * scale});
        shape.width = std::max(shape.width, p[0] * scale);
    }
    vtkNew<vtkIdList> corners;
    auto* polys = mesh->GetPolys();
    for (polys->InitTraversal(); polys->GetNextCell(corners) != 0;) {
        for (vtkIdType i = 2; i < corners->GetNumberOfIds(); ++i) {
            shape.triangles.push_back({first + static_cast<int>(corners->GetId(0)), first + static_cast<int>(corners->GetId(i - 1)),
                                       first + static_cast<int>(corners->GetId(i))});
        }
    }
}

/// VTK puts the lowest part of letters such as "g" at zero. This is how far the base line is above it.
double BaseLine(vtkTextRenderer* fonts, vtkTextProperty* style) {
    vtkNew<vtkPath> outline;
    const bool isDrawn = fonts->StringToPath(style, "H", outline, kDotsPerInch);
    return isDrawn && outline->GetNumberOfPoints() > 0 ? outline->GetBounds()[2] : 0.0;
}

/// Fills the area between the loops.
void Fill(TextShape& shape, const std::vector<Loop>& loops) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    for (auto loop : loops) {
        const auto isSame = [](const Vec2& a, const Vec2& b) { return a.u == b.u && a.v == b.v; };
        loop.erase(std::unique(loop.begin(), loop.end(), isSame), loop.end());
        while (loop.size() > 1 && isSame(loop.front(), loop.back())) {
            loop.pop_back();
        }
        if (loop.size() < 3) {
            continue;
        }
        const vtkIdType first = points->GetNumberOfPoints();
        lines->InsertNextCell(static_cast<int>(loop.size()) + 1);
        for (const auto& p : loop) {
            lines->InsertCellPoint(points->InsertNextPoint(p.u, p.v, 0.0));
        }
        lines->InsertCellPoint(first);
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetLines(lines);
    vtkNew<vtkContourTriangulator> filler;
    filler->SetInputData(data);
    filler->TriangulationErrorDisplayOff(); // It only misses triangles that are too small to see.
    filler->Update();
    Append(shape, filler->GetOutput(), 1.0);
}

} // namespace

TextShape ShapeOfText(const std::string& text, int fontSize, bool isBold) {
    TextShape shape;
    vtkNew<vtkTextProperty> style;
    style->SetFontFamilyToArial();
    style->SetFontSize(fontSize);
    style->SetBold(isBold ? 1 : 0);
    style->SetJustificationToLeft();
    style->SetVerticalJustificationToBottom();
    style->UseTightBoundingBoxOff();
    vtkNew<vtkPath> outline;
    auto* fonts = vtkTextRenderer::GetInstance();
    if (fonts && fonts->StringToPath(style, text, outline, kDotsPerInch)) {
        Fill(shape, LoopsOf(outline));
        const double below = BaseLine(fonts, style);
        for (auto& p : shape.points) {
            p.v -= below;
        }
        std::array<int, 4> box{};
        if (fonts->GetBoundingBox(style, text, box.data(), kDotsPerInch)) {
            shape.width = std::max(shape.width, static_cast<double>(box[1] - box[0]));
        }
    }
    if (shape.triangles.empty()) { // Plain letters that need no font are better than none.
        vtkNew<vtkVectorText> letters;
        letters->SetText(text.c_str());
        letters->Update();
        Append(shape, letters->GetOutput(), kHeightOfH * fontSize);
    }
    return shape;
}

} // namespace spark3d::viewport
