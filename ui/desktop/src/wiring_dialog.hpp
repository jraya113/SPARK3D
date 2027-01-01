#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/electronics/wiring.hpp"

#include <QDialog>
#include <QStringList>

#include <map>
#include <string>
#include <vector>

class QVBoxLayout;
class QComboBox;
class QLabel;
class QTableWidget;

namespace spark3d::ui::desktop {

/// Lists the wires between the electronic devices of an assembly, and adds and removes them.
class WiringDialog : public QDialog {
    Q_OBJECT

public:
    /// `places` holds where each device lies, by its ID. `cables` are the wires that run in a harness.
    WiringDialog(
        const std::vector<electronics::PlacedDevice>& devices,
        const std::map<std::string, kernel::Plane3>& places,
        std::vector<document::HarnessWireInfo> cables,
        std::vector<electronics::Wire> wires,
        document::LengthUnit unit,
        QWidget* parent);

    [[nodiscard]] const std::vector<electronics::Wire>& Wires() const { return wires_; }

    /// Writes the wires as they are in the window now into a table. Says why when it can't.
    Q_INVOKABLE bool SaveList(const QString& file);

private:
    void FindContacts(const std::map<std::string, kernel::Plane3>& places);
    QPushButton* AddConnectorRow(QVBoxLayout* layout);
    struct End {
        electronics::WireEnd end;
        kernel::Vec3 position{}; // In the assembly
        int connector = 0;
    };

    void AddWire(int from, int to);
    void ConnectAllPins();
    void AddRow(const electronics::Wire& wire);
    void RemoveRow();
    void ReadRow(int row);
    void ShowCable(int row);
    void Check();
    [[nodiscard]] QComboBox* MakeEndList(const electronics::WireEnd& chosen);
    [[nodiscard]] int IndexOf(const electronics::WireEnd& end) const;

    const std::vector<electronics::PlacedDevice>& devices_;
    std::vector<document::HarnessWireInfo> cables_;
    std::vector<electronics::Wire> wires_; // One for each row
    std::vector<End> ends_;
    document::LengthUnit unit_;
    QStringList endNames_;
    QStringList connectorNames_;
    QTableWidget* table_;
    QComboBox* first_;
    QComboBox* second_;
    QLabel* message_;
};

} // namespace spark3d::ui::desktop
