// Solving a study: what it needs, the window that shows the progress, and what is said about the results.
#include "simulation.hpp"
#include "study_welds.hpp"

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study_answers.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QEventLoop>
#include <QLocale>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>

#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <utility>

namespace spark3d::ui::desktop {

using simulation::StudyKind;

namespace {

constexpr int kFlowLines = 60;
constexpr int kCutAcrossY = 3; // In the list of places where a flow is shown

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

kernel::Result<simulation::RunRequest> Simulation::Prepare(const Study& study) const {
    using Out = kernel::Result<simulation::RunRequest>;
    simulation::RunRequest request;
    request.study = study;
    for (const auto& id : simulation::BodiesOf(study)) {
        const auto shape = ShapeOfPart(study, id);
        if (!shape) {
            return Out::Failure(HasShape(study)        ? shape.error
                                : study.others.empty() ? tr("The body of this study no longer exists. Choose another one with Edit Study").toStdString()
                                                       : tr("A body of this study no longer exists. Choose the bodies again with Edit Study").toStdString());
        }
        if (kernel::IsMesh(shape.value)) {
            return Out::Failure(tr("%1 is a mesh. Convert it to a solid first").arg(workspace_.NameOfPart(id)).toStdString());
        }
        if (id == study.bodyId) {
            request.shape = shape.value;
        } else {
            request.others.push_back(shape.value);
        }
        request.names.push_back(workspace_.NameOfPart(id).toStdString());
        for (const auto& face : workspace_.session_.ListFaces(id)) {
            request.faceIndices[simulation::FaceKey(study, id, face.id)] = face.currentIndex;
        }
    }
    request.welds = WeldsOfStudy(workspace_.session_, study);
    // IDs of faces that a later feature split still lead to one of the parts.
    const auto resolve = [&](const std::vector<std::string>& ids) {
        for (const auto& id : ids) {
            if (const auto index = FaceIndex(study, id)) {
                request.faceIndices[id] = *index;
            }
        }
    };
    for (const auto& s : study.supports) {
        resolve(s.faceIds);
    }
    for (const auto& l : study.loads) {
        resolve(l.faceIds);
    }
    for (const auto& l : study.localSizes) {
        resolve(l.faceIds);
    }
    return Out::Success(std::move(request));
}

std::optional<simulation::RunRequest> Simulation::RequestFor(const Study& study) {
    auto request = Prepare(study);
    if (!request) {
        workspace_.Refuse(tr("%1.").arg(Text(request.error)));
        return std::nullopt;
    }
    return std::move(request.value);
}

void Simulation::ShowProgress(const QString& title, std::atomic<bool>& cancelled, const std::function<bool()>& isDone,
                              const std::function<QString()>& text, std::atomic<bool>* enough) {
    QProgressDialog progress(text(), tr("Cancel"), 0, 0, &workspace_);
    progress.setObjectName(QStringLiteral("solveProgress"));
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    progress.setMinimumWidth(360);
    connect(&progress, &QProgressDialog::canceled, this, [&cancelled]() { cancelled = true; });
    const auto* cancel = progress.findChild<QPushButton*>(QString(), Qt::FindDirectChildrenOnly);
    QPushButton* stop = nullptr;
    if (enough) {
        stop = new QPushButton(tr("Stop Here"), &progress);
        stop->setObjectName(QStringLiteral("stopHereButton"));
        stop->setToolTip(tr("Ends the calculation now and shows what was found until here"));
        connect(stop, &QPushButton::clicked, this, [enough, stop]() {
            *enough = true;
            stop->setEnabled(false);
        });
    }
    QEventLoop loop;
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&]() {
        progress.setLabelText(text());
        if (stop && cancel) { // The dialog places its own button only.
            const QSize size = stop->sizeHint().expandedTo(cancel->size());
            stop->setGeometry(QRect(QPoint(cancel->x() - size.width() - 6, cancel->y()), size));
        }
        if (isDone()) {
            loop.quit();
        }
    });
    poll.start(50);
    progress.show();
    loop.exec();
    progress.reset();
}

kernel::Result<Simulation::Solved> Simulation::Solve(const simulation::RunRequest& request) {
    auto found = simulation::RunStudy(request);
    if (!found) {
        return kernel::Result<Solved>::Failure(found.error);
    }
    Solved out;
    if (found.value.flow) {
        out.lines = simulation::FlowLines(*found.value.flow, simulation::LineStarts(*found.value.flow, kFlowLines));
    }
    if (found.value.cooling) {
        out.airLines = simulation::AirLines(found.value.cooling->air, kFlowLines);
    }
    out.result = std::move(found.value);
    return kernel::Result<Solved>::Success(std::move(out));
}

void Simulation::Keep(int studyId, Solved solved) {
    solved.shapes = ShapesOf(solved.result.study);
    results_[studyId] = std::move(solved);
    if (show_) {
        const QSignalBlocker quiet(show_);
        show_->setChecked(true);
    }
    Changed();
}

/// The lines close to a slender rocket would hide it. A cut through its axis shows the air beside and behind it.
void Simulation::ShowBehind(const Study& study, const Solved& solved) {
    const auto nose = study.rocketId.empty() ? kernel::Result<kernel::BoundingBox>::Failure({}) : workspace_.session_.GetBodyBoundingBox(study.bodyId);
    if (!nose) {
        return;
    }
    const auto region = FlowRegion(solved);
    const double axis = 0.5 * (nose.value.min.y + nose.value.max.y);
    const QSignalBlocker quietView(flowView_);
    const QSignalBlocker quietCut(cut_);
    flowView_->setCurrentIndex(kCutAcrossY);
    cut_->setValue(static_cast<int>(std::lround(100.0 * (axis - region.min.y) / region.SizeY())));
}

void Simulation::OnSolve() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
        workspace_.Refuse(tr("%1.").arg(Text(missing)));
        return;
    }
    auto prepared = RequestFor(*study);
    if (!prepared) {
        return;
    }
    auto& request = *prepared;

    std::atomic<bool> cancelled = false;
    std::atomic<int> stage = 0;
    std::atomic<int> done = 0; // Rounds of a flow study
    request.cancel = &cancelled;
    request.onStage = [&stage](simulation::RunStage s) { stage = static_cast<int>(s); };
    std::atomic<int> most = 0;
    request.onIteration = [&done, &most](int now, int all) {
        most = all;
        done = now;
    };
    std::atomic<int> followed = 0; // Microseconds of an impact
    request.onTime = [&followed](int now) { followed = now; };
    std::atomic<bool> enough = false;
    request.enough = &enough;
    const bool warps = study->kind == StudyKind::Warping;
    const bool hits = study->kind == StudyKind::Impact;
    const bool flows = study->kind == StudyKind::Flow;
    const bool cools = study->kind == StudyKind::Cooling;
    const QStringList stages{cools ? tr("Dividing the parts and the air into cells…") : flows ? tr("Dividing the fluid into cells…") : study->others.empty() ? tr("Dividing the body into elements…") : tr("Dividing the bodies into elements…"),
                             cools ? tr("Following the air and the heat…") : flows ? tr("OpenFOAM is calculating…") : hits ? tr("Following the impact…") : tr("CalculiX is calculating…"), tr("Reading the results…")};
    auto work = std::async(std::launch::async, [&request]() { return Solve(request); });
    ShowProgress(
        tr("Simulate"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        [&]() {
            QString text = stages.at(stage);
            if (stage == static_cast<int>(simulation::RunStage::Solving) && done > 0) {
                text += QLatin1Char('\n') + (warps ? tr("Slice %1 of %2").arg(done.load()).arg(most.load())
                                                   : tr("Round %1. It stops when the flow no longer changes.").arg(done.load()));
            }
            if (followed > 0) {
                text += QLatin1Char('\n') + tr("%1 ms so far").arg(QLocale().toString(0.001 * followed.load(), 'f', 3));
            }
            return text;
        },
        hits ? &enough : nullptr);
    auto solved = work.get();
    if (!solved) {
        workspace_.Refuse(solved.error.empty() ? tr("The simulation was cancelled.") : tr("%1.").arg(Text(solved.error)));
        return;
    }
    ShowBehind(*study, solved.value);
    workspace_.ClearError();
    Keep(study->id, std::move(solved.value));
    Tell(*study, results_[study->id].result);
}

void Simulation::OnWeldStrength() {
    const auto* solved = CurrentResult();
    if (!solved || solved->result.welds.empty()) {
        workspace_.Refuse(tr("Press Simulate in a stress study with welds first."));
        return;
    }
    ShowWeldStrength(workspace_, solved->result, workspace_.Unit());
}

void Simulation::Tell(const Study& study, const simulation::StudyResult& solved) {
    const QString lift = solved.cooling ? CoolingMessage(*solved.cooling) : solved.warp ? tr("After the print, the bottom of the part is %1 from flat.").arg(viewport::LengthText(solved.warp->lift, workspace_.Unit(), 2)) : QString();
    if (!solved.warnings.empty()) {
        workspace_.Refuse(tr("%1.").arg(Text(solved.warnings.front())) + (lift.isEmpty() ? QString() : QLatin1Char(' ') + lift));
        return;
    }
    if (solved.warp || solved.cooling) {
        emit workspace_.StatusMessage(lift);
        return;
    }
    if (solved.impact) {
        emit workspace_.StatusMessage(tr("The highest force is %1 N, which is %2 times the weight. The parts touch for %3 ms.")
                                          .arg(Text(simulation::NumberText(solved.impact->force)), Text(simulation::NumberText(solved.impact->highestG)),
                                               Text(simulation::NumberText(solved.impact->lastsMs))));
        return;
    }
    const auto answer = simulation::InWords(solved);
    if (!answer.sentences.empty()) {
        emit workspace_.StatusMessage(Text(answer.sentences.front()));
        return;
    }
    const auto drag = simulation::DragOf(solved);
    emit workspace_.StatusMessage((solved.flow ? tr("Solved %1 with %2 cells in %3 s.") : tr("Solved %1 with %2 elements in %3 s."))
                                      .arg(Text(study.name))
                                      .arg(solved.flow ? solved.flow->mesh.cellCount : solved.mesh.elements.size())
                                      .arg(Text(simulation::NumberText(solved.seconds))) +
                                  (drag ? QLatin1Char(' ') + tr("The drag is %1 N.").arg(Text(simulation::NumberText(drag->force))) : QString()));
}

} // namespace spark3d::ui::desktop
