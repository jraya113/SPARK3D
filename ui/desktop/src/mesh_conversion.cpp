#include "mesh_conversion.hpp"

#include "background_work.hpp"
#include "model_file_parts.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QGuiApplication>
#include <QLocale>

#include <algorithm>
#include <limits>

namespace spark3d::ui::desktop {

using namespace detail;

QString DescribeGaps(const kernel::ClosedGaps& gaps, document::LengthUnit unit) {
    return gaps.count == 0 ? QString()
                           : QLatin1Char(' ') + Tr("Gaps closed: %1. The largest was %2 wide.")
                                                    .arg(gaps.count)
                                                    .arg(viewport::LengthText(gaps.largest, unit, 1));
}

SimplifyInputs AddSimplify(ParameterDialog& dlg, std::size_t triangles, bool on) {
    constexpr int kFewest = 100;
    if (triangles <= static_cast<std::size_t>(kFewest)) {
        return {};
    }
    const int all = static_cast<int>(std::min<std::size_t>(triangles, std::numeric_limits<int>::max()));
    SimplifyInputs out;
    out.on = dlg.AddCheck(QStringLiteral("simplify"), Tr("Simplify"), on);
    out.triangles = dlg.AddCount(QStringLiteral("triangles"), Tr("Triangles to keep:"), std::min(kUsualTriangles, all),
                                 kFewest, all);
    out.triangles->setGroupSeparatorShown(true);
    out.triangles->setSingleStep(500);
    out.triangles->setEnabled(on);
    QObject::connect(out.on, &QCheckBox::toggled, out.triangles, &QWidget::setEnabled);
    return out;
}

QString DescribeTooManyFaces(std::size_t faces) {
    return faces <= kernel::kMaxFacesOfMeshSolid
               ? QString()
               : Tr("A solid would have about %1 faces, and the limit is %2.")
                     .arg(QLocale().toString(static_cast<qulonglong>(faces)),
                          QLocale().toString(static_cast<qulonglong>(kernel::kMaxFacesOfMeshSolid)));
}

QString DescribeSimplified(std::size_t before, std::size_t after) {
    return Tr(" Simplified from %1 to %2 triangles.")
        .arg(QLocale().toString(static_cast<qulonglong>(before)), QLocale().toString(static_cast<qulonglong>(after)));
}

bool BuildSolids(QWidget* parent, const QString& title, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& build) {
    constexpr std::size_t kQuick = 10000;
    if (triangles > kQuick) {
        return RunInBackground(parent, title, Tr("Turning the mesh into a solid…"), QStringLiteral("meshToSolidProgress"), build);
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    build(std::atomic<bool>(false));
    QGuiApplication::restoreOverrideCursor();
    return true;
}

} // namespace spark3d::ui::desktop
