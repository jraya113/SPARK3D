#pragma once

#include "pdm_page.hpp"
#include "spark_programs.hpp"

#include <QMainWindow>

#include <functional>
#include <utility>
#include <vector>

class QCloseEvent;
class QLabel;
class QTabWidget;
class QTimer;
class QToolButton;

namespace spark3d::ui::vault_app {

using namespace programs; // Which program opens a file, and where it is

/// The window of the program Spark Vault: the page of the Spark Vault tab in SPARK3D, without a model beside it. It opens
/// files in SPARK3D or in Instructor.
class VaultWindow final : public QMainWindow {
    Q_OBJECT

public:
    using Starter = std::function<bool(const QString& program, const QString& file)>;

    /// `start` runs a program with a file. Tests give their own.
    explicit VaultWindow(Starter start = &StartProgram);

    [[nodiscard]] desktop::PdmPage& Page() { return *page_; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void BuildRibbon();
    [[nodiscard]] QWidget* MakeProgramTab();
    void UpdateButtons();
    void ShowError(const QString& reason);

    /// Opens the file in the program that it belongs to.
    void Open(const QString& file);
    void OpenIn(Program program, const QString& file);
    /// Asks where the program is, and remembers it. Empty when the user does not know either.
    QString ChooseProgram(Program program);
    [[nodiscard]] QString AskForMissing(Program program);

    Starter start_;
    QTabWidget* ribbon_ = nullptr;
    QLabel* error_ = nullptr;
    QTimer* errorTime_ = nullptr;
    desktop::PdmPage* page_ = nullptr;
    std::vector<std::pair<QToolButton*, desktop::PdmCommand>> buttons_;
};

} // namespace spark3d::ui::vault_app
