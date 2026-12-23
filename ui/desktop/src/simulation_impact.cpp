// The force of an impact over time: a window, and a picture for the report.
#include "circuit_graph.hpp"
#include "simulation.hpp"

#include <QBuffer>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QImage>
#include <QLabel>
#include <QVBoxLayout>

#include <vector>

namespace spark3d::ui::desktop {

namespace {

struct Curve {
    std::vector<double> time;
    std::vector<double> force;
};

Curve CurveOf(const simulation::ImpactResult& impact) {
    Curve curve{{0.0}, {0.0}};
    for (const auto& [time, force] : impact.curve) {
        curve.time.push_back(time);
        curve.force.push_back(force);
    }
    return curve;
}

/// `curve` must live as long as the graph shows it.
void Fill(CircuitGraph& graph, const Curve& curve) {
    graph.SetAxes({Simulation::tr("Time in ms"), Simulation::tr("ms"), Simulation::tr("Force in N"), Simulation::tr("N"), Simulation::tr("There is no force."), true, 1});
    graph.Show(&curve.time, {{Simulation::tr("Force"), CircuitGraph::LineColor(0), &curve.force}});
}

} // namespace

std::string Simulation::CurvePicture(const simulation::ImpactResult& impact) const {
    const Curve curve = CurveOf(impact);
    CircuitGraph graph;
    graph.resize(900, 420);
    QPalette light; // The report is a white page in every theme.
    light.setColor(QPalette::Base, Qt::white);
    light.setColor(QPalette::Text, Qt::black);
    graph.setPalette(light);
    Fill(graph, curve);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    graph.grab().toImage().save(&buffer, "PNG");
    return bytes.toBase64().toStdString();
}

void Simulation::OnForceCurve() {
    const auto* solved = CurrentResult();
    if (!solved || !solved->result.impact) {
        workspace_.Refuse(tr("Press Simulate in an impact study first."));
        return;
    }
    const auto& result = solved->result;
    const auto& impact = *result.impact;
    const Curve curve = CurveOf(impact);
    QDialog window(&workspace_);
    window.setObjectName(QStringLiteral("forceCurveWindow"));
    window.setWindowTitle(tr("Force Curve of %1").arg(QString::fromStdString(result.study.name)));
    window.resize(720, 460);
    auto* layout = new QVBoxLayout(&window);
    auto* graph = new CircuitGraph(&window);
    graph->setObjectName(QStringLiteral("forceCurve"));
    Fill(*graph, curve);
    const int step = step_->currentIndex();
    graph->SetMarker(step > 0 && static_cast<std::size_t>(step) < result.steps.size() ? result.steps[static_cast<std::size_t>(step)].value : impact.atMs);
    layout->addWidget(graph, 1);
    const auto text = [](double value) { return QString::fromStdString(simulation::NumberText(value)); };
    auto* facts = new QLabel(tr("Highest force: %1 N after %2 ms, which is %3 times the weight.\n"
                                "The parts touch for %4 ms. Energy of the movement: %5 J before, %6 J after.")
                                 .arg(text(impact.force), text(impact.atMs), text(impact.highestG), text(impact.lastsMs), text(impact.energyBefore),
                                      text(impact.energyAfter)) +
                                 QLatin1Char(' ') +
                                 (impact.bent > 1.0e-3 * impact.energyBefore ? tr("%1 J bent the material for good.").arg(text(impact.bent)) : tr("Nothing stays bent.")),
                             &window);
    facts->setObjectName(QStringLiteral("forceCurveFacts"));
    facts->setWordWrap(true);
    layout->addWidget(facts);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window);
    connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    layout->addWidget(buttons);
    window.exec();
}

} // namespace spark3d::ui::desktop
