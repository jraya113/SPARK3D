#pragma once

#include <QObject>
#include <QString>

class QLineEdit;

namespace spark3d::ui::desktop {

/// Follows what a user types into an input, together with the word that Android's keyboard underlines. The input itself
/// tells of that word only when the keyboard hands it over, for example when it closes.
class TypedText final : public QObject {
    Q_OBJECT

public:
    /// The input owns it.
    explicit TypedText(QLineEdit& input);

    [[nodiscard]] QString Text() const;

    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void Changed();

private:
    void Look();

    QLineEdit& input_;
    QString unfinished_;
    QString last_;
};

} // namespace spark3d::ui::desktop
