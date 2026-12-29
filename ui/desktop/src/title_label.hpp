#pragma once

#include <QLabel>

namespace spark3d::ui::desktop {

/// The title in the bar at the top. With little room, it shows only the name of the document, and a long name without
/// its middle.
class TitleLabel : public QLabel {
public:
    explicit TitleLabel(QWidget* parent);

    void SetTitle(const QString& whole, const QString& name);
    /// What there is room for now
    [[nodiscard]] QString Shown() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString name_;
};

} // namespace spark3d::ui::desktop
