#pragma once

#include "circuit_graph.hpp"
#include "spark3d/aircraft/ready_designs.hpp"

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>
#include <vector>

class QComboBox;
class QLabel;

namespace spark3d::ui::desktop {

/// What an analysis found: figures and graphs.
struct AircraftReport {
    struct Graph {
        QString name;
        CircuitGraph::Axes axes;
        std::vector<double> across;
        std::vector<double> up;
    };
    std::vector<std::pair<QString, QString>> figures;
    QStringList advice;
    std::vector<Graph> graphs;
};

/// The airflow of an airplane must have been calculated before.
[[nodiscard]] kernel::Result<AircraftReport> Analyze(const aircraft::ReadyDesign& design);

/// The figures, the advice and the values of the graphs, as the lines of a table.
[[nodiscard]] QList<QStringList> TableOf(const AircraftReport& report);

class AnalysisDialog final : public QDialog {
    Q_OBJECT

public:
    AnalysisDialog(const QString& title, const AircraftReport& report, QWidget* parent);

private:
    void Export();

    const AircraftReport& report_;
    QLabel* exported_;
    QComboBox* choice_;
    CircuitGraph* graph_;
};

} // namespace spark3d::ui::desktop
