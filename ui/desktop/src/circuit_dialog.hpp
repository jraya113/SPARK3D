#pragma once

#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/heat.hpp"

#include <QDialog>

#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QTableWidget;
class QTabWidget;
class QTextBrowser;
class QTimer;
class QTreeWidget;

namespace spark3d::ui::desktop {

class CircuitGraph;
class CircuitScreen;

/// Applies voltages to the connections of a device and shows what its circuit does.
class CircuitDialog : public QDialog {
    Q_OBJECT

public:
    CircuitDialog(const electronics::Device& device, const electronics::CircuitSetup& setup, std::filesystem::path program, QWidget* parent,
                  std::vector<std::string> warnings = {});
    ~CircuitDialog() override;

    /// The setup as it is in the window now.
    [[nodiscard]] electronics::CircuitSetup Setup() const;

    /// Adds a button that closes the window to continue with the temperature of the board.
    void OfferBoardHeat();
    /// What the components turn into heat, if the user pressed that button.
    [[nodiscard]] const std::optional<electronics::DeviceHeat>& WantedHeat() const { return wantedHeat_; }

    /// Gives a microcontroller the program in a .hex or .elf file. Says why when it can't.
    Q_INVOKABLE bool LoadProgram(const QString& component, const QString& file);
    /// Uses the Renode in this folder from now on. Says why when it is not there.
    Q_INVOKABLE bool UseRenode(const QString& folder);
    /// The same for Node.js.
    Q_INVOKABLE bool UseNode(const QString& folder);
    /// The same for Python.
    Q_INVOKABLE bool UsePython(const QString& folder);

public slots:
    /// Closing waits until a running simulation has ended.
    void reject() override;

private:
    void AddSupplies(QWidget* left, QFormLayout* form);
    void AddRunning(QWidget* left, const electronics::CircuitSetup& setup, QFormLayout* form);
    void MakePages();
    struct Run {
        electronics::Circuit circuit;
        kernel::Result<electronics::CircuitResult> result;
    };

    void AddPrograms(QFormLayout* form, const electronics::CircuitSetup& setup);
    void ShowPrograms();
    void EditProgram(std::size_t chip); // Of a logic controller
    void AddSimulator(QFormLayout* form, electronics::ChipSimulator simulator, const QString& explanation);
    void ShowSimulators();
    bool UseSimulator(electronics::ChipSimulator simulator, const QString& folder);
    /// Asks whether the programs that really run on this computer may do so.
    void AddPermission(QFormLayout* form);
    void ShowPermission();
    void ShowSource();
    [[nodiscard]] QStringList MarksOfPrograms() const; // What the settings keep of a program that is allowed
    [[nodiscard]] bool IsAllowed() const;
    void AddOperations(QFormLayout* form, const electronics::CircuitSetup& setup);
    [[nodiscard]] electronics::Operation OperationIn(int row) const;
    [[nodiscard]] QWidget* MakeScreens();
    void ShowScreens();
    void AddSupply(const QString& net, double volts);
    [[nodiscard]] QComboBox* MakeNetList(const QString& chosen);
    void Start();
    void Finish();
    void ShowResult();
    void ShowNotes(const electronics::Circuit& circuit);
    void ShowGraph();

    const electronics::Device& device_;
    std::filesystem::path program_;
    std::vector<std::string> warnings_; // About the wiring of several devices
    QStringList nets_; // Without the pins that are connected to nothing
    QComboBox* ground_;
    QTableWidget* supplies_;
    QTableWidget* programs_ = nullptr; // Only when the device has a microcontroller
    std::vector<electronics::Programmable> chips_; // One for each row
    std::map<electronics::ChipSimulator, QWidget*> simulatorRows_; // Only for those that a chip needs. Hidden once they are found
    QWidget* permission_ = nullptr; // Only with a Raspberry Pi
    QCheckBox* allow_ = nullptr;
    std::vector<electronics::Firmware> firmware_; // One for each row, with an empty program until one is chosen
    QTableWidget* operations_ = nullptr; // Only when the device has something to move
    std::vector<electronics::Operable> operable_; // One for each row
    std::vector<bool> isSaved_;                   // Whether the setup already says how it is moved
    QDoubleSpinBox* milliseconds_;
    QPushButton* start_;
    QLabel* message_;
    QTabWidget* pages_;
    QListWidget* netList_;
    CircuitGraph* graph_;
    QTreeWidget* parts_;
    QTextBrowser* notes_;
    QWidget* screenPage_;
    QComboBox* screenList_;
    CircuitScreen* screen_;
    QSlider* screenTime_;
    QLabel* screenTimeText_;
    QPlainTextEdit* serial_ = nullptr;
    QDialogButtonBox* buttons_;
    QPushButton* heat_ = nullptr;
    std::optional<electronics::DeviceHeat> wantedHeat_;
    QTimer* poll_;
    std::future<Run> running_;
    electronics::CircuitResult result_;
    bool closing_ = false;
};

} // namespace spark3d::ui::desktop
