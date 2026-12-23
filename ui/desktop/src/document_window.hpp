#pragma once

#include <QAbstractButton>
#include <QImage>

namespace spark3d::ui::desktop {

/// What a document looked like when another one was chosen.
struct DocumentPicture {
    QImage image;
    bool isSheet = false; // A drawing is shown whole. A model fills the height, as the 3D view does.
};

/// Stands in for a document beside the one that is worked on. A click asks for the document.
class DocumentWindow : public QAbstractButton {
    Q_OBJECT
public:
    DocumentWindow(DocumentPicture picture, const QString& name, QWidget* parent);

    [[nodiscard]] const DocumentPicture& Picture() const { return picture_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    DocumentPicture picture_;
};

} // namespace spark3d::ui::desktop
