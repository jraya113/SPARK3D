#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "background_work.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/viewport/measurement.hpp"

#ifdef SPARK3D_HAS_RECOGNITION
#include "spark3d/recognition/feature_recognition.hpp"
#endif

#include <QLabel>

#include <atomic>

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
    add(DesktopWorkspace::tr("Pockets"), counts.pockets);
    add(DesktopWorkspace::tr("Holes"), counts.holes);
    add(DesktopWorkspace::tr("Fillets"), counts.fillets);
    add(DesktopWorkspace::tr("Chamfers"), counts.chamfers);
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
#endif

} // namespace

void DesktopWorkspace::OnFindFeatures() {
#ifdef SPARK3D_HAS_RECOGNITION
    const auto body = TargetBody(tr("Select the imported part"));
    if (!body) {
        return;
    }
    const std::string import = recognition::ImportOf(session_, *body);
    if (import.empty()) {
        Refuse(tr("This body was made here and already has its features. Select a part that was imported from a file."));
        return;
    }

    auto found = kernel::Result<recognition::Recognition>::Failure("Cancelled");
    if (!RunInBackground(this, tr("Find Features"), tr("Finding the features of the part…"), QStringLiteral("findFeaturesProgress"),
                         [&](const std::atomic<bool>& canceled) { found = recognition::RecognizeImport(session_, import, &canceled); })) {
        emit StatusMessage(tr("Cancelled. Nothing was changed."));
        return;
    }
    if (!found) {
        Refuse(QString::fromStdString(found.error));
        return;
    }

    {
        ParameterDialog panel(tr("Find Features"), this);
        panel.AddNote(QStringLiteral("foundFeatures"))->setText(ListOf(found.value.counts));
        panel.SetSection(ParameterDialog::Section::Output);
        QString result = TextOf(found.value.comparison, Unit());
        if (!found.value.complete) {
            result += QStringLiteral("\n\n") + tr("Part of the shape could not be explained. It stays as a fixed shape at the "
                                                  "start of the history.");
        }
        panel.AddNote(QStringLiteral("comparison"))->setText(result);
        if (!panel.Run()) {
            emit StatusMessage(tr("Nothing was changed."));
            return;
        }
    }
    const auto replaced = session_.ReplaceFeature(import, found.value.features);
    if (replaced.ok) {
        Select({}); // The faces have new names.
    }
    Report(replaced, tr("Replaced the import with %1 features.").arg(found.value.features.size()));
#else
    Refuse(tr("This build cannot find features."));
#endif
}

} // namespace spark3d::ui::desktop
