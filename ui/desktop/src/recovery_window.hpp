#pragma once

#include "recovery_store.hpp"

#include <QDialog>

#include <functional>
#include <vector>

class QTableWidget;

namespace spark3d::ui::desktop {

/// Offers what a crash left. It stays open until every document has an answer, or until Later.
class RecoveryWindow final : public QDialog {
    Q_OBJECT

public:
    /// Each says whether the document was taken care of and can leave the list.
    struct Answers {
        std::function<bool(const RecoveredDocument&)> restore;
        std::function<bool(const RecoveredDocument&)> saveAs;
        std::function<void(const RecoveredDocument&)> discard;
    };

    RecoveryWindow(QList<RecoveredDocument> left, Answers answers, QWidget* parent);

    /// The documents without an answer
    [[nodiscard]] QList<RecoveredDocument> Waiting() const;

private:
    void BuildTable();
    void BuildButtons();
    void Use(const std::function<bool(const RecoveredDocument&)>& answer);
    void Discard();

    QList<RecoveredDocument> left_;
    std::vector<bool> gone_; // Beside `left_`
    Answers answers_;
    QTableWidget* table_ = nullptr;
};

} // namespace spark3d::ui::desktop
