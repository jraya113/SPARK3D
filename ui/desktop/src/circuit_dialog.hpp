#pragma once

#include "spark3d/electronics/circuit.hpp"

#include <QDialog>

#include <filesystem>
#include <future>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTextBrowser;
class QTimer;
class QTreeWidget;

namespace spark3d::ui::desktop {

class CircuitGraph;

/// Applies voltages to the connections of a device and shows what its circuit does.
class CircuitDialog : public QDialog {
    Q_OBJECT

public:
    CircuitDialog(const electronics::Device& device, const electronics::CircuitSetup& setup, std::filesystem::path program, QWidget* parent);
    ~CircuitDialog() override;

    /// The setup as it is in the window now.
    [[nodiscard]] electronics::CircuitSetup Setup() const;

public slots:
    /// Closing waits until a running simulation has ended.
    void reject() override;

private:
    struct Run {
        electronics::Circuit circuit;
        kernel::Result<electronics::CircuitResult> result;
    };

    void AddSupply(const QString& net, double volts);
    [[nodiscard]] QComboBox* MakeNetList(const QString& chosen);
    void Start();
    void Finish();
    void ShowResult();
    void ShowNotes(const electronics::Circuit& circuit);
    void ShowGraph();

    const electronics::Device& device_;
    std::filesystem::path program_;
    QStringList nets_; // Without the pins that are connected to nothing
    QComboBox* ground_;
    QTableWidget* supplies_;
    QDoubleSpinBox* milliseconds_;
    QPushButton* start_;
    QLabel* message_;
    QTabWidget* pages_;
    QListWidget* netList_;
    CircuitGraph* graph_;
    QTreeWidget* parts_;
    QTextBrowser* notes_;
    QTimer* poll_;
    std::future<Run> running_;
    electronics::CircuitResult result_;
    bool closing_ = false;
};

} // namespace spark3d::ui::desktop
