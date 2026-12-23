#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPoint>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QFrame;
class QToolButton;

namespace spark3d::ui::desktop {

class ValueBox;

/// Assemble: two clicks hold two parts together. A small box beside the pointer shows which constraint that
/// made, and changes it. The next click begins the next pair.
class AssembleTool final : public QObject {
    Q_OBJECT

public:
    using Item = viewport::SelectionInfo;

    struct Host {
        /// The constraint that these two places most likely ask for.
        std::function<document::ConstraintKind(const Item& first, const Item& second)> suggest;
        /// Adds it. Returns why it does not work, or nothing.
        std::function<QString(const document::FeatureNode& constraint)> add;
        /// Takes back what `add` did last, if nothing else has changed since.
        std::function<void()> takeBack;
        /// Shows what has been picked so far.
        std::function<void(const std::vector<Item>& items)> show;
        /// The tool has started or ended.
        std::function<void()> changed;
    };

    AssembleTool(Host host, QWidget* parent);

    void Start();
    [[nodiscard]] bool IsRunning() const noexcept { return isRunning_; }
    /// The user clicked this at a point of the 3D view.
    void Pick(const Item& item, const QPoint& at);
    /// Keeps what is there and begins the next pair.
    void Apply();
    void Finish();
    /// Takes back the pair that is still open, and ends.
    void Cancel();
    void SetUnit(document::LengthUnit unit);

signals:
    void Message(const QString& text);

private:
    [[nodiscard]] document::ConstraintKind Kind() const;
    /// Adds the constraint anew, with what the box says now.
    void Hold();
    void ShowValues();
    void PlaceBox(const QPoint& at);
    void End();

    Host host_;
    QFrame* box_ = nullptr;
    QComboBox* type_ = nullptr;
    ValueBox* offset_ = nullptr;
    ValueBox* angle_ = nullptr;
    QToolButton* flip_ = nullptr;
    std::optional<Item> first_;
    std::optional<Item> second_;
    bool isRunning_ = false;
    bool isHeld_ = false; // The constraint of this pair is in the document
};

} // namespace spark3d::ui::desktop
