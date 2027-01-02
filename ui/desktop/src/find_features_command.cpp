#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "background_work.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/viewport/measurement.hpp"

#ifdef SPARK3D_HAS_RECOGNITION
#include "spark3d/document/length_unit.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/recognition/scan_features.hpp"
#endif

#include <QLabel>

#include <atomic>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

#ifdef SPARK3D_HAS_RECOGNITION
QString ListOf(const recognition::FeatureCounts& counts) {
    QStringList lines;
    const auto add = [&lines](const QString& name, int count) {
        if (count > 0) {
            lines << QStringLiteral("%1: %2").arg(name).arg(count);
        }
    };
    add(DesktopWorkspace::tr("Extrusions"), counts.extrusions);
    add(DesktopWorkspace::tr("Turned bodies"), counts.revolutions);
    add(DesktopWorkspace::tr("Shells"), counts.shells);
    add(DesktopWorkspace::tr("Bent bars and pipes"), counts.sweeps);
    add(DesktopWorkspace::tr("Lofts"), counts.lofts);
    add(DesktopWorkspace::tr("Threads and coils"), counts.coils);
    add(DesktopWorkspace::tr("Pockets"), counts.pockets);
    add(DesktopWorkspace::tr("Holes"), counts.holes);
    add(DesktopWorkspace::tr("Fillets"), counts.fillets);
    add(DesktopWorkspace::tr("Chamfers"), counts.chamfers);
    add(DesktopWorkspace::tr("Patterns and mirrors"), counts.patterns);
    return lines.join(QLatin1Char('\n'));
}

QString TextOf(const recognition::Comparison& c, document::LengthUnit unit) {
    const auto row = [](const QString& name, const QString& before, const QString& after) {
        return DesktopWorkspace::tr("%1: %2, was %3").arg(name, after, before);
    };
    return QStringList{c.Matches() ? DesktopWorkspace::tr("The new part matches the original.")
                                   : DesktopWorkspace::tr("The new part differs from the original."),
                       row(DesktopWorkspace::tr("Volume"), viewport::VolumeText(c.originalVolume, unit, 2), viewport::VolumeText(c.rebuiltVolume, unit, 2)),
                       row(DesktopWorkspace::tr("Surface"), viewport::AreaText(c.originalArea, unit, 2), viewport::AreaText(c.rebuiltArea, unit, 2)),
                       DesktopWorkspace::tr("Largest gap: %1").arg(viewport::LengthText(c.largestGap, unit, 4))}
        .join(QLatin1Char('\n'));
}

QString TextOf(const recognition::ScanRecognition& scan, document::LengthUnit unit) {
    const auto& c = scan.found.comparison;
    QStringList lines{DesktopWorkspace::tr("Volume: %1, was %2").arg(viewport::VolumeText(c.rebuiltVolume, unit, 2), viewport::VolumeText(c.originalVolume, unit, 2)),
                      DesktopWorkspace::tr("Largest gap to the solid: %1").arg(viewport::LengthText(c.largestGap, unit, 4))};
    if (scan.fromScan >= 0.0) {
        lines << DesktopWorkspace::tr("98 % of the scan is within %1 of the new part.").arg(viewport::LengthText(scan.fromScan, unit, 3));
    }
    lines << QString() << DesktopWorkspace::tr("The surfaces of the scan are not needed any more and go away. The scan stays.");
    return lines.join(QLatin1Char('\n'));
}
#endif

} // namespace

void DesktopWorkspace::OnFindFeatures() {
#ifdef SPARK3D_HAS_RECOGNITION
    // Beside a scan there is mostly one body that this can work on.
    const auto isMesh = [this](const std::string& id) {
        const auto shape = session_.GetBodyShape(id);
        return shape && kernel::IsMesh(shape.value);
    };
    std::vector<std::string> fitting;
    if (selection_.kind == viewport::SelectionKind::None) {
        for (const auto& each : session_.ListBodies()) {
            if (!recognition::ScanSolidOf(session_, each.id).empty() || (!recognition::ImportOf(session_, each.id).empty() && !isMesh(each.id))) {
                fitting.push_back(each.id);
            }
        }
    }
    const auto body = fitting.size() == 1 ? std::optional(fitting.front()) : TargetBody(tr("Select the imported part"));
    if (!body) {
        return;
    }
    if (isMesh(*body)) {
        Refuse(tr("This body is a mesh. Make a solid from it first, with Fit Surfaces and Make Solid."));
        return;
    }
    const std::string import = recognition::ImportOf(session_, *body);
    const std::string scanSolid = import.empty() ? recognition::ScanSolidOf(session_, *body) : std::string();
    if (import.empty() && scanSolid.empty()) {
        Refuse(tr("This body was made here and already has its features. Select a part that was imported from a file or made from a scan."));
        return;
    }

    const QString title = tr("Find Features");
    auto found = kernel::Result<recognition::Recognition>::Failure("Cancelled");
    auto fromScan = kernel::Result<recognition::ScanRecognition>::Failure("Cancelled");
    recognition::ScanRecognitionOptions options;
    if (Unit() == document::LengthUnit::Inch) {
        options.roundTo = {25.4 / 2, 25.4 / 4, 25.4 / 8, 25.4 / 16, 25.4 / 32, 0.254, 0.0254};
    }
    if (!RunInBackground(this, title, tr("Finding the features of the part…"), QStringLiteral("findFeaturesProgress"), [&](const std::atomic<bool>& canceled) {
            if (scanSolid.empty()) {
                found = recognition::RecognizeImport(session_, import, &canceled);
            } else {
                options.cancelled = &canceled;
                fromScan = recognition::RecognizeScan(session_, scanSolid, options);
            }
        })) {
        emit StatusMessage(tr("Cancelled. Nothing was changed."));
        return;
    }
    if (scanSolid.empty() ? !found : !fromScan) {
        Refuse(QString::fromStdString(scanSolid.empty() ? found.error : fromScan.error));
        return;
    }
    const auto& result = scanSolid.empty() ? found.value : fromScan.value.found;

    {
        ParameterDialog panel(title, this);
        panel.AddNote(QStringLiteral("foundFeatures"))->setText(ListOf(result.counts));
        panel.SetSection(ParameterDialog::Section::Output);
        QString text = scanSolid.empty() ? TextOf(result.comparison, Unit()) : TextOf(fromScan.value, Unit());
        if (!result.complete) {
            text += QStringLiteral("\n\n") + tr("Part of the shape could not be explained. It stays as a fixed shape at the "
                                                "start of the history.");
        }
        panel.AddNote(QStringLiteral("comparison"))->setText(text);
        if (!panel.Run()) {
            emit StatusMessage(tr("Nothing was changed."));
            return;
        }
    }
    document::CommandResult replaced;
    if (scanSolid.empty()) {
        replaced = recognition::UseFeatures(session_, import, result);
    } else {
        const auto changed = session_.Copy();
        replaced = recognition::UseScanFeatures(*changed, fromScan.value);
        if (replaced.ok) {
            replaced = session_.Adopt("Find Features", *changed);
        }
    }
    if (replaced.ok) {
        Select({}); // The faces have new names.
    }
    Report(replaced, (scanSolid.empty() ? tr("Replaced the import with %1 features.") : tr("Replaced the solid of the scan with %1 features.")).arg(result.features.size()));
#else
    Refuse(tr("This build cannot find features."));
#endif
}

} // namespace spark3d::ui::desktop
