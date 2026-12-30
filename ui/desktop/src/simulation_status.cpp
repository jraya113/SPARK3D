// How far each study is, and what can be done with it outside of its panels.
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"
#include "simulation.hpp"
#include "study_badge.hpp"

#include <QToolButton>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>

namespace spark3d::ui::desktop {

simulation::StudySurroundings Simulation::AroundOf(const Study& study) const {
    simulation::StudySurroundings around;
    around.hasFace = [this, &study](std::string_view key) { return FaceIndex(study, std::string(key)).has_value(); };
    around.hasBodies = [this, &study]() { return HasShape(study); };
    around.solving = solving_ != 0 && solving_ == study.id;
    around.hasResult = results_.contains(study.id);
    around.outOfDate = around.hasResult && IsOutOfDate(study.id);
    if (const auto failed = failures_.find(study.id);
        failed != failures_.end() && SameCalculation(failed->second.study, study) && failed->second.shapes == ShapesOf(study)) {
        around.failure = failed->second.reason;
    }
    return around;
}

simulation::Readiness Simulation::ReadinessOf(const Study& study) const {
    return simulation::ReadinessOf(study, AroundOf(study));
}

void Simulation::UpdateSolveButton() {
    if (!solve_) {
        return;
    }
    const auto* study = editor_.Get().Active();
    if (!study) { // The button starts a new one.
        solve_->setEnabled(true);
        solve_->setToolTip(solveTip_);
        return;
    }
    const auto readiness = ReadinessOf(*study);
    solve_->setEnabled(readiness.CanSolve());
    solve_->setToolTip(solveTip_ + QStringLiteral("<p>") + TextOf(readiness).toHtmlEscaped() + QStringLiteral("</p>"));
}

void Simulation::DeleteResults(int studyId) {
    results_.erase(studyId);
    failures_.erase(studyId);
    Changed();
    emit workspace_.StatusMessage(tr("Deleted the results. Simulate calculates them again."));
}

void Simulation::SuppressItem(int studyId, int itemId, bool on) {
    const auto* found = Find(studyId);
    if (!found) {
        return;
    }
    Study study = *found;
    const auto change = [&](auto& items) {
        const auto it = std::ranges::find_if(items, [itemId](const auto& item) { return item.id == itemId; });
        if (it == items.end()) {
            return false;
        }
        it->suppressed = on;
        const QString name = QString::fromStdString(it->name);
        Store(std::move(study), 0, on ? tr("%1 is left out of the calculation.").arg(name) : tr("%1 is part of the calculation again.").arg(name));
        return true;
    };
    if (!change(study.supports)) {
        change(study.loads);
    }
}

void Simulation::OnSaveInput() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (const auto readiness = ReadinessOf(*study); !readiness.CanSolve()) {
        workspace_.Refuse(TextOf(readiness));
        return;
    }
    auto request = RequestFor(*study);
    if (!request) {
        return;
    }
    std::atomic<bool> cancelled = false;
    request->cancel = &cancelled;
    auto work = std::async(std::launch::async, [&request]() { return simulation::WriteSolverInput(*request); });
    ShowProgress(
        tr("Save Input"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        []() { return tr("Dividing the body into elements\u2026"); });
    const auto input = work.get();
    if (cancelled) {
        return;
    }
    if (!input) {
        workspace_.Refuse(tr("%1.").arg(QString::fromStdString(input.error)));
        return;
    }
    const QString file = files::SaveFileName(&workspace_, tr("Save Input"), QString::fromStdString(study->name) + QStringLiteral(".inp"),
                                             tr("CalculiX Input (*.inp)"));
    if (file.isEmpty()) {
        return;
    }
    if (const auto written = WritePickedText(file, QByteArray::fromStdString(input.value)); !written) {
        workspace_.Refuse(tr("The input could not be written to %1. %2").arg(ShownFile(file), QString::fromStdString(written.error)));
        return;
    }
    emit workspace_.StatusMessage(tr("Saved the input to %1.").arg(ShownFile(file)));
}

} // namespace spark3d::ui::desktop
