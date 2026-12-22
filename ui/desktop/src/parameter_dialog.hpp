#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QSpinBox;

namespace spark3d::ui::desktop {

/// Property panel with the inputs of one modeling command. It lies over the 3D view, which stays
/// usable, so that faces and edges can be picked while the panel is open.
/// Every input has an object name, so tests can fill in the panel a command opens.
class ParameterDialog final : public QDialog {
    Q_OBJECT

public:
    enum class Section { Input, Behavior, Output };

    ParameterDialog(const QString& title, QWidget* parent);
    ~ParameterDialog() override;

    QDoubleSpinBox* AddLength(
        const QString& name, const QString& label, double value, double min, double max);
    QDoubleSpinBox* AddAngle(
        const QString& name, const QString& label, double value, double min, double max);
    QDoubleSpinBox* AddRatio(
        const QString& name, const QString& label, double value, double min, double max);
    QSpinBox* AddCount(const QString& name, const QString& label, int value, int min, int max);
    QComboBox* AddChoice(const QString& name, const QString& label, const QStringList& items);
    /// Adds a line that shows what is selected in the model. `current` returns its name, or
    /// nothing while the selection does not fit. The user can only accept once it fits.
    void AddPick(const QString& label, const QString& request, std::function<QString()> current);

    /// Where the inputs added from now on go. Behavior is the default.
    void SetSection(Section section) { section_ = section; }

    /// Shows the panel and returns true when the user accepts it. Runs its own event loop.
    [[nodiscard]] bool Run();

    /// Call after the selection in the model has changed.
    void RefreshPicks();
    /// Accepts and asks for the same command again.
    void ApplyAndRepeat();

    /// The panel that is open, or null.
    [[nodiscard]] static ParameterDialog* Current();
    /// Runs `command`, after closing a panel that is still open. `context` must outlive the call.
    static void RunCommand(QObject* context, const std::function<void()>& command);

    /// Where panels open from now on: over `host`, at its right edge or else at its left.
    /// Cancels an open panel. Null opens them over the parent given to the constructor.
    static void SetHost(QWidget* host, bool atRightEdge);

signals:
    /// The user changed a number or a choice.
    void ValueChanged();

public slots:
    void accept() override;

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Pick {
        QLabel* value = nullptr;
        QString request;
        std::function<QString()> current;
    };

    QDoubleSpinBox* AddNumber(
        const QString& name,
        const QString& label,
        const QString& suffix,
        double value,
        double min,
        double max);
    /// The form of the current section, created on first use.
    QFormLayout* Form();
    void PlaceInHost();
    [[nodiscard]] bool IsComplete() const;

    std::array<QFormLayout*, 3> forms_{};
    std::array<QWidget*, 3> slots_{};
    Section section_ = Section::Behavior;
    std::vector<Pick> picks_;
    QPushButton* ok_ = nullptr;
    QPushButton* repeat_ = nullptr;
    QWidget* header_ = nullptr;
    QPoint dragFrom_;
    bool moved_ = false; // By the user, so it stays there
};

} // namespace spark3d::ui::desktop
