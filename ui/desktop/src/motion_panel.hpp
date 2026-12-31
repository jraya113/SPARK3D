#pragma once

#include "spark3d/motion/motion_study.hpp"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <string>
#include <utility>
#include <vector>

class QComboBox;
class QLabel;
class QSlider;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// A row of the Motion panel
struct MotionRow {
    enum class Kind { None, Study, Joints, Joint, Drivers, Driver };
    Kind kind = Kind::None;
    int study = 0;     // ID
    int driver = 0;    // ID
    std::string joint; // ID of the feature

    friend bool operator==(const MotionRow&, const MotionRow&) = default;
};

/// The motion studies of a document with their joints and loads, what is still to do, the answer in words, and the
/// player. It changes nothing itself.
class MotionPanel final : public QWidget {
    Q_OBJECT

public:
    struct Joint {
        std::string id;
        QString name;
    };

    explicit MotionPanel(QWidget* parent);

    void Show(const motion::MotionBook& book, const std::vector<Joint>& joints);
    /// The words below the list, one line each. Those with a check mark are done.
    void ShowSteps(const std::vector<std::pair<bool, QString>>& steps);
    void ShowAnswer(const QString& text, bool isProblem);
    /// Offers to play a motion of this length. 0 takes the player away.
    void SetLength(double seconds);
    void Play();
    /// Goes back to the beginning too.
    void Stop();
    void GoTo(double seconds);
    [[nodiscard]] double Now() const { return now_; }

    /// What is selected, or else the last study.
    [[nodiscard]] MotionRow Current() const;
    void Select(const MotionRow& row);

signals:
    void Selected();
    void EditWanted(const MotionRow& row);
    void DeleteWanted(const MotionRow& row);
    void CopyWanted(const MotionRow& row);
    void ActiveChanged(const MotionRow& row, bool isActive);
    /// The player is at another moment.
    void MomentShown(double seconds);

private:
    [[nodiscard]] static MotionRow RowOf(const QTreeWidgetItem* item);
    static QTreeWidgetItem* AddRow(QTreeWidgetItem* parent, const QString& text, const MotionRow& row);
    void BuildTree();
    void BuildPlayer();
    void ShowMenu(const QPoint& at);
    void UpdateButtons();
    void Pause();

    QTreeWidget* tree_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* steps_ = nullptr;
    QLabel* answer_ = nullptr;
    QToolButton* edit_ = nullptr;
    QToolButton* copy_ = nullptr;
    QToolButton* remove_ = nullptr;

    QWidget* player_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* repeat_ = nullptr;
    QComboBox* pace_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* time_ = nullptr;
    QTimer timer_;
    QElapsedTimer clock_;
    double length_ = 0.0;
    double now_ = 0.0;
};

} // namespace spark3d::ui::desktop
