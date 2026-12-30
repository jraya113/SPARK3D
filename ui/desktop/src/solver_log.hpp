#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <mutex>
#include <string>

class QDockWidget;
class QLabel;
class QMainWindow;
class QPlainTextEdit;

namespace spark3d::ui::desktop {

/// The drawer below the view with the lines that Gmsh and the solvers write. It opens with the first
/// calculation, and stays closed after the user closes it.
class SolverLog final : public QObject {
public:
    explicit SolverLog(QMainWindow& window);

    /// Empties the drawer for a new calculation and starts its clock.
    void Start(const QString& title);
    /// May be called from any thread. The line shows a moment later.
    void Append(const std::string& line);
    /// Shows the lines that are left, stops the clock, and ends with `outcome`.
    void Finish(const QString& outcome);

    void Show(bool on);
    [[nodiscard]] bool IsShown() const;
    /// Everything since the last Start.
    [[nodiscard]] QString Text() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void TakeLines();
    void ShowTime();
    void Make();

    QMainWindow& window_;
    QDockWidget* dock_ = nullptr; // Made when it is first needed
    QPlainTextEdit* text_ = nullptr;
    QLabel* time_ = nullptr;
    QString title_;
    QTimer timer_;
    QElapsedTimer clock_;
    bool closedByUser_ = false;

    std::mutex mutex_;
    QStringList waiting_; // Guarded by mutex_
};

} // namespace spark3d::ui::desktop
