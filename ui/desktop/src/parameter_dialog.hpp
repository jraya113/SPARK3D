#pragma once

#include "more_options.hpp"
#include "spark3d/viewport/viewport_types.hpp"
#include "panel_place.hpp"
#include "value_box.hpp"

#include <QDialog>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QAbstractSpinBox;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRubberBand;
class QScrollArea;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// A field of a panel that holds faces, edges or bodies of the model. One of them at a time takes
/// what the user selects in the 3D view.
struct PickField {
    QToolButton* button = nullptr;
    QString request;
    std::vector<viewport::SelectionKind> kinds;
    bool many = false;
    bool manyBodies = false; // The items may lie on different bodies
    bool optional = false;
    bool shown = true;
    std::vector<viewport::SelectionInfo> items;
    bool mixed = false; // Items of different kinds may be selected together
    /// Whether a click may mean a corner, middle or center: when it is close to one, or always the nearest.
    enum class Points { None, Near, Always };
    Points points = Points::None;
    /// Finds the item that means the same as a new one, such as the wall and the edge of a hole. A click then takes it out.
    std::function<std::optional<std::size_t>(const std::vector<viewport::SelectionInfo>&, const viewport::SelectionInfo&)> sameAs{};
    bool goesOn = false; // After an item, the next empty field takes over, though this one could take more

    [[nodiscard]] bool Takes(viewport::SelectionKind kind) const;
    [[nodiscard]] std::string BodyId() const { return items.empty() ? std::string() : items.back().bodyId; }
    [[nodiscard]] std::string FirstId() const { return items.empty() ? std::string() : items.back().subId; }
    /// The IDs of the items of this kind.
    [[nodiscard]] std::vector<std::string> Ids(viewport::SelectionKind kind) const;
};

/// Property panel with the inputs of one modeling command. It lies over the 3D view, which stays
/// usable, so that faces and edges can be picked while the panel is open.
/// Every input has an object name, so tests can fill in the panel a command opens.
class ParameterDialog final : public QDialog {
    Q_OBJECT

public:
    enum class Section { Input, Behavior, Output };

    ParameterDialog(const QString& title, QWidget* parent);
    ~ParameterDialog() override;

    [[nodiscard]] document::LengthUnit Unit() const { return unit_; }

    /// Evaluates the formulas that the user types into number fields. Set it before adding fields.
    void SetEvaluator(ValueBox::Evaluator evaluator) { evaluator_ = std::move(evaluator); }

    /// All values are in millimeters, whatever unit the document shows.
    ValueBox* AddLength(
        const QString& name, const QString& label, double value, double min, double max, int decimals = 3);
    ValueBox* AddAngle(
        const QString& name, const QString& label, double value, double min, double max);
    ValueBox* AddRatio(
        const QString& name, const QString& label, double value, double min, double max);
    /// A number with another unit.
    ValueBox* AddNumber(
        const QString& name,
        const QString& label,
        const QString& suffix,
        double value,
        double min,
        double max,
        int decimals = 3,
        bool isLength = false);
    QSpinBox* AddCount(const QString& name, const QString& label, int value, int min, int max);
    /// Like AddCount, but it takes formulas too.
    ValueBox* AddWholeNumber(const QString& name, const QString& label, int value, int min, int max);
    QCheckBox* AddCheck(const QString& name, const QString& label, bool on);
    /// A list with check marks. When `ordered`, the user can drag the entries into another order.
    QListWidget* AddList(const QString& name, const QString& label, bool ordered);
    QLineEdit* AddText(const QString& name, const QString& label, const QString& value);
    /// A text of several lines.
    QPlainTextEdit* AddLines(const QString& name, const QString& label, const QString& value);
    QComboBox* AddChoice(const QString& name, const QString& label, const QStringList& items);
    /// Shows the entries of a choice as a row of buttons with these icons, all at once. The choice
    /// itself is hidden and stays in use. Call it when the choice has all of its entries.
    void ShowAsIcons(QComboBox* choice, const QStringList& icons);
    /// Shows or hides one of those buttons.
    void SetEntryShown(QComboBox* choice, int index, bool shown);
    [[nodiscard]] bool IsEntryShown(const QComboBox* choice, int index) const;
    /// The choices that are shown as icons now, from top to bottom.
    [[nodiscard]] std::vector<QComboBox*> IconChoices() const;
    /// The text beside a choice, without its colon.
    [[nodiscard]] QString LabelOf(const QComboBox* choice) const;
    /// Puts a widget between the title and the inputs.
    void AddOnTop(QWidget* widget);
    QPushButton* AddButton(const QString& name, const QString& text);
    /// Adds a text that the command fills in, such as a result.
    QLabel* AddNote(const QString& name);
    /// Adds something that has no name of its own beside it, such as a chart.
    void AddWidget(QWidget* widget);
    /// For a panel whose changes apply at once: one button to close it, and nothing to cancel.
    void OnlyClose();
    /// Makes the panel wider than usual when its inputs need it.
    void FitWidth() { fitsWidth_ = true; }
    /// Adds a line that shows what is selected in the model. `current` returns its name, or
    /// nothing while the selection does not fit. The user can only accept once it fits.
    void AddPick(const QString& label, const QString& request, std::function<QString()> current);

    /// Adds a field for parts of the model. See PickField.
    PickField* AddPickField(const QString& name, const QString& label, PickField field);
    void SetItems(PickField* field, std::vector<viewport::SelectionInfo> items);
    /// Every pick that is needed has been made.
    [[nodiscard]] bool IsComplete() const;
    /// What the user has to do next, such as to pick a face. Empty when nothing is missing.
    [[nodiscard]] QString Prompt() const;
    /// The field that takes the selection now, or null.
    [[nodiscard]] PickField* ActiveField() const { return active_; }
    /// Lets another field take the selection.
    void Activate(PickField* field);
    /// Puts what is selected in the model into the active field.
    void TakeSelection(const std::vector<viewport::SelectionInfo>& items);

    /// Lets a field that is not in the panel take the selection for a while, such as to measure.
    /// `taken` gets everything it holds, after each pick.
    void Borrow(PickField field, std::function<void(const std::vector<viewport::SelectionInfo>&)> taken);
    [[nodiscard]] bool IsBorrowed() const { return borrowed_ != nullptr; }
    /// Ends that. The field that was active before takes the selection again.
    void GiveBack();

    /// Shows or hides the line of an input. A hidden pick field may stay empty.
    void SetShown(QWidget* input, bool shown);
    /// Whether the line of an input is shown, or nothing when it has no line.
    [[nodiscard]] std::optional<bool> IsRowShown(QWidget* input) const;
    /// Puts seldom used inputs behind a button, when the user wants it so.
    void FoldRareInputs(const QStringList& names) { more_.Fold(*this, names); }
    /// Changes the text beside an input.
    void SetLabel(QWidget* input, const QString& label);
    /// Says below the buttons what is wrong, or nothing.
    void SetMessage(const QString& message);
    /// Says something there that is good to know, in the color of all texts. It gives way to a message and comes back after it.
    void SetHint(const QString& hint);
    /// Makes room for texts that have changed.
    void FitSoon();
    [[nodiscard]] QString Message() const;
    /// Asked when the user accepts. The panel stays open and shows the text unless it is empty.
    void SetCheck(std::function<QString()> check) { check_ = std::move(check); }

    /// Tells whether the panel holds changes that would be missed. Another
    /// command then asks what to do with them before it closes the panel.
    void SetUnsaved(std::function<bool()> unsaved) { unsaved_ = std::move(unsaved); }

    /// For a panel that shows something and changes nothing: leaves only this button in place of OK,
    /// Cancel and "+". `action` has to close the panel.
    void SetOnlyButton(const QString& text, std::function<void()> action);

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

    /// The user asked for the same command again, with "+". Valid until the command returns.
    [[nodiscard]] static bool WillRepeat();

    /// Where panels open from now on: over `host`, at its right edge or else at its left.
    /// Cancels an open panel. Null opens them over the parent given to the constructor.
    static void SetHost(QWidget* host, bool atRightEdge);
    /// The host of the panels, or `usual` when none is set.
    [[nodiscard]] static QWidget* HostOr(QWidget* usual);

signals:
    /// The user changed a number or a choice.
    void ValueChanged();
    /// Another pick field takes the selection now, and shows its items in the model.
    void FieldActivated();
    /// Nothing is borrowed any more, and no field of the panel takes the selection.
    void PickingEnded();

public slots:
    void accept() override;

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void MakeHeader(const QString& title, bool byTouch, QVBoxLayout* column);
    void MakeFooter(QVBoxLayout* column, bool byTouch);
    struct Pick {
        QLabel* value = nullptr;
        QString request;
        std::function<QString()> current;
    };

    /// A choice that is shown as icons
    struct IconRow {
        QComboBox* choice = nullptr;
        QWidget* row = nullptr;
        QButtonGroup* buttons = nullptr;
        QString label;
    };

    [[nodiscard]] const IconRow* RowOf(const QWidget* choice) const;
    /// The form of the current section, created on first use.
    QFormLayout* Form();
    void PlaceInHost();
    /// The column that holds the panel, or null while the panel is not docked.
    [[nodiscard]] QWidget* Column() const;
    /// Moves the panel there. `at` is a place on the screen for its upper left corner, or empty for the usual one.
    void GoTo(PanelPlace place, std::optional<QPoint> at);
    /// Where the panel goes when the user lets go of its header here.
    [[nodiscard]] PanelPlace PlaceUnder(const QPoint& cursor) const;
    void Drag(const QPoint& cursor);
    /// Where the panel lands on the screen, when the cursor holds it `grabbed` away from its corner.
    [[nodiscard]] QRect LandingAt(PanelPlace next, const QPoint& cursor, const QPoint& grabbed) const;
    void EndDrag(const QPoint& cursor);
    [[nodiscard]] bool MayAccept();
    /// Closes the panel for another command, after asking about changes. False
    /// when the user wants to go on with it.
    [[nodiscard]] bool GiveWay();
    /// A number field in use whose text is not a value it can take, with what is wrong. Null when all are good.
    [[nodiscard]] std::pair<QAbstractSpinBox*, QString> WrongNumber() const;
    /// Shows what is wrong with the number that the user has just left.
    void TellWrongNumber();
    /// Takes that message away as soon as the text in this field is good.
    void WatchNumber(QAbstractSpinBox* input);
    void ShowField(PickField& field);
    void UpdateButtons();

    std::array<QFormLayout*, 3> forms_{};
    std::array<QWidget*, 3> slots_{};
    Section section_ = Section::Behavior;
    std::vector<Pick> picks_;
    std::vector<std::unique_ptr<PickField>> fields_;
    std::vector<IconRow> iconRows_;
    MoreOptions more_;
    PickField* active_ = nullptr;
    std::unique_ptr<PickField> borrowed_;
    std::function<void(const std::vector<viewport::SelectionInfo>&)> taken_; // With what it holds
    PickField* before_ = nullptr;                                             // Was active before
    ValueBox::Evaluator evaluator_;
    document::LengthUnit unit_; // Of the document, for lengths
    std::function<QString()> check_;
    std::function<bool()> unsaved_;
    QPointer<DesktopWorkspace> workspace_; // That opened the panel, or null
    QLabel* message_ = nullptr;
    QString hint_;
    QString numberMessage_; // About a wrong number, while it is shown
    QPushButton* ok_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* repeat_ = nullptr;
    QWidget* header_ = nullptr;
    QWidget* keys_ = nullptr; // For numbers, when there may be no keyboard
    QScrollArea* scroll_ = nullptr; // Holds the sections
    PanelPlace place_ = PanelPlace::OverModel;
    QToolButton* placeButton_ = nullptr;     // Null where panels have only one place
    std::unique_ptr<QRubberBand> landing_;   // Shows where the panel goes while the user drags it
    std::optional<QPoint> dragFrom_;         // The cursor in the panel, while the header is held
    QPoint pressedAt_;                       // On the screen
    int width_ = 0;
    bool fitsWidth_ = true; // Wide fonts make a check box wider than a panel usually is
    bool moved_ = false; // By the user, so it stays there
};

} // namespace spark3d::ui::desktop
