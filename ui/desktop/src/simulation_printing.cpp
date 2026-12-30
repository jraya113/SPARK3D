#include "file_path.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/io/slicer_project.hpp"
#include "spark3d/simulation/optimize_print.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <chrono>
#include <future>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using simulation::StudyKind;

namespace {

constexpr std::size_t kMostDirections = 8;

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QString Percent(double share) {
    return QLocale().toString(100.0 * share, 'f', 0);
}

/// "Z" or "-X", or the three parts of a slanted direction.
QString NameOf(const Vec3& v) {
    const std::array parts{v.x, v.y, v.z};
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(parts[i]) > 0.9999) {
            return (parts[i] < 0.0 ? QStringLiteral("-") : QString()) + QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
        }
    }
    const auto text = [](double value) { return QLocale().toString(value, 'f', 2); };
    return QStringLiteral("(%1, %2, %3)").arg(text(v.x), text(v.y), text(v.z));
}

io::SlicerPattern PatternFor(simulation::InfillPattern pattern) {
    switch (pattern) {
    case simulation::InfillPattern::Grid: return io::SlicerPattern::Grid;
    case simulation::InfillPattern::Lines: return io::SlicerPattern::Lines;
    case simulation::InfillPattern::Triangles: return io::SlicerPattern::Triangles;
    case simulation::InfillPattern::Cubic: return io::SlicerPattern::Cubic;
    case simulation::InfillPattern::Gyroid: return io::SlicerPattern::Gyroid;
    case simulation::InfillPattern::Honeycomb: return io::SlicerPattern::Honeycomb;
    }
    return io::SlicerPattern::Grid;
}

} // namespace

void Simulation::OnPrintDirection() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->kind != StudyKind::Stress || !study->printing.on) {
        workspace_.Refuse(tr("This compares the stress between the layers. Use a stress study, and turn on 3D Printing."));
        return;
    }
    const auto* solved = CurrentResult();
    if (!solved || IsOutOfDate(study->id)) {
        workspace_.Refuse(tr("Press Simulate first, so that the stress is known."));
        return;
    }
    const auto shape = workspace_.session_.GetBodyShape(study->bodyId);
    auto directions = shape ? simulation::RankDirections(solved->result, shape.value) : std::vector<simulation::PrintDirection>();
    if (directions.empty()) {
        workspace_.Refuse(tr("The body has no flat face to lie on the print bed. Choose the direction in 3D Printing."));
        return;
    }
    if (directions.size() > kMostDirections) {
        directions.resize(kMostDirections);
    }
    QStringList names;
    for (const auto& d : directions) {
        names << tr("%1 up: %2 % between layers, %3 high").arg(NameOf(d.up), Percent(d.layerUse), viewport::LengthText(d.height, workspace_.Unit(), 0));
    }
    ParameterDialog panel(tr("Best Direction"), &workspace_);
    auto* choice = panel.AddChoice(QStringLiteral("printDirection"), tr("Direction:"), names);
    panel.AddNote(QStringLiteral("directionNote"))
        ->setText(tr("The strongest comes first. At 100 % between layers, they come apart. Estimated from the last results, so simulate again after a change."));
    const bool accepted = panel.Run();
    const auto up = directions.at(static_cast<std::size_t>(std::max(0, choice->currentIndex()))).up;
    EndPanel();
    if (accepted) {
        study->printing.up = up;
        study->printing.denser = {}; // The load on the infill changes.
        Store(std::move(*study), 0, tr("The part is printed with %1 up. Press Simulate to check it.").arg(NameOf(up)));
    }
}

void Simulation::OnReinforce() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    const auto& printing = study->printing;
    if (study->kind != StudyKind::Stress || !printing.on || printing.IsSolid()) {
        workspace_.Refuse(tr("This needs a stress study of a printed part. Set its infill below 100 % in 3D Printing."));
        return;
    }
    if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
        workspace_.Refuse(tr("%1.").arg(Text(missing)));
        return;
    }
    simulation::ReinforceOptions options;
    {
        ParameterDialog panel(tr("Reinforce"), &workspace_);
        auto* safety = panel.AddNumber(QStringLiteral("safety"), tr("Safety factor:"), {}, options.safety, 1.0, 10.0, 2);
        auto* densest = panel.AddNumber(QStringLiteral("densest"), tr("Densest infill:"), tr(" %"), 100.0 * options.densest, 10.0, 90.0, 0);
        auto* walls = panel.AddCheck(QStringLiteral("thickerWalls"), tr("Make the walls thicker where that helps more"), true);
        panel.AddNote(QStringLiteral("reinforceNote"))->setText(tr("This solves the study several times. It can take ten times as long as Simulate."));
        panel.SetCheck([&]() {
            return densest->value() < 100.0 * printing.infill + 5.0 ? tr("The densest infill must be higher than the infill of the part.") : QString();
        });
        const bool accepted = panel.Run();
        options.safety = safety->value();
        options.densest = densest->value() / 100.0;
        options.thickerWalls = walls->isChecked();
        EndPanel();
        if (!accepted) {
            return;
        }
    }
    auto request = RequestFor(*study);
    if (!request) {
        return;
    }
    std::atomic<bool> cancelled = false;
    std::atomic<int> round = 0;
    request->cancel = &cancelled;
    options.onRound = [&round](int now, int) { round = now; };
    auto work = std::async(std::launch::async, [&]() { return simulation::ReinforceInfill(*request, options); });
    ShowProgress(
        tr("Reinforce"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        [&]() { return round == 0 ? tr("Calculating the stress…") : tr("Round %1 of %2: trying thicker walls and denser infill…").arg(round.load()).arg(options.mostRounds); });
    auto found = work.get();
    if (!found) {
        workspace_.Refuse(found.error.empty() ? tr("The simulation was cancelled.") : tr("%1.").arg(Text(found.error)));
        return;
    }
    auto& better = found.value;
    const double wallBefore = printing.wall;
    study->printing = better.result.study.printing;
    const bool changed = better.safetyAfter > better.safetyBefore;
    const bool safe = better.safetyAfter >= options.safety;
    const auto number = [](double value) { return QLocale().toString(value, 'f', 1); };
    const QString before = number(better.safetyBefore);
    const QString after = number(better.safetyAfter);
    const QString weights = tr("It weighs %1 g instead of %2 g.").arg(number(1000.0 * better.result.massKg), number(1000.0 * better.massBefore));
    QStringList changes;
    if (study->printing.wall > wallBefore) {
        changes << tr("walls of %1").arg(viewport::LengthText(study->printing.wall, workspace_.Unit()));
    }
    if (!study->printing.denser.IsEmpty()) {
        changes << tr("denser infill where it helps most");
    }
    const int id = study->id;
    results_[id] = {std::move(better.result), {request->shape.Impl()}, {}, {}};
    {
        const QSignalBlocker quiet(show_);
        show_->setChecked(true);
    }
    workspace_.ClearError();
    Store(std::move(*study), 0, {});
    if (!safe) {
        workspace_.Refuse(tr("More plastic is not enough. The safety factor went from %1 to %2. Make the part itself thicker, or print it in another direction.").arg(before, after));
    } else if (!changed) {
        emit workspace_.StatusMessage(tr("The part is strong enough. Its safety factor is %1.").arg(before));
    } else {
        emit workspace_.StatusMessage(tr("The safety factor went from %1 to %2, with %3. %4").arg(before, after, changes.join(tr(" and ")), weights));
    }
}

void Simulation::OnSaveForSlicer() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    const auto& printing = study->printing;
    if (!printing.on) {
        workspace_.Refuse(tr("Say how the body is printed in 3D Printing first."));
        return;
    }
    const auto shape = workspace_.session_.GetBodyShape(study->bodyId);
    if (!shape) {
        workspace_.Refuse(tr("The body of this study no longer exists. Choose another one with Edit Study."));
        return;
    }
    ParameterDialog panel(tr("Save for Slicer"), &workspace_);
    auto* choice = panel.AddChoice(QStringLiteral("slicer"), tr("Slicer:"), {QStringLiteral("PrusaSlicer"), tr("OrcaSlicer or Bambu Studio"), QStringLiteral("Cura")});
    panel.AddNote(QStringLiteral("slicerNote"))->setText(tr("The 3MF file has the part as it lies on the print bed, its infill and its walls."));
    const bool accepted = panel.Run();
    const auto slicer = static_cast<io::Slicer>(std::max(0, choice->currentIndex()));
    EndPanel();
    if (!accepted) {
        return;
    }
    const QString file = files::SaveFileName(&workspace_, tr("Save for Slicer"), Text(study->bodyId) + QStringLiteral(".3mf"), tr("3MF File (*.3mf)"));
    if (file.isEmpty()) {
        return;
    }

    io::SlicerProject project;
    project.name = study->bodyId;
    project.body = io::SurfaceForPrinting(shape.value);
    project.infill = std::min(1.0, printing.infill);
    project.pattern = PatternFor(printing.pattern);
    project.infillAngle = printing.infillAngle;
    project.wall = printing.wall;
    project.topAndBottom = printing.topAndBottom;
    for (std::size_t level = 1; !printing.IsSolid() && level <= printing.denser.densities.size(); ++level) {
        auto surface = simulation::SurfaceOf(printing.denser, level);
        if (surface.triangles.empty()) {
            break;
        }
        // Without places of its own, the next level covers this one.
        const auto& levels = printing.denser.levels;
        if (std::find(levels.begin(), levels.end(), level) == levels.end()) {
            continue;
        }
        project.regions.push_back({{std::move(surface.points), std::move(surface.triangles)}, printing.denser.densities[level - 1]});
    }
    // As the part stands on the bed
    const auto axes = simulation::PrintAxes(printing.up);
    const auto turn = [&axes](std::vector<Vec3>& points) {
        for (auto& p : points) {
            const auto along = [&p](const Vec3& a) { return a.x * p.x + a.y * p.y + a.z * p.z; };
            p = {along(axes[0]), along(axes[1]), along(axes[2])};
        }
    };
    turn(project.body.points);
    for (auto& region : project.regions) {
        turn(region.space.points);
    }
    if (const auto written = io::WriteSlicerProject(project, slicer, ToPath(file)); !written) {
        workspace_.Refuse(tr("%1.").arg(Text(written.error)));
        return;
    }
    emit workspace_.StatusMessage(tr("Saved %1. Open it in the slicer and choose your printer there.").arg(ShownFile(file)));
}

} // namespace spark3d::ui::desktop
