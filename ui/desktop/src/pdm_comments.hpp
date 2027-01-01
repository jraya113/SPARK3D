#pragma once

#include "pdm_copies.hpp"
#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/reviews.hpp"

#include <QThreadPool>

#include <optional>
#include <vector>

class QComboBox;

namespace spark3d::ui::desktop {

class PdmMarkedPicture;

/// What people wrote about the versions of a file, beside a picture of the version that they can draw on.
class PdmCommentsDialog final : public PdmListDialog {
    Q_OBJECT

public:
    PdmCommentsDialog(PdmSession& session, services::pdm::FileInfo file, QWidget* parent);
    ~PdmCommentsDialog() override;

    void reject() override; // Asks before a comment that was not added is lost

private:
    using Note = services::pdm::Note;
    [[nodiscard]] QWidget* PictureSide();
    [[nodiscard]] QWidget* CommentSide();
    void Read(std::function<void(PdmSession::Access&)> work, const QString& done);
    void Show(const std::vector<Note>& notes);
    void Choose(); // The comment that is selected now
    void ShowVersion(int version);
    void Paint();
    void Add();
    [[nodiscard]] bool HasNewComment() const;
    [[nodiscard]] const Note* Selected() const;
    [[nodiscard]] int Version() const;

    PdmSession& session_;
    services::pdm::FileInfo file_;
    std::vector<Note> notes_;
    PdmCopies copies_; // Of the version on show
    int asked_ = 0;    // Number of the newest picture, so that late ones are dropped
    QThreadPool painter_;
    QComboBox* versions_ = nullptr;
    QComboBox* pages_ = nullptr;
    QPushButton* draws_ = nullptr;
    PdmMarkedPicture* picture_ = nullptr;
    QTableWidget* table_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
};

} // namespace spark3d::ui::desktop
