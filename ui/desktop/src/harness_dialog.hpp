#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <QDialog>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace spark3d::ui::desktop {

/// The connectors of a cable with their pins, and the wires between them.
class HarnessDialog : public QDialog {
    Q_OBJECT

public:
    /// Works out how long each wire of a plan is.
    using LengthsOf = std::function<kernel::Result<std::vector<double>>(const generators::HarnessPlan&)>;

    /// `ends` says where each end of the route is. `isNew` for a plan that nobody has worked on yet, whose
    /// connectors a wire list may replace.
    HarnessDialog(generators::HarnessPlan plan, QStringList ends, LengthsOf lengthsOf, document::LengthUnit unit, bool isNew, QWidget* parent);

    [[nodiscard]] const generators::HarnessPlan& Plan() const { return plan_; }

    /// Takes the wires from a table in a file, or writes them to one. Says why when it can't.
    Q_INVOKABLE bool LoadList(const QString& file);
    Q_INVOKABLE bool SaveList(const QString& file);

private:
    void FillConnectors();
    void FillWires();
    void AddConnector();
    void RemoveConnector();
    void AddWire();
    void RemoveWires();
    void ConnectorEdited(int row, int column);
    void WireEdited(int row, int column);
    void ShowPins(QComboBox* list, int connector, const std::string& pin);
    void Check();
    QComboBox* List(QTableWidget* table, int row, int column, const QStringList& items, int index);

    generators::HarnessPlan plan_;
    QStringList ends_;
    LengthsOf lengthsOf_;
    document::LengthUnit unit_;
    std::vector<double> lengths_; // Empty while the plan does not work
    QStringList notes_;           // From the last list
    QTableWidget* connectors_;
    QTableWidget* wires_;
    QLabel* message_;
    QPushButton* addConnector_;
    QPushButton* save_;
    QPushButton* ok_;
    bool isNew_;
    bool filling_ = false;
};

} // namespace spark3d::ui::desktop
