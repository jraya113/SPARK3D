#pragma once

#include "ribbon_builder.hpp"

#include "spark3d/electronics/kicad_windows.hpp"

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <filesystem>
#include <functional>

class QLabel;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Opens the windows of KiCad, where circuits and boards are drawn, and says when a board was saved there.
class KicadController final : public QObject {
    Q_OBJECT

public:
    explicit KicadController(DesktopWorkspace& workspace);
    [[nodiscard]] static KicadController* Of(const DesktopWorkspace& workspace);

    /// The panel of the Electronics tab
    [[nodiscard]] RibbonGroup Panel();

    /// Asks for the size of the board and a name, makes the files and opens them.
    void NewCircuit();
    /// Opens the project of the board on show. Without one, it asks for a file.
    void EditCircuit();
    void Open(electronics::KicadWindow window, const QString& file = {});
    /// Asks for the folder with the user's own symbols and footprints.
    void ChooseLibraries();

    /// The board that was opened in KiCad last, as the first choice of Open Board. Can be empty or not there yet.
    [[nodiscard]] QString Board() const { return board_; }
    [[nodiscard]] QString BoardFilter() const;

    /// For tests: starts nothing and tells what would start.
    using Starter = std::function<bool(const QStringList& command, const QString& folder)>;
    void SetStarter(Starter start) { start_ = std::move(start); }

private:
    /// The file of the board on show, or nothing
    [[nodiscard]] QString BoardOnShow() const;
    void OpenFile(const QString& file);
    /// The program of KiCad. Without one, it is empty and the user is told.
    [[nodiscard]] std::filesystem::path Program();
    void Start(const QStringList& command, const QString& folder);
    void Follow(const QString& board);
    void LookAtBoard();
    /// Shows a message over the view for a while. It is no error, so it does not go where voice control and AI programs
    /// look for the reason of a failure.
    void Tell(const QString& message);

    DesktopWorkspace& workspace_;
    Starter start_;
    QString board_;
    QDateTime saved_; // When KiCad wrote the board last
    QFileSystemWatcher watcher_;
    QPointer<QLabel> notice_; // Belongs to the view
    QTimer noticeEnd_;
    QTimer settle_; // KiCad writes several files for one save.
};

} // namespace spark3d::ui::desktop
